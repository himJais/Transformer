#include "mt/message.h"

namespace mt {

const char* to_string(Type type) {
    switch (type) {
        case Type::text: return "text";
        case Type::number: return "number";
        case Type::boolean: return "boolean";
        case Type::date: return "date";
    }
    return "unknown";
}

Type type_of(const Value& value) {
    if (std::holds_alternative<std::string>(value)) return Type::text;
    if (std::holds_alternative<Decimal>(value)) return Type::number;
    if (std::holds_alternative<bool>(value)) return Type::boolean;
    return Type::date;
}

std::string format_path(const std::vector<PathStep>& steps, const Position& position) {
    std::string text;
    std::size_t list = 0;
    for (const PathStep& step : steps) {
        if (!text.empty()) text += '.';
        if (step.name.find_first_of(".[]`") == std::string::npos) {
            text += step.name;
        } else {
            text += '`';
            for (const char c : step.name) text += c == '`' ? std::string("``") : std::string(1, c);
            text += '`';
        }
        if (!step.is_list) continue;
        text += list < position.size() ? "[" + std::to_string(position[list]) + "]" : "[]";
        ++list;
    }
    return text;
}

std::size_t text_length(std::string_view utf8) {
    std::size_t length = 0;
    for (const char c : utf8) {
        if ((static_cast<unsigned char>(c) & 0xC0U) != 0x80U) ++length;
    }
    return length;
}

bool fits(const FieldInfo& field, const Value& value) {
    if (type_of(value) != field.type) return false;
    if (field.max_length == 0) return true;
    if (const auto* text = std::get_if<std::string>(&value)) return text_length(*text) <= field.max_length;
    if (const auto* number = std::get_if<Decimal>(&value)) return number->digit_count() <= field.max_length;
    return true;
}

}  // namespace mt
