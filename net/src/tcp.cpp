#include "mt/net/tcp.h"

#include <algorithm>
#include <limits>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#endif

namespace mt::net {
namespace {

using Clock = std::chrono::steady_clock;
using Deadline = Clock::time_point;

// ---------------------------------------------------------------------------------------------------------------
// Differences between Windows and POSIX

#ifdef _WIN32
using Socket = SOCKET;
using IoSize = int;
constexpr Socket kNoSocket = INVALID_SOCKET;
constexpr int kSendFlags = 0;

bool start_sockets() {
    static const bool started = [] {
        WSADATA data;
        return WSAStartup(MAKEWORD(2, 2), &data) == 0;
    }();
    return started;
}
int last_error() { return WSAGetLastError(); }
bool would_block(int error) { return error == WSAEWOULDBLOCK; }
bool in_progress(int error) { return error == WSAEWOULDBLOCK || error == WSAEINPROGRESS; }
bool was_reset(int error) { return error == WSAECONNRESET || error == WSAECONNABORTED; }
bool interrupted(int /*error*/) { return false; }
void close_socket(Socket socket) { closesocket(socket); }
bool make_non_blocking(Socket socket) {
    u_long on = 1;
    return ioctlsocket(socket, FIONBIO, &on) == 0;
}
#else
using Socket = int;
using IoSize = std::size_t;
constexpr Socket kNoSocket = -1;
#ifdef MSG_NOSIGNAL
constexpr int kSendFlags = MSG_NOSIGNAL;  // report a closed connection as an error instead of a signal
#else
constexpr int kSendFlags = 0;
#endif

bool start_sockets() { return true; }
int last_error() { return errno; }
bool would_block(int error) { return error == EAGAIN || error == EWOULDBLOCK; }
bool in_progress(int error) { return error == EINPROGRESS; }
bool was_reset(int error) { return error == ECONNRESET || error == EPIPE; }
bool interrupted(int error) { return error == EINTR; }
void close_socket(Socket socket) { ::close(socket); }
bool make_non_blocking(Socket socket) {
    const int flags = fcntl(socket, F_GETFL, 0);
    return flags != -1 && fcntl(socket, F_SETFL, flags | O_NONBLOCK) != -1 &&
           fcntl(socket, F_SETFD, FD_CLOEXEC) != -1;
}
#endif

enum class Direction { read, write };
enum class WaitResult { ready, timeout, failed };

// Waits until the socket can be read or written, has failed, or the deadline passes.
WaitResult wait_for(Socket socket, Direction direction, Deadline deadline) {
    while (true) {
        const auto left = std::max(std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now()),
                                   std::chrono::milliseconds(0));
#ifdef _WIN32
        // select, because WSAPoll does not report failed connection attempts on all versions of Windows.
        fd_set ready;
        fd_set failed;
        FD_ZERO(&ready);
        FD_ZERO(&failed);
        FD_SET(socket, &ready);
        FD_SET(socket, &failed);
        timeval time{};
        time.tv_sec = static_cast<long>(left.count() / 1000);
        time.tv_usec = static_cast<long>(left.count() % 1000 * 1000);
        const int count = select(0, direction == Direction::read ? &ready : nullptr,
                                 direction == Direction::write ? &ready : nullptr, &failed, &time);
#else
        pollfd entry{};
        entry.fd = socket;
        entry.events = direction == Direction::read ? POLLIN : POLLOUT;
        const auto limit = static_cast<std::int64_t>(std::numeric_limits<int>::max());
        const int count = poll(&entry, 1, static_cast<int>(std::min<std::int64_t>(left.count(), limit)));
#endif
        if (count > 0) return WaitResult::ready;
        if (count < 0 && !interrupted(last_error())) return WaitResult::failed;
        if (Clock::now() >= deadline) return WaitResult::timeout;
    }
}

Status fail(ErrorCode code, const Endpoint& endpoint, const std::string& problem) {
    const std::string name = endpoint.name.empty() ? endpoint.host + ":" + std::to_string(endpoint.port) : endpoint.name;
    return Status{code, "endpoint " + name + ": " + problem};
}

std::string with_error(const char* problem, int error) {
    return std::string(problem) + " (system error " + std::to_string(error) + ")";
}

// The largest message that both the limit and the length bytes allow.
std::size_t message_limit(const Framing& framing) {
    const std::uint64_t largest = (std::uint64_t{1} << (8 * framing.length_bytes)) - 1 -
                                  (framing.length_includes_itself ? framing.length_bytes : 0);
    return static_cast<std::size_t>(std::min<std::uint64_t>(largest, framing.max_message_bytes));
}

Status check(const Endpoint& endpoint, bool port_required) {
    if (endpoint.host.empty()) return fail(ErrorCode::invalid_endpoint, endpoint, "has no host");
    if (port_required && endpoint.port == 0) return fail(ErrorCode::invalid_endpoint, endpoint, "has no port");
    if (endpoint.framing.length_bytes < 1 || endpoint.framing.length_bytes > 4) {
        return fail(ErrorCode::invalid_endpoint, endpoint, "length_bytes must be from 1 to 4");
    }
    if (!start_sockets()) return fail(ErrorCode::failed, endpoint, "the network is not available");
    return {};
}

struct AddressList {
    addrinfo* first = nullptr;
    AddressList() = default;
    AddressList(const AddressList&) = delete;
    AddressList& operator=(const AddressList&) = delete;
    ~AddressList() {
        if (first != nullptr) freeaddrinfo(first);
    }
};

bool resolve(const Endpoint& endpoint, AddressList& out) {
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    return getaddrinfo(endpoint.host.c_str(), std::to_string(endpoint.port).c_str(), &hints, &out.first) == 0;
}

}  // namespace

