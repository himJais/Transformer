#pragma once

// Support code called by generated transformations. Applications do not need this header.

#include <optional>
#include <string>
#include <vector>

#include "mt/transform.h"

namespace mt {

enum class RuleOutcome {
    matched,
    no_match,  // the condition is false
    failed,    // the rule could not be evaluated; a warning was logged
};

// The evaluation of one rule. Operations return false after logging a warning.
class RuleScope {
public:
    RuleScope(const Reader& input, const Options& options, const char* rule_id)
        : input_(input), options_(options), rule_id_(rule_id) {}

    template <typename T>
    bool read(const FieldInfo& field, T& out) {
        Value value;
        if (!read_value(field, value)) return false;
        out = std::get<T>(std::move(value));
        return true;
    }

    bool add(const Decimal& a, const Decimal& b, Decimal& out);
    bool subtract(const Decimal& a, const Decimal& b, Decimal& out);
    bool multiply(const Decimal& a, const Decimal& b, Decimal& out);
    bool divide(const Decimal& a, const Decimal& b, Decimal& out);

    void warn(const std::string& field, const char* problem);

private:
    bool read_value(const FieldInfo& field, Value& out);
    bool store(std::optional<Decimal> result, Decimal& out);

    const Reader& input_;
    const Options& options_;
    const char* rule_id_;
};

inline int compare(const Decimal& a, const Decimal& b) { return Decimal::compare(a, b); }
inline int compare(const std::string& a, const std::string& b) { return a.compare(b); }
inline int compare(bool a, bool b) { return static_cast<int>(a) - static_cast<int>(b); }

struct RuleEntry {
    const char* id;
    RuleOutcome (*evaluate)(RuleScope& scope, Value& out);
};

// One output field with its rules in priority order.
struct OutputPlan {
    FieldInfo field;
    std::vector<RuleEntry> rules;
    std::optional<Value> default_value;
};

Result run(const std::vector<OutputPlan>& plans, const Reader& input, Writer& output, const Options& options);

}  // namespace mt
