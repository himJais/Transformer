#include "mt/functions.h"

#include <algorithm>
#include <stdexcept>

namespace mt {
namespace {

using Text = std::string;

// Guards against rules that would build enormous text.
constexpr std::int64_t kMaxTextLength = 1000000;

// A whole number of characters or decimal places.
std::optional<std::size_t> to_count(const Decimal& value) {
    const auto number = value.to_integer();
    if (!number || *number < 0 || *number > kMaxTextLength) return std::nullopt;
    return static_cast<std::size_t>(*number);
}

// Byte offset of the character with the given index, or the size of the text if it is shorter.
std::size_t offset_of(const Text& text, std::size_t character) {
    std::size_t offset = 0;
    while (offset < text.size()) {
        if ((static_cast<unsigned char>(text[offset]) & 0xC0U) != 0x80U && character-- == 0) break;
        ++offset;
    }
    return offset;
}

std::optional<Text> concat(const std::vector<Text>& parts) {
    Text out;
    for (const Text& part : parts) out += part;
    return out;
}

std::optional<Text> substring_length(const Text& text, const Decimal& start, const Decimal& length) {
    const auto first = to_count(start);
    const auto count = to_count(length);
    if (!first || *first == 0 || !count) return std::nullopt;
    const std::size_t begin = offset_of(text, *first - 1);
    const std::size_t end = offset_of(text, *first - 1 + *count);
    return text.substr(begin, end - begin);
}

std::optional<Text> substring(const Text& text, const Decimal& start) {
    return substring_length(text, start, Decimal(kMaxTextLength));
}

std::optional<Text> trim(const Text& text) {
    static const char* const spaces = " \t\r\n";
    const std::size_t first = text.find_first_not_of(spaces);
    if (first == Text::npos) return Text();
    return text.substr(first, text.find_last_not_of(spaces) - first + 1);
}

std::optional<Text> upper(const Text& text) {
    Text out = text;
    for (char& c : out) {
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    }
    return out;
}

std::optional<Text> lower(const Text& text) {
    Text out = text;
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

std::optional<Text> padding(const Text& text, const Decimal& length, const Text& pad) {
    const auto wanted = to_count(length);
    if (!wanted || text_length(pad) != 1) return std::nullopt;
    Text out;
    for (std::size_t have = text_length(text); have < *wanted; ++have) out += pad;
    return out;
}

std::optional<Text> pad_left(const Text& text, const Decimal& length, const Text& pad) {
    const auto extra = padding(text, length, pad);
    if (!extra) return std::nullopt;
    return *extra + text;
}

std::optional<Text> pad_right(const Text& text, const Decimal& length, const Text& pad) {
    const auto extra = padding(text, length, pad);
    if (!extra) return std::nullopt;
    return text + *extra;
}

std::optional<Text> replace(const Text& text, const Text& from, const Text& to) {
    if (from.empty()) return std::nullopt;
    Text out;
    std::size_t begin = 0;
    for (std::size_t found = text.find(from); found != Text::npos; found = text.find(from, begin)) {
        out.append(text, begin, found - begin).append(to);
        begin = found + from.size();
    }
    return out.append(text, begin, Text::npos);
}

std::optional<Text> mask_keep(const Text& text, const Decimal& keep_first, const Decimal& keep_last) {
    const auto first = to_count(keep_first);
    const auto last = to_count(keep_last);
    if (!first || !last) return std::nullopt;
    const std::size_t length = text_length(text);
    // Text too short to hide anything is masked completely.
    if (*first + *last >= length) return Text(length, '*');
    return text.substr(0, offset_of(text, *first)) + Text(length - *first - *last, '*') +
           text.substr(offset_of(text, length - *last));
}

std::optional<Text> mask(const Text& text) { return mask_keep(text, Decimal(0), Decimal(4)); }

std::optional<Decimal> round_places(const Decimal& value, const Decimal& places) {
    const auto count = to_count(places);
    if (!count) return std::nullopt;
    return Decimal::round(value, *count);
}

std::optional<Decimal> round_whole(const Decimal& value) { return Decimal::round(value, 0); }

bool is_less(const Decimal& a, const Decimal& b) { return Decimal::compare(a, b) < 0; }

std::optional<Decimal> minimum(const std::vector<Decimal>& values) {
    return *std::min_element(values.begin(), values.end(), is_less);
}

std::optional<Decimal> maximum(const std::vector<Decimal>& values) {
    return *std::max_element(values.begin(), values.end(), is_less);
}

std::optional<Decimal> absolute(const Decimal& value) { return value.is_negative() ? value.negated() : value; }

std::optional<DateTime> parse_date_text(const Text& text, const Text& pattern) { return parse_date(text, pattern); }

std::optional<Text> format_date_text(const DateTime& date, const Text& pattern) { return format_date(date, pattern); }

std::string check_pattern_argument(const std::vector<std::optional<Value>>& arguments) {
    return arguments[1] ? check_date_pattern(std::get<Text>(*arguments[1])) : "";
}

std::optional<Text> number_to_text(const Decimal& value) { return value.to_string(); }
std::optional<Text> boolean_to_text(bool value) { return Text(value ? "true" : "false"); }
std::optional<Decimal> to_number(const Text& text) { return Decimal::parse(text); }

void register_built_in_functions(FunctionRegistry& registry) {
    registry.add_variadic("concat", concat);
    registry.add("substring", substring);
    registry.add("substring", substring_length);
    registry.add("trim", trim);
    registry.add("upper", upper);
    registry.add("lower", lower);
    registry.add("pad_left", pad_left);
    registry.add("pad_right", pad_right);
    registry.add("replace", replace);
    registry.add("mask", mask);
    registry.add("mask", mask_keep);

    registry.add("round", round_whole);
    registry.add("round", round_places);
    registry.add_variadic("min", minimum);
    registry.add_variadic("max", maximum);
    registry.add("abs", absolute);

    registry.add("parse_date", parse_date_text).check = check_pattern_argument;
    registry.add("format_date", format_date_text).check = check_pattern_argument;

    registry.add("to_text", number_to_text);
    registry.add("to_text", boolean_to_text);
    registry.add("to_number", to_number);
}

bool is_function_name(const std::string& name) {
    if (name.empty() || (name[0] >= '0' && name[0] <= '9')) return false;
    return std::all_of(name.begin(), name.end(),
                       [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; });
}

}  // namespace

bool Function::accepts(const std::vector<Type>& arguments) const {
    if (!variadic) return arguments == parameters;
    if (arguments.size() < parameters.size()) return false;
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        if (arguments[i] != parameters[std::min(i, parameters.size() - 1)]) return false;
    }
    return true;
}

Function& FunctionRegistry::insert(Function entry) {
    if (!is_function_name(entry.name) || entry.name == "and" || entry.name == "or" || entry.name == "not") {
        throw std::logic_error("function name \"" + entry.name + "\" must be lower-case letters, digits and _");
    }
    if (is_special_function(entry.name)) throw std::logic_error("function name \"" + entry.name + "\" is reserved");
    for (const Function& other : functions_) {
        if (other.name == entry.name && (other.accepts(entry.parameters) || entry.accepts(other.parameters))) {
            throw std::logic_error("function \"" + entry.name + "\" is registered twice with the same parameters");
        }
    }
    functions_.push_back(std::move(entry));
    return functions_.back();
}

const FunctionRegistry& function_registry() {
    static const FunctionRegistry registry = [] {
        FunctionRegistry result;
        register_built_in_functions(result);
        register_custom_functions(result);
        return result;
    }();
    return registry;
}

bool is_special_function(const std::string& name) {
    return name == "lookup" || name == "first_non_empty" || name == "now";
}

const Function& find_function(const std::string& name, const std::vector<Type>& arguments) {
    for (const Function& function : function_registry().functions()) {
        if (function.name == name && function.accepts(arguments)) return function;
    }
    throw std::logic_error("function \"" + name + "\" is not registered with these parameters");
}

}  // namespace mt
