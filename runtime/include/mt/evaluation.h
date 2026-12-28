#pragma once

// Support code called by generated transformations. Applications do not need this header.

#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "mt/functions.h"
#include "mt/transform.h"

namespace mt {

enum class RuleOutcome {
    matched,
    no_match,  // the condition is false
    failed,    // the rule could not be evaluated; a warning was logged
};

using LookupTable = std::unordered_map<std::string, std::string>;

// The evaluation of one rule for one position. Operations return false after logging a warning.
class RuleScope {
public:
    RuleScope(const Reader& input, const Options& options, const DateTime& now, const Position& position,
              const char* rule_id)
        : input_(input), options_(options), now_(now), position_(position), rule_id_(rule_id) {}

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

    const DateTime& now() const { return now_; }

    template <typename T>
    bool call(const Function& function, const std::vector<Value>& arguments, T& out) {
        Value value;
        if (!call_function(function, arguments, value)) return false;
        out = std::get<T>(std::move(value));
        return true;
    }

    bool lookup(const LookupTable& table, const std::string& key, std::string& out);

    // Evaluates one argument of first_non_empty. A missing or null field counts as empty; `empty` is then set and
    // nothing is logged. Returns false if the argument fails for another reason.
    template <typename Evaluate, typename T>
    bool try_argument(Evaluate evaluate, T& out, bool& empty) {
        ++tolerant_;
        absent_ = false;
        const bool ok = evaluate(out);
        --tolerant_;
        empty = ok ? is_empty(out) : absent_;
        absent_ = false;
        return ok || empty;
    }

    void warn(const std::string& field, const std::string& problem);
    void warn_all_empty() { fail_absent("", "every argument of first_non_empty is empty"); }

private:
    bool read_value(const FieldInfo& field, Value& out);
    bool store(std::optional<Decimal> result, Decimal& out);
    bool call_function(const Function& function, const std::vector<Value>& arguments, Value& out);
    void fail_absent(const std::string& field, const char* problem);

    static bool is_empty(const std::string& text) { return text.empty(); }
    template <typename T>
    static bool is_empty(const T& /*value*/) {
        return false;
    }

    const Reader& input_;
    const Options& options_;
    const DateTime& now_;
    const Position& position_;
    const char* rule_id_;
    int tolerant_ = 0;     // greater than 0 inside an argument of first_non_empty
    bool absent_ = false;  // the latest failure was caused by missing data
};

inline int compare(const Decimal& a, const Decimal& b) { return Decimal::compare(a, b); }
inline int compare(const std::string& a, const std::string& b) { return a.compare(b); }
inline int compare(const DateTime& a, const DateTime& b) { return DateTime::compare(a, b); }
inline int compare(bool a, bool b) { return static_cast<int>(a) - static_cast<int>(b); }

struct RuleEntry {
    const char* id;
    RuleOutcome (*evaluate)(RuleScope& scope, Value& out);
};

inline constexpr std::size_t kNoList = static_cast<std::size_t>(-1);

// An output list and the input list that supplies its items. A parent comes before its children.
struct ListPlan {
    ListInfo input;
    ListInfo output;
    std::size_t parent = kNoList;
};

// One output field with its rules in priority order.
struct OutputPlan {
    FieldInfo field;
    std::size_t list = kNoList;  // the innermost list that contains the field
    std::vector<RuleEntry> rules;
    std::optional<Value> default_value;
};

Result run(const std::vector<ListPlan>& lists, const std::vector<OutputPlan>& plans, const Reader& input, Writer& output,
           const Options& options);

}  // namespace mt
