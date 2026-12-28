#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "mt/decimal.h"

namespace mt {

enum class Type { text, number, boolean };

const char* to_string(Type type);

using Value = std::variant<std::string, Decimal, bool>;

Type type_of(const Value& value);

// One field of a message definition.
struct FieldInfo {
    std::size_t index = 0;           // position in the message definition
    std::string path;                // as configured, for messages
    std::vector<std::string> names;  // the path split into names
    Type type = Type::text;
    std::size_t max_length = 0;  // 0 means no limit
    bool mandatory = false;
    bool sensitive = false;
};

// True if the value has the field's type and is not too long.
bool fits(const FieldInfo& field, const Value& value);

// Characters (Unicode code points) in UTF-8 text.
std::size_t text_length(std::string_view utf8);

enum class ReadStatus { ok, missing, null_value, wrong_type };

// Message formats implement these two interfaces. Generated code uses nothing else.
class Reader {
public:
    virtual ~Reader() = default;
    // On ok, `out` holds a value of type field.type. Must be safe to call from several threads.
    virtual ReadStatus read(const FieldInfo& field, Value& out) const = 0;
};

class Writer {
public:
    virtual ~Writer() = default;
    // Called at most once per field, in message definition order, and only for accepted messages.
    virtual void write(const FieldInfo& field, const Value& value) = 0;
};

}  // namespace mt
