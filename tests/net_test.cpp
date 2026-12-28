#include "mt/net/tcp.h"

#include <gtest/gtest.h>

#include <atomic>
#include <functional>
#include <thread>

#include "card_example.h"
#include "mt/json.h"

using namespace mt::net;
using std::chrono::milliseconds;

namespace {

Endpoint local(Framing framing = {}) {
    Endpoint endpoint;
    endpoint.name = "local";
    endpoint.host = "127.0.0.1";
    endpoint.connect_timeout = endpoint.send_timeout = endpoint.receive_timeout = milliseconds(5000);
    endpoint.framing = framing;
    return endpoint;
}

// Runs `serve` on its own thread with a listener on a free port.
class Server {
public:
    Server(const Endpoint& endpoint, std::function<void(Listener&)> serve) : endpoint_(endpoint) {
        const Status status = listener_.listen(endpoint);
        EXPECT_TRUE(status) << status.message;
        endpoint_.port = listener_.port();
        thread_ = std::thread([this, serve = std::move(serve)] { serve(listener_); });
    }
    ~Server() { thread_.join(); }
    Server(const Server&) = delete;
    Server& operator=(const Server&) = delete;

    Endpoint endpoint_;

private:
    Listener listener_;
    std::thread thread_;
};

// Answers `count` messages on one connection.
void echo(Listener& listener, int count) {
    Connection connection;
    ASSERT_TRUE(listener.accept(connection));
    for (int i = 0; i < count; ++i) {
        std::string message;
        ASSERT_TRUE(connection.receive(message));
        ASSERT_TRUE(connection.send("re:" + message));
    }
}

}  // namespace

TEST(Net, ExchangesMessagesOverOneConnection) {
    Server server(local(), [](Listener& listener) { echo(listener, 3); });
    Client client(server.endpoint_);
    std::string reply;
    for (const std::string& request : {std::string("hello"), std::string(), std::string("a\0b", 3)}) {
        const Status status = client.exchange(request, reply);
        ASSERT_TRUE(status) << status.message;
        EXPECT_EQ(reply, "re:" + request);
    }
}

TEST(Net, SupportsEveryLengthFormat) {
    for (std::size_t bytes = 1; bytes <= 4; ++bytes) {
        for (const bool includes_itself : {false, true}) {
            Server server(local({bytes, includes_itself, 200000}), [](Listener& listener) { echo(listener, 1); });
            Client client(server.endpoint_);
            const std::string request(bytes == 1 ? 200 : bytes == 2 ? 60000 : 150000, 'x');
            std::string reply;
            const Status status = client.exchange(request, reply);
            ASSERT_TRUE(status) << status.message;
            EXPECT_EQ(reply, "re:" + request);
        }
    }
}

TEST(Net, WritesTheLengthInBigEndianOrder) {
    // The server reads the same bytes with a one-byte length of 0 and then a message of 2 bytes.
    Endpoint raw = local({1, false, 100});
    Server server(raw, [](Listener& listener) {
        Connection connection;
        ASSERT_TRUE(listener.accept(connection));
        std::string message;
        ASSERT_TRUE(connection.receive(message));
        EXPECT_EQ(message, "");
        ASSERT_TRUE(connection.receive(message));
        EXPECT_EQ(message, "ab");
    });
    Endpoint endpoint = server.endpoint_;
    endpoint.framing = {2, false, 100};
    Connection connection;
    ASSERT_TRUE(Connection::open(endpoint, connection));
    ASSERT_TRUE(connection.send("ab"));
}

TEST(Net, ReconnectsAfterTheOtherSideClosed) {
    std::atomic<bool> closed{false};
    Server server(local(), [&](Listener& listener) {
        echo(listener, 1);
        closed = true;
        echo(listener, 1);
    });
    Client client(server.endpoint_);
    std::string reply;
    ASSERT_TRUE(client.exchange("1", reply));
    while (!closed) std::this_thread::yield();
    std::this_thread::sleep_for(milliseconds(100));  // lets the close arrive
    const Status status = client.exchange("2", reply);
    ASSERT_TRUE(status) << status.message;
    EXPECT_EQ(reply, "re:2");
}

