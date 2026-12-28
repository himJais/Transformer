#include "mt/json.h"

#include <nlohmann/json.hpp>

namespace mt {
namespace {

// Builds a JsonNode from parser events. Decimals are built from the source text of each number; the double that
// the library also passes to number_float is ignored.
class Builder final : public nlohmann::json_sax<nlohmann::json> {
public:
    explicit Builder(JsonNode& root) { stack_.push_back(&root); }

    std::string error;

    bool null() override { return add(JsonNode{}); }

    bool boolean(bool value) override {
        JsonNode node;
        node.kind = JsonNode::Kind::boolean;
        node.boolean = value;
        return add(std::move(node));
    }

    bool number_integer(number_integer_t value) override { return add_number(std::to_string(value)); }
    bool number_unsigned(number_unsigned_t value) override { return add_number(std::to_string(value)); }
    bool number_float(number_float_t /*value*/, const string_t& source) override { return add_number(source); }

    bool string(string_t& value) override {
        JsonNode node;
        node.kind = JsonNode::Kind::text;
        node.text = std::move(value);
        return add(std::move(node));
    }

    bool binary(binary_t& /*value*/) override { return false; }

    bool start_object(std::size_t /*size*/) override { return open(JsonNode::Kind::object); }
    bool start_array(std::size_t /*size*/) override { return open(JsonNode::Kind::array); }
    bool end_object() override { return close(); }
    bool end_array() override { return close(); }

    bool key(string_t& value) override {
        key_ = std::move(value);
        return true;
    }

    // The library's own message can quote the input, so only the position is reported.
    bool parse_error(std::size_t position, const std::string& /*token*/,
                     const nlohmann::detail::exception& /*details*/) override {
        error = "input is not valid JSON (at byte " + std::to_string(position) + ")";
        return false;
    }

private:
    // stack_ holds the open containers. The first entry is the root, which is filled by the first value.
    JsonNode* place(JsonNode node) {
        JsonNode& parent = *stack_.back();
        if (!root_filled_) {
            root_filled_ = true;
            parent = std::move(node);
            return &parent;
        }
        if (parent.kind == JsonNode::Kind::object) {
            parent.members.emplace_back(std::move(key_), std::move(node));
            return &parent.members.back().second;
        }
        parent.items.push_back(std::move(node));
        return &parent.items.back();
    }

    bool add(JsonNode node) {
        place(std::move(node));
        return true;
    }

    bool add_number(const std::string& source) {
        JsonNode node;
        auto number = Decimal::parse(source);
        node.kind = number ? JsonNode::Kind::number : JsonNode::Kind::oversized_number;
        if (number) node.number = *std::move(number);
        return add(std::move(node));
    }

    bool open(JsonNode::Kind kind) {
        if (stack_.size() > static_cast<std::size_t>(kMaxJsonDepth)) {
            error = "input is nested more than " + std::to_string(kMaxJsonDepth) + " levels deep";
            return false;
        }
        JsonNode node;
        node.kind = kind;
        // Pointers on the stack stay valid: a container only grows while it is the innermost open one.
        stack_.push_back(place(std::move(node)));
        return true;
    }

    bool close() {
        stack_.pop_back();
        return true;
    }

