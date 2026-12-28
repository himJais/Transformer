#include "mt/evaluation.h"

#include <utility>

namespace mt {

void RuleScope::warn(const std::string& field, const char* problem) {
    if (options_.logger != nullptr) options_.logger->warn(Warning{rule_id_, field, problem});
}

bool RuleScope::read_value(const FieldInfo& field, Value& out) {
    switch (input_.read(field, out)) {
        case ReadStatus::ok:
            if (type_of(out) != field.type) break;
            if (fits(field, out)) return true;
            warn(field.path, "input field is longer than its definition allows");
            return false;
        case ReadStatus::missing: warn(field.path, "input field is missing"); return false;
        case ReadStatus::null_value: warn(field.path, "input field is null"); return false;
        case ReadStatus::wrong_type: break;
    }
    warn(field.path, "input field has the wrong type");
    return false;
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

Result run(const std::vector<OutputPlan>& plans, const Reader& input, Writer& output, const Options& options) {
    std::vector<std::optional<Value>> values(plans.size());
    Result result;

    for (std::size_t i = 0; i < plans.size(); ++i) {
        const OutputPlan& plan = plans[i];
        bool decided = false;
        for (const RuleEntry& rule : plan.rules) {
            RuleScope scope(input, options, rule.id);
            Value value;
            if (rule.evaluate(scope, value) != RuleOutcome::matched) continue;
            decided = true;
            if (fits(plan.field, value)) {
                values[i] = std::move(value);
            } else {
                scope.warn(plan.field.path, "result does not fit the output field");
            }
            break;
        }
        if (!decided) values[i] = plan.default_value;
        if (!values[i] && plan.field.mandatory) result.missing_fields.push_back(plan.field.path);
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
        if (values[i]) output.write(plans[i].field, *values[i]);
    }
    return result;
}

}  // namespace mt