TEST(Net, ALateReplyIsNotUsedForTheNextRequest) {
    Server server(local(), [](Listener& listener) {
        Connection first;
        ASSERT_TRUE(listener.accept(first));
        std::string message;
        ASSERT_TRUE(first.receive(message));
        // Answer the first request only after the client has given up and connected again.
        Connection second;
        ASSERT_TRUE(listener.accept(second));
        first.send("late");
        ASSERT_TRUE(second.receive(message));
        EXPECT_EQ(message, "2");
        ASSERT_TRUE(second.send("right"));
    });
    Endpoint endpoint = server.endpoint_;
    endpoint.receive_timeout = milliseconds(200);
    Client client(endpoint);
    std::string reply;
    EXPECT_EQ(client.exchange("1", reply).code, ErrorCode::timeout);
    EXPECT_EQ(reply, "");
    const Status status = client.exchange("2", reply);
    ASSERT_TRUE(status) << status.message;
    EXPECT_EQ(reply, "right");
}

TEST(Net, NeverSendsARequestTwice) {
    std::atomic<int> received{0};
    Endpoint endpoint = local();
    endpoint.connect_timeout = milliseconds(1000);  // how long the server waits for a second connection
    Server server(endpoint, [&](Listener& listener) {
        Connection connection;
        ASSERT_TRUE(listener.accept(connection));
        std::string message;
        if (connection.receive(message)) ++received;
        connection.close();
        // Nobody may connect again.
        Connection again;
        EXPECT_EQ(listener.accept(again).code, ErrorCode::timeout);
    });
    Client client(server.endpoint_);
    std::string reply;
    EXPECT_EQ(client.exchange("pay", reply).code, ErrorCode::closed);
    EXPECT_EQ(received, 1);
}

TEST(Net, ReportsConnectionProblems) {
    std::uint16_t free_port = 0;
    {
        Listener listener;
        ASSERT_TRUE(listener.listen(local()));
        free_port = listener.port();
    }
    Endpoint endpoint = local();
    endpoint.port = free_port;
    std::string reply;
    const Status refused = Client(endpoint).exchange("x", reply);
    EXPECT_EQ(refused.code, ErrorCode::connect_failed);
    EXPECT_EQ(refused.message.rfind("endpoint local: the connection was not accepted (system error ", 0), 0U);

    endpoint.host = "host.invalid";
    EXPECT_EQ(Client(endpoint).exchange("x", reply).code, ErrorCode::unknown_host);
    endpoint.host = "";
    EXPECT_EQ(Client(endpoint).exchange("x", reply).code, ErrorCode::invalid_endpoint);
    endpoint = local();
    EXPECT_EQ(Client(endpoint).exchange("x", reply).code, ErrorCode::invalid_endpoint);  // no port
    endpoint.port = 1;
    endpoint.framing.length_bytes = 5;
    EXPECT_EQ(Client(endpoint).exchange("x", reply).code, ErrorCode::invalid_endpoint);
}

TEST(Net, LimitsMessageSizes) {
    Server server(local({2, false, 10}), [](Listener& listener) {
        Connection connection;
        ASSERT_TRUE(listener.accept(connection));
        std::string message;
        EXPECT_EQ(connection.receive(message).code, ErrorCode::message_too_large);
        EXPECT_FALSE(connection.is_open());
    });
    Endpoint larger = server.endpoint_;
    larger.framing.max_message_bytes = 20;
    Connection connection;
    ASSERT_TRUE(Connection::open(larger, connection));
    EXPECT_EQ(connection.send(std::string(21, 'x')).code, ErrorCode::message_too_large);
    EXPECT_TRUE(connection.is_open());  // nothing was sent
    EXPECT_TRUE(connection.send(std::string(11, 'x')));
}

