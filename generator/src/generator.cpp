#include "generator.h"

#include <algorithm>
#include <map>
#include <optional>
#include <set>
#include <string_view>
#include <utility>

#include "csv.h"
#include "definition.h"
#include "expression.h"
#include "mt/evaluation.h"

namespace mt::gen {
namespace {

struct Rule {
    std::size_t line = 0;
    std::string id;
    const FieldInfo* target = nullptr;
    int priority = 0;
    NodePtr condition;  // null means always
    NodePtr expression;
};

class RuleError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

[[noreturn]] void fail_at(const Node& node, const std::string& problem) {
    throw RuleError(problem + " (at character " + std::to_string(node.position) + ")");
}

bool is_identifier(std::string_view text) {
    if (text.empty() || (text[0] >= '0' && text[0] <= '9')) return false;
    return std::all_of(text.begin(), text.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
    });
}

// Rule ids appear in comments in the generated code, so they are restricted to harmless characters.
bool is_rule_id(std::string_view text) {
    if (text.empty() || text.size() > 100) return false;
    return std::all_of(text.begin(), text.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' ||
               c == '.';
    });
}

std::string display(const std::vector<PathStep>& path) {
    std::string text;
    for (const PathStep& step : path) {
        if (!text.empty()) text += '.';
        text += step.name;
        if (step.is_list) text += "[]";
    }
    return text;
}

// ---------------------------------------------------------------------------------------------------------------
// Type checking

class Checker {
public:
    Checker(const Definition& input, std::set<std::size_t>& used) : input_(input), used_(used) {}

    void check(Node& node) {
        for (auto& child : node.children) check(*child);
        switch (node.kind) {
            case NodeKind::number:
                if (!Decimal::parse(node.text)) fail_at(node, "the number has too many digits");
                node.type = Type::number;
                break;
            case NodeKind::text: node.type = Type::text; break;
            case NodeKind::boolean: node.type = Type::boolean; break;
            case NodeKind::field: check_field(node); break;
            case NodeKind::call: fail_at(node, "unknown function \"" + node.text + "\"");
            case NodeKind::negate:
            case NodeKind::add:
            case NodeKind::subtract:
            case NodeKind::multiply:
            case NodeKind::divide:
                for (const auto& child : node.children) require(*child, Type::number, "arithmetic");
                node.type = Type::number;
                break;
            case NodeKind::logical_not:
            case NodeKind::logical_and:
            case NodeKind::logical_or:
                for (const auto& child : node.children) require(*child, Type::boolean, "AND, OR and NOT");
                node.type = Type::boolean;
                break;
            case NodeKind::equal:
            case NodeKind::not_equal:
            case NodeKind::less:
            case NodeKind::less_equal:
            case NodeKind::greater:
            case NodeKind::greater_equal: check_comparison(node); break;
        }
    }

private:
    void check_field(Node& node) {
        for (const PathStep& step : node.path) {
            if (step.is_list) fail_at(node, "lists are not supported yet");
        }
        node.field = input_.find(node.path);
        if (node.field == nullptr) fail_at(node, "unknown input field \"" + display(node.path) + "\"");
        node.type = node.field->type;
        used_.insert(node.field->index);
    }

    static void require(const Node& node, Type type, const char* user) {
        if (node.type != type) {
            fail_at(node, std::string(user) + " needs a " + to_string(type) + " but this is a " +
                              to_string(node.type));
        }
    }

    static void check_comparison(Node& node) {
        const Type left = node.children[0]->type;
        const Type right = node.children[1]->type;
        if (left != right) {
            fail_at(node, std::string("cannot compare a ") + to_string(left) + " with a " + to_string(right));
        }
        if (left == Type::boolean && node.kind != NodeKind::equal && node.kind != NodeKind::not_equal) {
            fail_at(node, "booleans can only be compared with = and !=");
        }
        node.type = Type::boolean;
    }

    const Definition& input_;
    std::set<std::size_t>& used_;
};

