#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// TCP connections that exchange whole messages with configured endpoints. Independent of the transformation engine.
// The traffic is not encrypted.
namespace mt::net {

// TCP carries a stream of bytes, so each message is preceded by its length as a big-endian number.
struct Framing {
    std::size_t length_bytes = 2;         // 1 to 4
    bool length_includes_itself = false;  // the number also counts the length bytes
    std::size_t max_message_bytes = 65535;
};

struct Endpoint {
    std::string name;
    std::string host;  // name or IPv4 or IPv6 address
    std::uint16_t port = 0;
    std::chrono::milliseconds connect_timeout{5000};
    std::chrono::milliseconds send_timeout{5000};
    std::chrono::milliseconds receive_timeout{30000};
    Framing framing;
};

enum class ErrorCode {
    none,
    invalid_endpoint,
    unknown_host,
    connect_failed,
    timeout,
    closed,  // the other side closed the connection
    message_too_large,
    failed,  // any other network error
};

struct Status {
    ErrorCode code = ErrorCode::none;
    std::string message;  // never contains message content

    explicit operator bool() const { return code == ErrorCode::none; }
};

// One open connection. Not safe to use from several threads at once.
class Connection {
public:
    Connection();
    ~Connection();
    Connection(Connection&& other) noexcept;
    Connection& operator=(Connection&& other) noexcept;

    // Tries every address of the host until one accepts. Looking up the host name is done by the operating system
    // and is not covered by connect_timeout.
    static Status open(const Endpoint& endpoint, Connection& out);

    // Each timeout covers the whole message. After an error the connection is closed, because the position in the
    // byte stream is no longer known.
    Status send(std::string_view message);
    Status receive(std::string& message);

    bool is_open() const;
    void close();

private:
    friend class Listener;
    friend class Client;
    struct Impl;

    // True if the connection is open and the other side has neither closed it nor sent anything.
    bool is_idle() const;

    std::unique_ptr<Impl> impl_;
};

// Keeps one connection to an endpoint and opens it when needed. Safe to use from several threads: exchanges run one
// after another.
class Client {
public:
    explicit Client(Endpoint endpoint) : endpoint_(std::move(endpoint)) {}

    // Sends a request and waits for one reply. A request is never sent twice: after an error the caller cannot know
    // whether the other side processed it, and decides what to do. The connection is closed after an error, so that
    // a late reply is never taken for the reply to the next request.
    Status exchange(std::string_view request, std::string& reply);

    void close();

    const Endpoint& endpoint() const { return endpoint_; }

private:
    const Endpoint endpoint_;
    std::mutex mutex_;
    Connection connection_;
};

// Accepts connections, for tests and local simulators.
class Listener {
public:
    Listener();
    ~Listener();
    Listener(const Listener&) = delete;
    Listener& operator=(const Listener&) = delete;

    // Listens on endpoint.host. Port 0 lets the operating system choose; see port().
    Status listen(const Endpoint& endpoint);
    // Waits at most endpoint.connect_timeout for a connection.
    Status accept(Connection& out);
    std::uint16_t port() const;

private:
    std::unique_ptr<Connection::Impl> impl_;
};

// Reads endpoints from JSON. Returns false with the problem. See the README for the format.
bool load_endpoints(std::string_view json, std::vector<Endpoint>& out, std::string& error);

}  // namespace mt::net