TEST(Net, ClosedConnectionsReportErrors) {
    Connection connection;
    std::string message;
    EXPECT_EQ(connection.send("x").code, ErrorCode::closed);
    EXPECT_EQ(connection.receive(message).code, ErrorCode::closed);
}

TEST(Net, ServesSeveralThreadsInTurn) {
    Server server(local(), [](Listener& listener) { echo(listener, 80); });
    Client client(server.endpoint_);
    std::atomic<int> correct{0};
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t) {
        threads.emplace_back([&, t] {
            for (int i = 0; i < 20; ++i) {
                const std::string request = std::to_string(t) + "-" + std::to_string(i);
                std::string reply;
                if (client.exchange(request, reply) && reply == "re:" + request) ++correct;
            }
        });
    }
    for (auto& thread : threads) thread.join();
    EXPECT_EQ(correct, 80);
}

TEST(Net, SendsATransformedMessage) {
    Server server(local(), [](Listener& listener) { echo(listener, 1); });
    const auto message = mt::transform_json(
        mt::generated::card_example::transform,
        R"({"type": "authorization", "card": {"number": "4111111111111111"}, "amount": "50.00", "currency": "USD"})");
    ASSERT_TRUE(message);
    Client client(server.endpoint_);
    std::string reply;
    ASSERT_TRUE(client.exchange(message.output, reply));
    EXPECT_EQ(reply, "re:" + message.output);
}

TEST(Endpoints, LoadFromJson) {
    std::vector<Endpoint> endpoints;
    std::string error;
    ASSERT_TRUE(load_endpoints(R"({"endpoints": [
        {"name": "a", "host": "a.example", "port": 5000},
        {"name": "b", "host": "::1", "port": 1, "connect_timeout_ms": 10, "send_timeout_ms": 20,
         "receive_timeout_ms": 30, "length_bytes": 4, "length_includes_itself": true, "max_message_bytes": 99}]})",
                               endpoints, error))
        << error;
    ASSERT_EQ(endpoints.size(), 2U);
    EXPECT_EQ(endpoints[0].port, 5000);
    EXPECT_EQ(endpoints[0].framing.length_bytes, 2U);
    EXPECT_EQ(endpoints[0].receive_timeout, milliseconds(30000));
    EXPECT_EQ(endpoints[1].connect_timeout, milliseconds(10));
    EXPECT_EQ(endpoints[1].send_timeout, milliseconds(20));
    EXPECT_EQ(endpoints[1].receive_timeout, milliseconds(30));
    EXPECT_EQ(endpoints[1].framing.length_bytes, 4U);
    EXPECT_TRUE(endpoints[1].framing.length_includes_itself);
    EXPECT_EQ(endpoints[1].framing.max_message_bytes, 99U);
}

TEST(Endpoints, ReportProblems) {
    const auto error_of = [](const std::string& entry) {
        std::vector<Endpoint> endpoints;
        std::string error;
        EXPECT_FALSE(load_endpoints(R"({"endpoints": [)" + entry + "]}", endpoints, error)) << entry;
        return error;
    };
    EXPECT_EQ(error_of(R"({"name": "a", "host": "h", "port": 70000})"),
              "endpoint 1: \"port\" must be a whole number from 1 to 65535");
    EXPECT_EQ(error_of(R"({"name": "a", "host": "h", "port": 1, "tls": true})"), "endpoint 1: unknown property \"tls\"");
    EXPECT_EQ(error_of(R"({"name": "a", "host": "h", "port": 1}, {"name": "a", "host": "h", "port": 2})"),
              "endpoint 2: the name \"a\" is already used");
    for (const char* bad : {"1", R"({"host": "h", "port": 1})", R"({"name": "a", "host": "h"})",
                            R"({"name": "a", "host": "h", "port": 1, "port": 2})",
                            R"({"name": "a", "host": "h", "port": 1, "length_bytes": 5})",
                            R"({"name": "a", "host": "h", "port": 1, "send_timeout_ms": 0})"}) {
        EXPECT_NE(error_of(bad), "") << bad;
    }
}