// The value of an expression that reads no fields, or no value if it is not constant.
// Comparisons and logic are not needed to check whether a result fits.
std::optional<Value> constant_value(const Node& node) {
    switch (node.kind) {
        case NodeKind::number: return Value(*Decimal::parse(node.text));
        case NodeKind::text: return Value(node.text);
        case NodeKind::boolean: return Value(node.text == "true");
        case NodeKind::negate: {
            const auto value = constant_value(*node.children[0]);
            if (!value) return std::nullopt;
            return Value(std::get<Decimal>(*value).negated());
        }
        case NodeKind::add:
        case NodeKind::subtract:
        case NodeKind::multiply:
        case NodeKind::divide: {
            const auto left = constant_value(*node.children[0]);
            const auto right = constant_value(*node.children[1]);
            if (node.kind == NodeKind::divide && right && std::get<Decimal>(*right).is_zero()) {
                fail_at(node, "this always divides by zero");
            }
            if (!left || !right) return std::nullopt;
            const auto& a = std::get<Decimal>(*left);
            const auto& b = std::get<Decimal>(*right);
            const auto result = node.kind == NodeKind::add        ? Decimal::add(a, b)
                                : node.kind == NodeKind::subtract ? Decimal::subtract(a, b)
                                : node.kind == NodeKind::multiply ? Decimal::multiply(a, b)
                                                                  : Decimal::divide(a, b);
            if (!result) fail_at(node, "the result of this calculation always has too many digits");
            return Value(*result);
        }
        default:
            for (const auto& child : node.children) constant_value(*child);  // reports errors inside
            return std::nullopt;
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Rule loading

int parse_priority(const std::string& text) {
    const bool digits = !text.empty() && text.size() <= 9 &&
                        std::all_of(text.begin(), text.end(), [](char c) { return c >= '0' && c <= '9'; });
    const int value = digits ? std::stoi(text) : 0;
    if (value < 1) throw RuleError("priority must be a whole number from 1, but it is \"" + text + "\"");
    return value;
}

NodePtr parse_cell(const char* column, const std::string& text, Checker& checker) {
    try {
        NodePtr node = parse_expression(text);
        checker.check(*node);
        constant_value(*node);
        return node;
    } catch (const std::runtime_error& error) {
        throw RuleError(std::string(column) + ": " + error.what());
    }
}

bool is_blank(const std::string& text) { return text.find_first_not_of(" \t\r\n") == std::string::npos; }

Rule load_rule(const CsvRow& row, const Definition& output, Checker& checker) {
    Rule rule;
    rule.line = row.line;
    rule.id = row.cells[0];
    if (!is_rule_id(rule.id)) {
        throw RuleError("rule_id must be 1 to 100 letters, digits, \"_\", \"-\" or \".\"");
    }
    const std::string& target = row.cells[1];
    try {
        const std::vector<PathStep> path = parse_path(target);
        for (const PathStep& step : path) {
            if (step.is_list) throw RuleError("lists are not supported yet");
        }
        rule.target = output.find(path);
    } catch (const std::runtime_error& error) {
        throw RuleError(std::string("target: ") + error.what());
    }
    if (rule.target == nullptr) throw RuleError("unknown output field \"" + target + "\"");
    rule.priority = parse_priority(row.cells[2]);

    if (!is_blank(row.cells[3])) {
        rule.condition = parse_cell("condition", row.cells[3], checker);
        if (rule.condition->type != Type::boolean) {
            throw RuleError(std::string("condition must be true or false, but it is a ") +
                            to_string(rule.condition->type));
        }
    }
    if (is_blank(row.cells[4])) throw RuleError("expression is empty");
    rule.expression = parse_cell("expression", row.cells[4], checker);
    if (rule.expression->type != rule.target->type) {
        throw RuleError(std::string("the result is a ") + to_string(rule.expression->type) + " but output field \"" +
                        rule.target->path + "\" is a " + to_string(rule.target->type));
    }
    const auto constant = constant_value(*rule.expression);
    if (constant && !fits(*rule.target, *constant)) {
        throw RuleError("the result is always longer than output field \"" + rule.target->path + "\" allows");
    }
    return rule;
}

std::vector<Rule> load_rules(const SourceFile& file, const Definition& output, Checker& checker,
                             std::vector<std::string>& errors) {
    static const std::vector<std::string> header = {"rule_id",   "target",     "priority",
                                                    "condition", "expression", "description"};
    std::vector<Rule> rules;
    std::vector<CsvRow> rows;
    std::string problem;
    std::size_t line = 0;
    if (!parse_csv(file.text, rows, problem, line)) {
        errors.push_back(file.name + ": row " + std::to_string(line) + ": " + problem);
        return rules;
    }
    if (rows.empty() || rows[0].cells != header) {
        errors.push_back(file.name + ": row 1: the header must be " +
                         "rule_id,target,priority,condition,expression,description");
        return rules;
    }

    std::map<std::string, std::size_t> ids;
    std::map<std::pair<std::size_t, int>, std::string> priorities;
    for (std::size_t i = 1; i < rows.size(); ++i) {
        const CsvRow& row = rows[i];
        try {
            if (row.cells.size() != header.size()) {
                throw RuleError("expected " + std::to_string(header.size()) + " columns but found " +
                                std::to_string(row.cells.size()));
            }
            const auto id = ids.emplace(row.cells[0], row.line);
            if (!id.second) throw RuleError("rule_id is already used in row " + std::to_string(id.first->second));
            Rule rule = load_rule(row, output, checker);
            const auto priority = priorities.emplace(std::make_pair(rule.target->index, rule.priority), rule.id);
            if (!priority.second) {
                throw RuleError("output field \"" + rule.target->path + "\" already has priority " +
                                std::to_string(rule.priority) + " in rule " + priority.first->second);
            }
            rules.push_back(std::move(rule));
        } catch (const RuleError& error) {
            errors.push_back(file.name + ": row " + std::to_string(row.line) + ": rule " +
                             (row.cells[0].empty() ? "(no id)" : row.cells[0]) + ": " + error.what());
        }
    }
    std::stable_sort(rules.begin(), rules.end(), [](const Rule& a, const Rule& b) {
        return std::make_pair(a.target->index, a.priority) < std::make_pair(b.target->index, b.priority);
    });
    return rules;
}

// ---------------------------------------------------------------------------------------------------------------
// Code writing

// A C++ string literal. Everything except letters, digits and spaces becomes a three-digit octal escape, so
// configuration text can never end the literal or form an escape or trigraph of its own. A digit right after an
// escape is escaped too, because MSVC warns about it.
std::string quote(std::string_view text) {
    std::string out = "\"";
    bool after_escape = false;
    for (const char c : text) {
        const auto byte = static_cast<unsigned char>(c);
        const bool digit = c >= '0' && c <= '9';
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == ' ' || (digit && !after_escape)) {
            out += c;
            after_escape = false;
        } else {
            after_escape = true;
            out += '\\';
            out += static_cast<char>('0' + (byte >> 6U));
            out += static_cast<char>('0' + ((byte >> 3U) & 7U));
            out += static_cast<char>('0' + (byte & 7U));
        }
    }
    return out + '"';
}

std::string text_literal(std::string_view text) {
    return "std::string(" + quote(text) + ", " + std::to_string(text.size()) + ")";
}

const char* cpp_type(Type type) {
    switch (type) {
        case Type::text: return "std::string";
        case Type::number: return "mt::Decimal";
        case Type::boolean: return "bool";
    }
    return "";
}

std::string field_literal(const FieldInfo& field) {
    std::string names;
    for (const std::string& name : field.names) {
        if (!names.empty()) names += ", ";
        names += text_literal(name);
    }
    return "mt::FieldInfo{" + std::to_string(field.index) + ", " + text_literal(field.path) + ", {" + names +
           "}, mt::Type::" + to_string(field.type) + ", " + std::to_string(field.max_length) + ", " +
           (field.mandatory ? "true" : "false") + ", " + (field.sensitive ? "true" : "false") + "}";
}

// Constants shared by all rules.
struct Constants {
    std::map<std::string, std::size_t> numbers;  // by plain notation
    std::string declarations;

    std::string number(const Decimal& value) {
        const std::string text = value.to_string();
        const auto entry = numbers.emplace(text, numbers.size());
        const std::string name = "kNumber" + std::to_string(entry.first->second);
        if (entry.second) declarations += "const mt::Decimal " + name + " = mt::decimal_literal(" + quote(text) + ");\n";
        return name;
    }
};

// Writes one rule as a sequence of statements that leave the function as soon as something cannot be evaluated.
class RuleWriter {
public:
    explicit RuleWriter(Constants& constants) : constants_(constants) {}

    std::string write(const Rule& rule, std::size_t number) {
        code_ = "// Rule " + rule.id + "\n";
        code_ += "mt::RuleOutcome rule" + std::to_string(number) + "(mt::RuleScope& scope, mt::Value& out) {\n";
        line("static_cast<void>(scope);");
        if (rule.condition) {
            const std::string condition = emit(*rule.condition);
            line("if (!" + condition + ") return mt::RuleOutcome::no_match;");
        }
        const std::string result = emit(*rule.expression);
        line("out = " + result + ";");
        line("return mt::RuleOutcome::matched;");
        code_ += "}\n\n";
        return std::move(code_);
    }

private:
    void line(const std::string& text) { code_ += std::string(indent_ * 4, ' ') + text + "\n"; }

    std::string new_variable() { return "v" + std::to_string(variables_++); }

    void line_or_fail(const std::string& call) { line("if (!scope." + call + ") return mt::RuleOutcome::failed;"); }

    // Writes the statements that evaluate the node and returns a C++ expression for its value.
    std::string emit(const Node& node) {
        switch (node.kind) {
            case NodeKind::number: return constants_.number(*Decimal::parse(node.text));
            case NodeKind::text: return text_literal(node.text);
            case NodeKind::boolean: return node.text;
            case NodeKind::field: {
                const std::string variable = new_variable();
                line(std::string(cpp_type(node.type)) + " " + variable + "{};");
                line_or_fail("read(kInput[" + std::to_string(node.field->index) + "], " + variable + ")");
                return variable;
            }
            case NodeKind::negate: return emit(*node.children[0]) + ".negated()";
            case NodeKind::logical_not: return "(!" + emit(*node.children[0]) + ")";
            case NodeKind::logical_and:
            case NodeKind::logical_or: {
                const std::string variable = new_variable();
                const std::string left = emit(*node.children[0]);
                line("bool " + variable + " = " + left + ";");
                line(std::string("if (") + (node.kind == NodeKind::logical_and ? "" : "!") + variable + ") {");
                ++indent_;
                const std::string right = emit(*node.children[1]);
                line(variable + " = " + right + ";");
                --indent_;
                line("}");
                return variable;
            }
            case NodeKind::equal: return emit_comparison(node, "==");
            case NodeKind::not_equal: return emit_comparison(node, "!=");
            case NodeKind::less: return emit_comparison(node, "<");
            case NodeKind::less_equal: return emit_comparison(node, "<=");
            case NodeKind::greater: return emit_comparison(node, ">");
            case NodeKind::greater_equal: return emit_comparison(node, ">=");
            case NodeKind::add: return emit_arithmetic(node, "add");
            case NodeKind::subtract: return emit_arithmetic(node, "subtract");
            case NodeKind::multiply: return emit_arithmetic(node, "multiply");
            case NodeKind::divide: return emit_arithmetic(node, "divide");
            case NodeKind::call: break;  // rejected by the checker
        }
        throw std::logic_error("cannot generate code for this node");
    }

    std::string emit_comparison(const Node& node, const char* op) {
        const std::string left = emit(*node.children[0]);
        const std::string right = emit(*node.children[1]);
        return "(mt::compare(" + left + ", " + right + ") " + op + " 0)";
    }

    std::string emit_arithmetic(const Node& node, const char* operation) {
        const std::string left = emit(*node.children[0]);
        const std::string right = emit(*node.children[1]);
        const std::string variable = new_variable();
        line("mt::Decimal " + variable + ";");
        line_or_fail(std::string(operation) + "(" + left + ", " + right + ", " + variable + ")");
        return variable;
    }

    Constants& constants_;
    std::string code_;
    std::size_t indent_ = 1;
    std::size_t variables_ = 0;
};

std::string value_literal(const Value& value, Constants& constants) {
    if (const auto* text = std::get_if<std::string>(&value)) return "mt::Value(" + text_literal(*text) + ")";
    if (const auto* number = std::get_if<Decimal>(&value)) return "mt::Value(" + constants.number(*number) + ")";
    return std::get<bool>(value) ? "mt::Value(true)" : "mt::Value(false)";
}

std::string write_header(const std::string& name) {
    return "// Generated by mt_generate. Do not edit.\n"
           "#pragma once\n\n"
           "#include \"mt/transform.h\"\n\n"
           "namespace mt::generated::" + name + " {\n\n"
           "// Safe to call from several threads at once.\n"
           "mt::Result transform(const mt::Reader& input, mt::Writer& output, const mt::Options& options);\n\n"
           "}  // namespace mt::generated::" + name + "\n";
}

std::string write_source(const std::string& name, const Definition& input, const Definition& output,
                         const std::vector<Rule>& rules) {
    Constants constants;
    std::string functions;
    for (std::size_t i = 0; i < rules.size(); ++i) functions += RuleWriter(constants).write(rules[i], i);

    std::string plans;
    std::size_t next = 0;
    for (const FieldInfo& field : output.fields) {
        plans += "    {" + field_literal(field) + ",\n     {";
        bool first = true;
        for (; next < rules.size() && rules[next].target == &field; ++next) {
            if (!first) plans += ", ";
            first = false;
            plans += "{" + quote(rules[next].id) + ", rule" + std::to_string(next) + "}";
        }
        const auto& default_value = output.defaults[field.index];
        plans += "},\n     " + (default_value ? value_literal(*default_value, constants) : "std::nullopt") + "},\n";
    }

    std::string fields;
    for (const FieldInfo& field : input.fields) fields += "    " + field_literal(field) + ",\n";

    return "// Generated by mt_generate. Do not edit.\n"
           "#include \"" + name + ".h\"\n\n"
           "#include <optional>\n#include <string>\n#include <vector>\n\n"
           "#include \"mt/evaluation.h\"\n\n"
           "namespace mt::generated::" + name + " {\nnamespace {\n\n" +
           constants.declarations +
           "\n[[maybe_unused]] const std::vector<mt::FieldInfo> kInput = {\n" + fields + "};\n\n" +
           functions +
           "const std::vector<mt::OutputPlan> kPlans = {\n" + plans + "};\n\n"
           "}  // namespace\n\n"
           "mt::Result transform(const mt::Reader& input, mt::Writer& output, const mt::Options& options) {\n"
           "    return mt::run(kPlans, input, output, options);\n"
           "}\n\n"
           "}  // namespace mt::generated::" + name + "\n";
}

std::string write_report(const std::string& name, const Definition& input, const std::set<std::size_t>& used,
                         const Definition& output, const std::vector<Rule>& rules) {
    std::string report = "Transformation " + name + ": " + std::to_string(rules.size()) + " rules, " +
                         std::to_string(input.fields.size()) + " input fields, " +
                         std::to_string(output.fields.size()) + " output fields\n";
    std::string unused;
    for (const FieldInfo& field : input.fields) {
        if (used.count(field.index) == 0) unused += "  " + field.path + "\n";
    }
    report += "Input fields that no rule uses (dropped):\n" + (unused.empty() ? "  none\n" : unused);

    std::string without_rules;
    for (const FieldInfo& field : output.fields) {
        const bool found = std::any_of(rules.begin(), rules.end(), [&](const Rule& r) { return r.target == &field; });
        if (!found) without_rules += "  " + field.path + "\n";
    }
    report += "Output fields without rules:\n" + (without_rules.empty() ? "  none\n" : without_rules);
    return report;
}

}  // namespace