    std::vector<JsonNode*> stack_;
    std::string key_;
    bool root_filled_ = false;
};

void append_text(std::string& out, const std::string& text) {
    static const char* const hex = "0123456789abcdef";
    out += '"';
    for (const char c : text) {
        const auto byte = static_cast<unsigned char>(c);
        if (c == '"' || c == '\\') {
            out += '\\';
            out += c;
        } else if (byte < 0x20U) {
            out += "\\u00";
            out += hex[byte >> 4U];
            out += hex[byte & 0xFU];
        } else {
            out += c;
        }
    }
    out += '"';
}

void append_node(std::string& out, const JsonNode& node) {
    switch (node.kind) {
        case JsonNode::Kind::null:
        case JsonNode::Kind::oversized_number: out += "null"; break;
        case JsonNode::Kind::boolean: out += node.boolean ? "true" : "false"; break;
        case JsonNode::Kind::number: out += node.number.to_string(); break;
        case JsonNode::Kind::text: append_text(out, node.text); break;
        case JsonNode::Kind::array:
            out += '[';
            for (std::size_t i = 0; i < node.items.size(); ++i) {
                if (i > 0) out += ',';
                append_node(out, node.items[i]);
            }
            out += ']';
            break;
        case JsonNode::Kind::object:
            out += '{';
            for (std::size_t i = 0; i < node.members.size(); ++i) {
                if (i > 0) out += ',';
                append_text(out, node.members[i].first);
                out += ':';
                append_node(out, node.members[i].second);
            }
            out += '}';
            break;
    }
}

}  // namespace

const JsonNode* JsonNode::find(std::string_view name) const {
    for (auto it = members.rbegin(); it != members.rend(); ++it) {
        if (it->first == name) return &it->second;
    }
    return nullptr;
}

bool parse_json(std::string_view text, JsonNode& out, std::string& error) {
    out = JsonNode{};
    Builder builder(out);
    if (nlohmann::json::sax_parse(text.begin(), text.end(), &builder)) return true;
    error = builder.error.empty() ? "input is not valid JSON" : builder.error;
    return false;
}

namespace {

// Follows the path as far as `position` gives list indexes. On ok, `node` is neither null nor missing.
ReadStatus follow(const std::vector<PathStep>& steps, const Position& position, const JsonNode*& node) {
    std::size_t list = 0;
    for (const PathStep& step : steps) {
        if (node->kind != JsonNode::Kind::object) return ReadStatus::wrong_type;
        node = node->find(step.name);
        if (node == nullptr) return ReadStatus::missing;
        if (node->kind == JsonNode::Kind::null) return ReadStatus::null_value;
        if (!step.is_list || list >= position.size()) continue;
        if (node->kind != JsonNode::Kind::array) return ReadStatus::wrong_type;
        if (position[list] >= node->items.size()) return ReadStatus::missing;
        node = &node->items[position[list++]];
        if (node->kind == JsonNode::Kind::null) return ReadStatus::null_value;
    }
    return ReadStatus::ok;
}

}  // namespace

ReadStatus JsonReader::read(const FieldInfo& field, const Position& position, Value& out) const {
    const JsonNode* node = &document_;
    const ReadStatus status = follow(field.steps, position, node);
    if (status != ReadStatus::ok) return status;
    if (field.type == Type::text && node->kind == JsonNode::Kind::text) {
        out = node->text;
    } else if (field.type == Type::number && node->kind == JsonNode::Kind::number) {
        out = node->number;
    } else if (field.type == Type::boolean && node->kind == JsonNode::Kind::boolean) {
        out = node->boolean;
    } else {
        return ReadStatus::wrong_type;
    }
    return ReadStatus::ok;
}

ReadStatus JsonReader::list_size(const ListInfo& list, const Position& parent, std::size_t& out) const {
    const JsonNode* node = &document_;
    const ReadStatus status = follow(list.steps, parent, node);
    if (status != ReadStatus::ok) return status;
    if (node->kind != JsonNode::Kind::array) return ReadStatus::wrong_type;
    out = node->items.size();
    return ReadStatus::ok;
}

// Creates missing objects on the way. Lists on the way were created by write_list.
JsonNode& JsonWriter::locate(const std::vector<PathStep>& steps, const Position& position) {
    JsonNode* node = &document_;
    std::size_t list = 0;
    for (const PathStep& step : steps) {
        node->kind = JsonNode::Kind::object;
        JsonNode* child = nullptr;
        for (auto& member : node->members) {
            if (member.first == step.name) child = &member.second;
        }
        if (child == nullptr) {
            node->members.emplace_back(step.name, JsonNode{});
            child = &node->members.back().second;
        }
        node = child;
        if (step.is_list && list < position.size()) node = &node->items.at(position[list++]);
    }
    return *node;
}

void JsonWriter::write_list(const ListInfo& list, const Position& parent, std::size_t size) {
    JsonNode item;
    if (!list.items_are_values) item.kind = JsonNode::Kind::object;
    JsonNode& node = locate(list.steps, parent);
    node.kind = JsonNode::Kind::array;
    node.items.assign(size, item);
}

void JsonWriter::write(const FieldInfo& field, const Position& position, const Value& value) {
    JsonNode& node = locate(field.steps, position);
    if (const auto* text = std::get_if<std::string>(&value)) {
        node.kind = JsonNode::Kind::text;
        node.text = *text;
    } else if (const auto* number = std::get_if<Decimal>(&value)) {
        node.kind = JsonNode::Kind::number;
        node.number = *number;
    } else {
        node.kind = JsonNode::Kind::boolean;
        node.boolean = std::get<bool>(value);
    }
}

std::string JsonWriter::to_string() const {
    std::string out;
    append_node(out, document_);
    return out;
}

JsonResult transform_json(TransformFunction transform, std::string_view input, const Options& options) {
    JsonResult result;
    JsonNode document;
    if (!parse_json(input, document, result.message)) {
        result.code = ErrorCode::invalid_input;
        return result;
    }
    if (document.kind != JsonNode::Kind::object) {
        result.code = ErrorCode::invalid_input;
        result.message = "input must be a JSON object";
        return result;
    }
    JsonWriter writer;
    static_cast<Result&>(result) = transform(JsonReader(document), writer, options);
    if (result) result.output = writer.to_string();
    return result;
}

}  // namespace mt
