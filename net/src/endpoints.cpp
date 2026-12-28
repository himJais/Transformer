#include <algorithm>
#include <set>
#include <stdexcept>

#include "mt/json.h"
#include "mt/net/tcp.h"

namespace mt::net {
namespace {

using Kind = JsonNode::Kind;

// Throws std::runtime_error with the problem.
class EndpointReader {
public:
    explicit EndpointReader(const JsonNode& entry) : entry_(entry) {}

    Endpoint read() {
        if (entry_.kind != Kind::object) throw std::runtime_error("must be an object");
        Endpoint endpoint;
        endpoint.name = text("name");
        endpoint.host = text("host");
        endpoint.port = static_cast<std::uint16_t>(number("port", 1, 65535, 0));
        endpoint.connect_timeout = milliseconds("connect_timeout_ms", endpoint.connect_timeout);
        endpoint.send_timeout = milliseconds("send_timeout_ms", endpoint.send_timeout);
        endpoint.receive_timeout = milliseconds("receive_timeout_ms", endpoint.receive_timeout);
        Framing& framing = endpoint.framing;
        framing.length_bytes = static_cast<std::size_t>(number("length_bytes", 1, 4, 2));
        framing.max_message_bytes = static_cast<std::size_t>(number("max_message_bytes", 1, 100000000, 65535));
        if (const JsonNode* node = take("length_includes_itself")) {
            if (node->kind != Kind::boolean) throw std::runtime_error("\"length_includes_itself\" must be true or false");
            framing.length_includes_itself = node->boolean;
        }
        for (const auto& member : entry_.members) {
            if (known_.count(member.first) == 0) throw std::runtime_error("unknown property \"" + member.first + "\"");
        }
        if (entry_.members.size() != found_) throw std::runtime_error("a property is repeated");
        return endpoint;
    }

private:
    const JsonNode* take(const std::string& name) {
        known_.insert(name);
        const JsonNode* node = entry_.find(name);
        if (node != nullptr) ++found_;
        return node;
    }

    std::string text(const std::string& name) {
        const JsonNode* node = take(name);
        if (node == nullptr || node->kind != Kind::text || node->text.empty()) {
            throw std::runtime_error("\"" + name + "\" must be given as text");
        }
        return node->text;
    }

    // A fallback of 0 makes the property mandatory.
    std::int64_t number(const std::string& name, std::int64_t smallest, std::int64_t largest, std::int64_t fallback) {
        const JsonNode* node = take(name);
        if (node == nullptr && fallback != 0) return fallback;
        const auto value = node != nullptr && node->kind == Kind::number ? node->number.to_integer() : std::nullopt;
        if (!value || *value < smallest || *value > largest) {
            throw std::runtime_error("\"" + name + "\" must be a whole number from " + std::to_string(smallest) + " to " +
                                     std::to_string(largest));
        }
        return *value;
    }

    std::chrono::milliseconds milliseconds(const std::string& name, std::chrono::milliseconds fallback) {
        return std::chrono::milliseconds(number(name, 1, 3600000, fallback.count()));
    }

    const JsonNode& entry_;
    std::set<std::string> known_;
    std::size_t found_ = 0;
};

}  // namespace

bool load_endpoints(std::string_view json, std::vector<Endpoint>& out, std::string& error) {
    out.clear();
    JsonNode root;
    if (!parse_json(json, root, error)) return false;
    const JsonNode* entries = root.find("endpoints");
    if (root.kind != Kind::object || root.members.size() != 1 || entries == nullptr || entries->kind != Kind::array) {
        error = "must be an object whose only property is the list \"endpoints\"";
        return false;
    }
    std::vector<Endpoint> endpoints;
    for (std::size_t i = 0; i < entries->items.size(); ++i) {
        try {
            Endpoint endpoint = EndpointReader(entries->items[i]).read();
            const bool repeated = std::any_of(endpoints.begin(), endpoints.end(),
                                              [&](const Endpoint& other) { return other.name == endpoint.name; });
            if (repeated) throw std::runtime_error("the name \"" + endpoint.name + "\" is already used");
            endpoints.push_back(std::move(endpoint));
        } catch (const std::runtime_error& problem) {
            error = "endpoint " + std::to_string(i + 1) + ": " + problem.what();
            return false;
        }
    }
    out = std::move(endpoints);
    return true;
}

}  // namespace mt::net