Generated generate(const Configuration& configuration) {
    Generated result;
    if (!is_identifier(configuration.name)) {
        result.errors.push_back("the transformation name must be a C++ identifier");
        return result;
    }
    const Definition input = load_definition(configuration.input, false, result.errors);
    const Definition output = load_definition(configuration.output, true, result.errors);
    // Problems in a definition would cause misleading errors about unknown fields in the rules.
    if (!result.errors.empty()) return result;

    std::set<std::size_t> used;
    Checker checker(input, used);
    const std::vector<Rule> rules = load_rules(configuration.rules, output, checker, result.errors);
    if (!result.errors.empty()) return result;

    for (const FieldInfo& field : output.fields) {
        const bool has_rule = std::any_of(rules.begin(), rules.end(), [&](const Rule& r) { return r.target == &field; });
        if (field.mandatory && !has_rule && !output.defaults[field.index]) {
            result.errors.push_back(configuration.output.name + ": field " + std::to_string(field.index + 1) + " (" +
                                    field.path + "): is mandatory but has no rule and no default, so every message " +
                                    "would be rejected");
        }
    }
    if (!result.errors.empty()) return result;

    result.header = write_header(configuration.name);
    result.source = write_source(configuration.name, input, output, rules);
    result.report = write_report(configuration.name, input, used, output, rules);
    return result;
}

}  // namespace mt::gen
