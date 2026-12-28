#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "mt/datetime.h"
#include "mt/decimal.h"

namespace mt {

// Dates exist only inside rules. Message fields hold text, numbers and booleans.
enum class Type { text, number, boolean, date };

const char* to_string(Type type);

using Value = std::variant<std::string, Decimal, bool, DateTime>;

Type type_of(const Value& value);

struct PathStep {
    std::string name;
    bool is_list = false;  // written name[]
};

// Identifies one item in each list of a path, outermost first, counted from 0. May be longer than a path needs;
// the extra entries are then ignored.
using Position = std::vector<std::size_t>;

// The path as text. Each "[]" shows its index if `position` has one.
std::string format_path(const std::vector<PathStep>& steps, const Position& position = {});

// One field of a message definition.
struct FieldInfo {
    std::size_t index = 0;  // number of the field in the message definition, from 0
    std::vector<PathStep> steps;
    Type type = Type::text;
    std::size_t max_length = 0;  // 0 means no limit
    bool mandatory = false;
    bool sensitive = false;
};

// A list in a message. The last step is the list itself.
struct ListInfo {
    std::vector<PathStep> steps;
    bool items_are_values = false;  // items are plain values, as in tags[], instead of objects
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
    virtual ReadStatus read(const FieldInfo& field, const Position& position, Value& out) const = 0;
    // On ok, `out` holds the number of items. `parent` identifies the enclosing items.
    virtual ReadStatus list_size(const ListInfo& list, const Position& parent, std::size_t& out) const = 0;
};

class Writer {
public:
    virtual ~Writer() = default;
    // Both are called only for accepted messages.
    // Called once for each list before anything in it is written. Items without values must be kept.
    virtual void write_list(const ListInfo& list, const Position& parent, std::size_t size) = 0;
    // Called at most once for each field and position, in message definition order.
    virtual void write(const FieldInfo& field, const Position& position, const Value& value) = 0;
};

}  // namespace mt