struct Connection::Impl {
    Impl(Socket open_socket, const Endpoint& target) : socket(open_socket), endpoint(target) {}
    ~Impl() { close_socket(socket); }
    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;

    // Settings for sockets that carry messages.
    bool prepare() const {
        const int on = 1;
#ifdef SO_NOSIGPIPE
        setsockopt(socket, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof on);
#endif
        // Small messages must not wait to be combined, and dead connections should be noticed eventually.
        setsockopt(socket, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&on), sizeof on);
        setsockopt(socket, SOL_SOCKET, SO_KEEPALIVE, reinterpret_cast<const char*>(&on), sizeof on);
        return make_non_blocking(socket);
    }

    Status write_all(std::string_view data, Deadline deadline) const {
        while (!data.empty()) {
            const auto size = static_cast<IoSize>(std::min<std::size_t>(data.size(), 1U << 20U));
            const auto sent = ::send(socket, data.data(), size, kSendFlags);
            if (sent >= 0) {
                data.remove_prefix(static_cast<std::size_t>(sent));
                continue;
            }
            const Status status = wait_after(Direction::write, deadline, "sending");
            if (!status) return status;
        }
        return {};
    }

    Status read_all(char* data, std::size_t size, Deadline deadline) const {
        while (size > 0) {
            const auto received = ::recv(socket, data, static_cast<IoSize>(std::min<std::size_t>(size, 1U << 20U)), 0);
            if (received == 0) return fail(ErrorCode::closed, endpoint, "the other side closed the connection");
            if (received > 0) {
                data += received;
                size -= static_cast<std::size_t>(received);
                continue;
            }
            const Status status = wait_after(Direction::read, deadline, "receiving");
            if (!status) return status;
        }
        return {};
    }

    // Handles a failed send or recv: waits if the socket was only not ready yet.
    Status wait_after(Direction direction, Deadline deadline, const char* activity) const {
        const int error = last_error();
        if (interrupted(error)) return {};
        if (was_reset(error)) return fail(ErrorCode::closed, endpoint, "the other side closed the connection");
        if (!would_block(error)) return fail(ErrorCode::failed, endpoint, with_error(activity, error) + " failed");
        switch (wait_for(socket, direction, deadline)) {
            case WaitResult::ready: return {};
            case WaitResult::timeout: return fail(ErrorCode::timeout, endpoint, std::string(activity) + " timed out");
            case WaitResult::failed: break;
        }
        return fail(ErrorCode::failed, endpoint, with_error("waiting failed", last_error()));
    }

    Socket socket;
    Endpoint endpoint;
};

