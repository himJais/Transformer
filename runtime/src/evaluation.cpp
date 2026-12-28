#include "mt/evaluation.h"

#include <utility>

namespace mt {

void RuleScope::warn(const std::string& field, const std::string& problem) {
    if (options_.logger != nullptr) options_.logger->warn(Warning{rule_id_, field, problem});
}

void RuleScope::fail_absent(const std::string& field, const char* problem) {
    if (tolerant_ > 0) {
        absent_ = true;
    } else {
        warn(field, problem);
    }
}

bool RuleScope::read_value(const FieldInfo& field, Value& out) {
    const char* problem = "input field has the wrong type";
    switch (input_.read(field, position_, out)) {
        case ReadStatus::ok:
            if (type_of(out) != field.type) break;
            if (fits(field, out)) return true;
            problem = "input field is longer than its definition allows";
            break;
        case ReadStatus::missing: fail_absent(format_path(field.steps, position_), "input field is missing"); return false;
        case ReadStatus::null_value: fail_absent(format_path(field.steps, position_), "input field is null"); return false;
        case ReadStatus::wrong_type: break;
    }
    warn(format_path(field.steps, position_), problem);
    return false;
}

bool RuleScope::call_function(const Function& function, const std::vector<Value>& arguments, Value& out) {
    auto result = function.implementation(arguments);
    if (!result) {
        warn("", "function " + function.name + " cannot produce a result from its arguments");
        return false;
    }
    out = *std::move(result);
    return true;
}

bool RuleScope::lookup(const LookupTable& table, const std::string& key, std::string& out) {
    const auto entry = table.find(key);
    if (entry == table.end()) {
        warn("", "lookup key is not in the table");
        return false;
    }
    out = entry->second;
    return true;
}

bool RuleScope::store(std::optional<Decimal> result, Decimal& out) {
    if (!result) {
        warn("", "calculation result has too many digits");
        return false;
    }
    out = *std::move(result);
    return true;
}

bool RuleScope::add(const Decimal& a, const Decimal& b, Decimal& out) { return store(Decimal::add(a, b), out); }

bool RuleScope::subtract(const Decimal& a, const Decimal& b, Decimal& out) {
    return store(Decimal::subtract(a, b), out);
}

bool RuleScope::multiply(const Decimal& a, const Decimal& b, Decimal& out) {
    return store(Decimal::multiply(a, b), out);
}

bool RuleScope::divide(const Decimal& a, const Decimal& b, Decimal& out) {
    if (b.is_zero()) {
        warn("", "division by zero");
        return false;
    }
    return store(Decimal::divide(a, b), out);
}

namespace {

// One occurrence of an output list: a nested list occurs once for each item of its parent.
struct ListInstance {
    Position parent;
    ReadStatus status = ReadStatus::missing;
    std::size_t size = 0;
};

struct ListState {
    std::vector<ListInstance> instances;
    std::vector<Position> items;
    bool written = false;
};

const char* list_problem(ReadStatus status) {
    switch (status) {
        case ReadStatus::missing: return "input list is missing";
        case ReadStatus::null_value: return "input list is null";
        default: return "input field is not a list";
    }
}

std::vector<ListState> read_lists(const std::vector<ListPlan>& lists, const Reader& input, const Options& options) {
    static const std::vector<Position> root(1);
    std::vector<ListState> states(lists.size());
    for (std::size_t i = 0; i < lists.size(); ++i) {
        const ListPlan& list = lists[i];
        for (const Position& parent : list.parent == kNoList ? root : states[list.parent].items) {
            ListInstance instance;
            instance.parent = parent;
            instance.status = input.list_size(list.input, parent, instance.size);
            if (instance.status == ReadStatus::ok) {
                for (std::size_t item = 0; item < instance.size; ++item) {
                    states[i].items.push_back(parent);
                    states[i].items.back().push_back(item);
                }
            } else if (options.logger != nullptr) {
                options.logger->warn(Warning{"", format_path(list.input.steps, parent), list_problem(instance.status)});
            }
            states[i].instances.push_back(std::move(instance));
        }
    }
    return states;
}

std::optional<Value> evaluate(const OutputPlan& plan, const Reader& input, const Options& options, const DateTime& now,
                              const Position& position) {
    for (const RuleEntry& rule : plan.rules) {
        RuleScope scope(input, options, now, position, rule.id);
        Value value;
        if (rule.evaluate(scope, value) != RuleOutcome::matched) continue;
        if (fits(plan.field, value)) return value;
        scope.warn(format_path(plan.field.steps, position), "result does not fit the output field");
        return std::nullopt;
    }
    return plan.default_value;
}

void write_list(const std::vector<ListPlan>& lists, std::vector<ListState>& states, std::size_t index, Writer& output) {
    if (index == kNoList || states[index].written) return;
    write_list(lists, states, lists[index].parent, output);
    states[index].written = true;
    for (const ListInstance& instance : states[index].instances) {
        if (instance.status == ReadStatus::ok) output.write_list(lists[index].output, instance.parent, instance.size);
    }
}

}  // namespace

Result run(const std::vector<ListPlan>& lists, const std::vector<OutputPlan>& plans, const Reader& input, Writer& output,
           const Options& options) {
    static const std::vector<Position> root(1);
    const DateTime now = options.clock != nullptr ? options.clock->now() : system_time_utc();
    std::vector<ListState> states = read_lists(lists, input, options);

    Result result;
    std::vector<std::vector<std::optional<Value>>> values(plans.size());
    for (std::size_t i = 0; i < plans.size(); ++i) {
        const OutputPlan& plan = plans[i];
        const auto require = [&](bool present, const Position& position) {
            if (!present && plan.field.mandatory) {
                result.missing_fields.push_back(format_path(plan.field.steps, position));
            }
        };
        // Without the input list, a mandatory field in the output list has no value either.
        for (std::size_t list = plan.list; list != kNoList; list = lists[list].parent) {
            for (const ListInstance& instance : states[list].instances) {
                require(instance.status == ReadStatus::ok, instance.parent);
            }
        }
        for (const Position& position : plan.list == kNoList ? root : states[plan.list].items) {
            values[i].push_back(evaluate(plan, input, options, now, position));
            require(values[i].back().has_value(), position);
        }
    }

    if (!result.missing_fields.empty()) {
        result.code = ErrorCode::missing_mandatory_fields;
        result.message = "mandatory output fields have no value: ";
        for (std::size_t i = 0; i < result.missing_fields.size(); ++i) {
            if (i > 0) result.message += ", ";
            result.message += result.missing_fields[i];
        }
        return result;
    }

    for (std::size_t i = 0; i < plans.size(); ++i) {
        const OutputPlan& plan = plans[i];
        write_list(lists, states, plan.list, output);
        const std::vector<Position>& positions = plan.list == kNoList ? root : states[plan.list].items;
        for (std::size_t item = 0; item < positions.size(); ++item) {
            if (values[i][item]) output.write(plan.field, positions[item], *values[i][item]);
        }
    }
    return result;
}

}  // namespace mt
