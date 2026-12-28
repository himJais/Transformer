#pragma once

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "mt/transform.h"

namespace mt {

// A JSON value that keeps numbers exact.
struct JsonNode {
    enum class Kind {
        null,
        boolean,
        number,
        oversized_number,  // more digits than Decimal supports
        text,
        array,
        object,
    };

    Kind kind = Kind::null;
    bool boolean = false;
    Decimal number;
    std::string text;
    std::vector<JsonNode> items;
    std::vector<std::pair<std::string, JsonNode>> members;  // in source order

    // Null if absent. If a name is repeated, the last one counts.
    const JsonNode* find(std::string_view name) const;
};

inline constexpr int kMaxJsonDepth = 64;

// Returns false and describes the problem, without quoting the input, if the text is not valid JSON.
bool parse_json(std::string_view text, JsonNode& out, std::string& error);

class JsonReader : public Reader {
public:
    // The document must outlive the reader.
    explicit JsonReader(const JsonNode& document) : document_(document) {}
    ReadStatus read(const FieldInfo& field, const Position& position, Value& out) const override;
    ReadStatus list_size(const ListInfo& list, const Position& parent, std::size_t& out) const override;

private:
    const JsonNode& document_;
};

class JsonWriter : public Writer {
public:
    JsonWriter() { document_.kind = JsonNode::Kind::object; }
    void write_list(const ListInfo& list, const Position& parent, std::size_t size) override;
    void write(const FieldInfo& field, const Position& position, const Value& value) override;
    std::string to_string() const;

private:
    JsonNode& locate(const std::vector<PathStep>& steps, const Position& position);

    JsonNode document_;
};

struct JsonResult : Result {
    std::string output;  // empty unless the transformation succeeded
};

// Parses the input, runs the transformation and returns compact JSON.
JsonResult transform_json(TransformFunction transform, std::string_view input, const Options& options = {});

}  // namespace mt