Connection::Connection() = default;
Connection::~Connection() = default;
Connection::Connection(Connection&& other) noexcept = default;
Connection& Connection::operator=(Connection&& other) noexcept = default;

bool Connection::is_open() const { return impl_ != nullptr; }
void Connection::close() { impl_.reset(); }

Status Connection::open(const Endpoint& endpoint, Connection& out) {
    out.close();
    Status status = check(endpoint, true);
    if (!status) return status;
    AddressList addresses;
    if (!resolve(endpoint, addresses)) return fail(ErrorCode::unknown_host, endpoint, "the host name is not known");

    const Deadline deadline = Clock::now() + endpoint.connect_timeout;
    status = fail(ErrorCode::connect_failed, endpoint, "the host has no usable address");
    for (const addrinfo* address = addresses.first; address != nullptr; address = address->ai_next) {
        const Socket socket = ::socket(address->ai_family, address->ai_socktype, address->ai_protocol);
        if (socket == kNoSocket) continue;
        auto impl = std::make_unique<Impl>(socket, endpoint);
        if (!impl->prepare()) continue;

        int error = 0;
        if (::connect(socket, address->ai_addr, static_cast<socklen_t>(address->ai_addrlen)) != 0) {
            error = last_error();
            if (in_progress(error)) {
                const WaitResult wait = wait_for(socket, Direction::write, deadline);
                if (wait == WaitResult::timeout) return fail(ErrorCode::timeout, endpoint, "connecting timed out");
                socklen_t size = sizeof error;
                if (getsockopt(socket, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &size) != 0) {
                    error = last_error();
                }
            }
        }
        if (error == 0) {
            out.impl_ = std::move(impl);
            return {};
        }
        status = fail(ErrorCode::connect_failed, endpoint, with_error("the connection was not accepted", error));
    }
    return status;
}

Status Connection::send(std::string_view message) {
    if (!is_open()) return Status{ErrorCode::closed, "the connection is not open"};
    const Endpoint& endpoint = impl_->endpoint;
    const Framing& framing = endpoint.framing;
    if (message.size() > message_limit(framing)) {
        return fail(ErrorCode::message_too_large, endpoint, "the message is too large to send");  // nothing was sent
    }
    const std::size_t length = message.size() + (framing.length_includes_itself ? framing.length_bytes : 0);
    std::string frame;
    frame.reserve(framing.length_bytes + message.size());
    for (std::size_t i = framing.length_bytes; i-- > 0;) frame += static_cast<char>((length >> (8 * i)) & 0xFFU);
    frame += message;
    Status status = impl_->write_all(frame, Clock::now() + endpoint.send_timeout);
    if (!status) close();
    return status;
}

Status Connection::receive(std::string& message) {
    message.clear();
    if (!is_open()) return Status{ErrorCode::closed, "the connection is not open"};
    const Endpoint endpoint = impl_->endpoint;  // a copy, because an error closes the connection
    const Framing& framing = endpoint.framing;
    const Deadline deadline = Clock::now() + endpoint.receive_timeout;

    char header[4] = {};
    Status status = impl_->read_all(header, framing.length_bytes, deadline);
    if (status) {
        std::uint64_t length = 0;
        for (std::size_t i = 0; i < framing.length_bytes; ++i) length = length << 8U | static_cast<unsigned char>(header[i]);
        const std::uint64_t own_size = framing.length_includes_itself ? framing.length_bytes : 0;
        if (length < own_size) {
            status = fail(ErrorCode::failed, endpoint, "received an invalid message length");
        } else if (length - own_size > message_limit(framing)) {
            status = fail(ErrorCode::message_too_large, endpoint, "the received message is too large");
        } else {
            message.resize(static_cast<std::size_t>(length - own_size));
            status = impl_->read_all(message.data(), message.size(), deadline);
        }
    }
    if (!status) {
        message.clear();
        close();
    }
    return status;
}

bool Connection::is_idle() const {
    if (!is_open()) return false;
    char byte = 0;
    return ::recv(impl_->socket, &byte, 1, MSG_PEEK) < 0 && would_block(last_error());
}

Status Client::exchange(std::string_view request, std::string& reply) {
    const std::lock_guard<std::mutex> lock(mutex_);
    reply.clear();
    // A connection that was closed, or that holds data nobody asked for, cannot be used for a new request.
    if (!connection_.is_idle()) {
        const Status status = Connection::open(endpoint_, connection_);
        if (!status) return status;
    }
    const Status status = connection_.send(request);
    return status ? connection_.receive(reply) : status;
}

void Client::close() {
    const std::lock_guard<std::mutex> lock(mutex_);
    connection_.close();
}

Listener::Listener() = default;
Listener::~Listener() = default;

Status Listener::listen(const Endpoint& endpoint) {
    impl_.reset();
    Status status = check(endpoint, false);
    if (!status) return status;
    AddressList addresses;
    if (!resolve(endpoint, addresses)) return fail(ErrorCode::unknown_host, endpoint, "the host name is not known");
    for (const addrinfo* address = addresses.first; address != nullptr; address = address->ai_next) {
        const Socket socket = ::socket(address->ai_family, address->ai_socktype, address->ai_protocol);
        if (socket == kNoSocket) continue;
        auto impl = std::make_unique<Connection::Impl>(socket, endpoint);
        const int on = 1;
#ifdef _WIN32
        // On Windows SO_REUSEADDR would let another program take over the port.
        setsockopt(socket, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&on), sizeof on);
#else
        setsockopt(socket, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
#endif
        if (make_non_blocking(socket) &&
            ::bind(socket, address->ai_addr, static_cast<socklen_t>(address->ai_addrlen)) == 0 &&
            ::listen(socket, SOMAXCONN) == 0) {
            impl_ = std::move(impl);
            return {};
        }
        status = fail(ErrorCode::failed, endpoint, with_error("cannot listen", last_error()));
    }
    return status ? fail(ErrorCode::failed, endpoint, "the host has no usable address") : status;
}

Status Listener::accept(Connection& out) {
    out.close();
    if (!impl_) return Status{ErrorCode::closed, "the listener is not open"};
    const Endpoint& endpoint = impl_->endpoint;
    const Deadline deadline = Clock::now() + endpoint.connect_timeout;
    while (true) {
        const Socket socket = ::accept(impl_->socket, nullptr, nullptr);
        if (socket != kNoSocket) {
            auto impl = std::make_unique<Connection::Impl>(socket, endpoint);
            if (!impl->prepare()) return fail(ErrorCode::failed, endpoint, "cannot prepare the connection");
            out.impl_ = std::move(impl);
            return {};
        }
        const Status status = impl_->wait_after(Direction::read, deadline, "accepting");
        if (!status) return status;
    }
}

std::uint16_t Listener::port() const {
    sockaddr_storage address{};
    socklen_t size = sizeof address;
    if (!impl_ || getsockname(impl_->socket, reinterpret_cast<sockaddr*>(&address), &size) != 0) return 0;
    const std::uint16_t port = address.ss_family == AF_INET6
                                   ? reinterpret_cast<const sockaddr_in6*>(&address)->sin6_port
                                   : reinterpret_cast<const sockaddr_in*>(&address)->sin_port;
    return ntohs(port);
}

}  // namespace mt::net
