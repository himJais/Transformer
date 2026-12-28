#include "generator.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string_view>
#include <utility>

#include "csv.h"
#include "definition.h"
#include "expression.h"
#include "lookup.h"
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

// ---------------------------------------------------------------------------------------------------------------
// Type checking

// The value column that a lookup call uses, or columns.size() if there is no such column.
std::size_t column_of(const Node& call, const Lookup& lookup) {
    if (call.children.size() < 3) return 0;
    const auto it = std::find(lookup.columns.begin(), lookup.columns.end(), call.children[2]->text);
    return static_cast<std::size_t>(it - lookup.columns.begin());
}

class Checker {
public:
    Checker(const Definition& input, const std::map<std::string, Lookup>& lookups, std::set<std::size_t>& used)
        : input_(input), lookups_(lookups), used_(used) {}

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
            case NodeKind::call: check_call(node); break;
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
        node.field = input_.find(node.path);
        if (node.field == nullptr) fail_at(node, "unknown input field \"" + format_path(node.path) + "\"");
        node.type = node.field->type;
        used_.insert(node.field->index);
    }

    void check_call(Node& node) {
        if (node.text == "now") {
            if (!node.children.empty()) fail_at(node, "now takes no arguments");
            node.type = Type::date;
        } else if (node.text == "first_non_empty") {
            if (node.children.empty()) fail_at(node, "first_non_empty needs at least one argument");
            node.type = node.children[0]->type;
            for (const auto& child : node.children) require(*child, node.type, "first_non_empty");
        } else if (node.text == "lookup") {
            check_lookup(node);
        } else {
            check_registered(node);
        }
    }

    void check_lookup(Node& node) {
        const auto& arguments = node.children;
        if (arguments.size() < 2 || arguments.size() > 3 || arguments[0]->kind != NodeKind::text ||
            (arguments.size() == 3 && arguments[2]->kind != NodeKind::text)) {
            fail_at(node, "lookup needs a table name in quotes, a key and, if the table has several value columns, a "
                          "column name in quotes");
        }
        require(*arguments[1], Type::text, "the key of lookup");
        const auto table = lookups_.find(arguments[0]->text);
        if (table == lookups_.end()) fail_at(*arguments[0], "unknown lookup table \"" + arguments[0]->text + "\"");
        const Lookup& lookup = table->second;
        if (arguments.size() == 2 && lookup.columns.size() != 1) {
            fail_at(node, "lookup table \"" + arguments[0]->text + "\" has several value columns, so name one of them");
        }
        if (arguments.size() == 3 && column_of(node, lookup) == lookup.columns.size()) {
            fail_at(*arguments[2], "lookup table \"" + arguments[0]->text + "\" has no column \"" +
                                       arguments[2]->text + "\"");
        }
        if (arguments[1]->kind == NodeKind::text && lookup.rows.count(arguments[1]->text) == 0) {
            fail_at(*arguments[1], "lookup table \"" + arguments[0]->text + "\" has no key \"" + arguments[1]->text +
                                       "\"");
        }
        node.type = Type::text;
    }

    static void check_registered(Node& node) {
        std::vector<Type> arguments;
        for (const auto& child : node.children) arguments.push_back(child->type);
        std::string accepted;
        for (const Function& function : function_registry().functions()) {
            if (function.name != node.text) continue;
            if (function.accepts(arguments)) {
                node.function = &function;
                node.type = function.result;
                return;
            }
            if (!accepted.empty()) accepted += " or ";
            accepted += "(" + type_list(function.parameters) + (function.variadic ? ", ..." : "") + ")";
        }
        if (accepted.empty()) fail_at(node, "unknown function \"" + node.text + "\"");
        fail_at(node, "function " + node.text + " takes " + accepted + " but is called with (" + type_list(arguments) +
                          ")");
    }

    static std::string type_list(const std::vector<Type>& types) {
        std::string text;
        for (const Type type : types) text += (text.empty() ? "" : ", ") + std::string(to_string(type));
        return text;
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
    const std::map<std::string, Lookup>& lookups_;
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
        case NodeKind::call: {
            std::vector<std::optional<Value>> arguments;
            for (const auto& child : node.children) arguments.push_back(constant_value(*child));
            if (node.function == nullptr) return std::nullopt;
            if (node.function->check) {
                const std::string problem = node.function->check(arguments);
                if (!problem.empty()) fail_at(node, problem);
            }
            std::vector<Value> values;
            for (auto& argument : arguments) {
                if (!argument) return std::nullopt;
                values.push_back(*std::move(argument));
            }
            auto result = node.function->implementation(values);
            if (!result) fail_at(node, "function " + node.text + " always fails with these arguments");
            return result;
        }
        default:
            for (const auto& child : node.children) constant_value(*child);  // reports errors inside
            return std::nullopt;
    }
}

// A lower limit for the length of a text result.
std::size_t minimum_length(const Node& node, const std::map<std::string, Lookup>& lookups) {
    if (const auto constant = constant_value(node)) return text_length(std::get<std::string>(*constant));
    if (node.kind != NodeKind::call) return 0;
    if (node.text == "concat") {
        std::size_t length = 0;
        for (const auto& child : node.children) length += minimum_length(*child, lookups);
        return length;
    }
    if (node.text == "pad_left" || node.text == "pad_right") {
        const auto wanted = constant_value(*node.children[1]);
        const std::int64_t length = wanted ? std::get<Decimal>(*wanted).to_integer().value_or(0) : 0;
        const std::size_t text = minimum_length(*node.children[0], lookups);
        return length > 0 ? std::max(text, static_cast<std::size_t>(length)) : text;
    }
    if (node.text == "lookup") {
        const Lookup& lookup = lookups.at(node.children[0]->text);
        const std::size_t column = column_of(node, lookup);
        std::optional<std::size_t> shortest;
        for (const auto& row : lookup.rows) {
            const std::size_t length = text_length(row.second[column]);
            shortest = shortest ? std::min(*shortest, length) : length;
        }
        return shortest.value_or(0);
    }
    return 0;
}

// ---------------------------------------------------------------------------------------------------------------
// Lists

// The lists that contain a field, outermost first. Each path ends with the list.
std::vector<std::vector<PathStep>> lists_around(const FieldInfo& field) {
    std::vector<std::vector<PathStep>> lists;
    for (std::size_t i = 0; i < field.steps.size(); ++i) {
        if (field.steps[i].is_list) lists.emplace_back(field.steps.begin(), field.steps.begin() + static_cast<std::ptrdiff_t>(i) + 1);
    }
    return lists;
}

// Finds the input list that supplies the items of each output list.
class ListMapping {
public:
    // Throws RuleError if the rule reads lists in a way that has no single meaning.
    void add(const Rule& rule) {
        std::vector<std::vector<PathStep>> inputs;
        if (rule.condition) collect(*rule.condition, inputs);
        collect(*rule.expression, inputs);

        const auto outputs = lists_around(*rule.target);
        if (inputs.size() > outputs.size()) {
            throw RuleError("reads input list \"" + format_path(inputs.back()) + "\" but output field \"" +
                            format_path(rule.target->steps) + "\" is " +
                            (outputs.empty() ? "not in a list" : "in fewer lists") + ", so the item to use is ambiguous");
        }
        for (std::size_t i = 0; i < inputs.size(); ++i) {
            const auto entry = sources_.emplace(format_path(outputs[i]), Source{inputs[i], rule.id});
            const Source& source = entry.first->second;
            if (format_path(source.input) != format_path(inputs[i])) {
                throw RuleError("fills output list \"" + format_path(outputs[i]) + "\" from input list \"" +
                                format_path(inputs[i]) + "\", but rule " + source.rule_id + " fills it from \"" +
                                format_path(source.input) + "\"");
            }
        }
    }

    // Call after all rules were added.
    void check_complete(const Rule& rule) const {
        for (const auto& output : lists_around(*rule.target)) {
            if (sources_.count(format_path(output)) == 0) {
                throw RuleError("no rule for output list \"" + format_path(output) +
                                "\" reads an input list, so its number of items is unknown");
            }
        }
    }

    // Null if no rule fills the output list.
    const std::vector<PathStep>* source(const std::vector<PathStep>& output) const {
        const auto it = sources_.find(format_path(output));
        return it == sources_.end() ? nullptr : &it->second.input;
    }

private:
    struct Source {
        std::vector<PathStep> input;
        std::string rule_id;
    };

    // Extends `lists` to the deepest lists that the expression reads.
    static void collect(const Node& node, std::vector<std::vector<PathStep>>& lists) {
        for (const auto& child : node.children) collect(*child, lists);
        if (node.field == nullptr) return;
        const auto found = lists_around(*node.field);
        for (std::size_t i = 0; i < found.size(); ++i) {
            if (i == lists.size()) {
                lists.push_back(found[i]);
            } else if (format_path(lists[i]) != format_path(found[i])) {
                throw RuleError("reads both input list \"" + format_path(lists[i]) + "\" and \"" +
                                format_path(found[i]) + "\", so the items to combine are ambiguous");
            }
        }
    }

    std::map<std::string, Source> sources_;
};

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

Rule load_rule(const CsvRow& row, const Definition& output, const std::map<std::string, Lookup>& lookups,
               Checker& checker) {
    Rule rule;
    rule.line = row.line;
    rule.id = row.cells[0];
    if (!is_rule_id(rule.id)) {
        throw RuleError("rule_id must be 1 to 100 letters, digits, \"_\", \"-\" or \".\"");
    }
    const std::string& target = row.cells[1];
    try {
        rule.target = output.find(parse_path(target));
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
                        format_path(rule.target->steps) + "\" is a " + to_string(rule.target->type));
    }
    const auto constant = constant_value(*rule.expression);
    const bool too_long = rule.target->type == Type::text && rule.target->max_length != 0 &&
                          minimum_length(*rule.expression, lookups) > rule.target->max_length;
    if (too_long || (constant && !fits(*rule.target, *constant))) {
        throw RuleError("the result is always longer than output field \"" + format_path(rule.target->steps) + "\" allows");
    }
    return rule;
}

std::vector<Rule> load_rules(const SourceFile& file, const Definition& output,
                             const std::map<std::string, Lookup>& lookups, Checker& checker, ListMapping& lists,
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

    const auto report = [&](std::size_t row, const std::string& id, const std::string& rule_problem) {
        errors.push_back(file.name + ": row " + std::to_string(row) + ": rule " + (id.empty() ? "(no id)" : id) + ": " +
                         rule_problem);
    };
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
            Rule rule = load_rule(row, output, lookups, checker);
            const auto priority = priorities.emplace(std::make_pair(rule.target->index, rule.priority), rule.id);
            if (!priority.second) {
                throw RuleError("output field \"" + format_path(rule.target->steps) + "\" already has priority " +
                                std::to_string(rule.priority) + " in rule " + priority.first->second);
            }
            lists.add(rule);
            rules.push_back(std::move(rule));
        } catch (const RuleError& error) {
            report(row.line, row.cells[0], error.what());
        }
    }
    // A broken rule could be the one that reads the list, so this check needs every rule to be valid.
    for (const Rule& rule : rules) {
        if (!errors.empty()) break;
        try {
            lists.check_complete(rule);
        } catch (const RuleError& error) {
            report(rule.line, rule.id, error.what());
            break;
        }
    }
    std::stable_sort(rules.begin(), rules.end(), [](const Rule& a, const Rule& b) {
        return std::make_pair(a.target->index, a.priority) < std::make_pair(b.target->index, b.priority);
    });
    return rules;
}

// ---------------------------------------------------------------------------------------------------------------
// Code writing

// A C++ string literal. Everything except letters, digits, spaces and _ - . becomes a three-digit octal escape, so
// configuration text can never end the literal or form an escape or trigraph of its own. A digit right after an
// escape is escaped too, because MSVC warns about it.
std::string quote(std::string_view text) {
    std::string out = "\"";
    bool after_escape = false;
    for (const char c : text) {
        const auto byte = static_cast<unsigned char>(c);
        const bool digit = c >= '0' && c <= '9';
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == ' ' || c == '_' || c == '-' || c == '.' ||
            (digit && !after_escape)) {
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
        case Type::date: return "mt::DateTime";
    }
    return "";
}

std::string steps_literal(const std::vector<PathStep>& steps) {
    std::string text;
    for (const PathStep& step : steps) {
        if (!text.empty()) text += ", ";
        text += "mt::PathStep{" + text_literal(step.name) + ", " + (step.is_list ? "true" : "false") + "}";
    }
    return "{" + text + "}";
}

std::string field_literal(const FieldInfo& field) {
    return "mt::FieldInfo{" + std::to_string(field.index) + ", " + steps_literal(field.steps) + ", mt::Type::" + to_string(field.type) + ", " + std::to_string(field.max_length) + ", " +
           (field.mandatory ? "true" : "false") + ", " + (field.sensitive ? "true" : "false") + "}";
}

// Constants shared by all rules.
struct Constants {
    explicit Constants(const std::map<std::string, Lookup>& lookup_tables) : lookups(lookup_tables) {}

    const std::map<std::string, Lookup>& lookups;
    std::map<std::string, std::size_t> numbers;  // by plain notation
    std::map<std::string, std::size_t> functions;  // by call that finds the function
    std::map<std::pair<std::string, std::size_t>, std::size_t> tables;  // by table name and column
    std::string declarations;

    std::string function(const Node& call) {
        std::string types;
        for (const auto& child : call.children) {
            types += (types.empty() ? "" : ", ") + std::string("mt::Type::") + to_string(child->type);
        }
        const std::string find = "mt::find_function(" + quote(call.text) + ", {" + types + "})";
        const auto entry = functions.emplace(find, functions.size());
        const std::string name = "kFunction" + std::to_string(entry.first->second);
        if (entry.second) declarations += "const mt::Function " + name + " = " + find + ";\n";
        return name;
    }

    std::string table(const Node& call) {
        const Lookup& lookup = lookups.at(call.children[0]->text);
        const std::size_t column = column_of(call, lookup);
        const auto entry = tables.emplace(std::make_pair(call.children[0]->text, column), tables.size());
        const std::string name = "kLookup" + std::to_string(entry.first->second);
        if (entry.second) {
            declarations += "const mt::LookupTable " + name + " = {\n";
            for (const auto& row : lookup.rows) {
                declarations += "    {" + text_literal(row.first) + ", " + text_literal(row.second[column]) + "},\n";
            }
            declarations += "};\n";
        }
        return name;
    }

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

    void line_or_fail(const std::string& call) { line("if (!scope." + call + ") return " + failure_ + ";"); }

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
            case NodeKind::call: return emit_call(node);
        }
        throw std::logic_error("cannot generate code for this node");
    }

    std::string emit_call(const Node& node) {
        if (node.text == "now") return "scope.now()";
        if (node.text == "first_non_empty") return emit_first_non_empty(node);
        if (node.text == "lookup") {
            const std::string key = emit(*node.children[1]);
            const std::string variable = new_variable();
            line("std::string " + variable + ";");
            line_or_fail("lookup(" + constants_.table(node) + ", " + key + ", " + variable + ")");
            return variable;
        }
        std::string arguments;
        for (const auto& child : node.children) {
            const std::string argument = emit(*child);
            arguments += (arguments.empty() ? "" : ", ") + std::string("mt::Value(") + argument + ")";
        }
        const std::string variable = new_variable();
        line(std::string(cpp_type(node.type)) + " " + variable + "{};");
        line_or_fail("call(" + constants_.function(node) + ", {" + arguments + "}, " + variable + ")");
        return variable;
    }

    // Each argument becomes a lambda, so that a missing field ends only that argument. Arguments after the first
    // one with a value are not evaluated.
    std::string emit_first_non_empty(const Node& node) {
        const std::string type = cpp_type(node.type);
        const std::string variable = new_variable();
        const std::string empty = new_variable();
        line(type + " " + variable + "{};");
        line("bool " + empty + " = true;");
        for (const auto& child : node.children) {
            const std::string argument = new_variable();
            const std::string out = new_variable();
            line("if (" + empty + ") {");
            ++indent_;
            line("const auto " + argument + " = [&](" + type + "& " + out + ") -> bool {");
            ++indent_;
            const std::string outer_failure = std::exchange(failure_, "false");
            const std::string value = emit(*child);
            line(out + " = " + value + ";");
            line("return true;");
            failure_ = outer_failure;
            --indent_;
            line("};");
            line_or_fail("try_argument(" + argument + ", " + variable + ", " + empty + ")");
            --indent_;
            line("}");
        }
        line("if (" + empty + ") {");
        line("    scope.warn_all_empty();");
        line("    return " + failure_ + ";");
        line("}");
        return variable;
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
    std::string failure_ = "mt::RuleOutcome::failed";  // what the enclosing function returns on failure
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

struct OutputList {
    std::vector<PathStep> input;
    std::vector<PathStep> output;
};

// The output lists that rules fill, by path, with parents before children.
std::vector<OutputList> filled_lists(const Definition& output, const ListMapping& mapping) {
    std::vector<OutputList> lists;
    std::set<std::string> seen;
    for (const FieldInfo& field : output.fields) {
        for (const auto& list : lists_around(field)) {
            const auto* source = mapping.source(list);
            if (source != nullptr && seen.insert(format_path(list)).second) lists.push_back({*source, list});
        }
    }
    return lists;
}

// The code for a position in the list plans.
std::string list_index(const std::vector<OutputList>& lists, const std::vector<PathStep>& path) {
    for (std::size_t i = 0; i < lists.size(); ++i) {
        if (format_path(lists[i].output) == format_path(path)) return std::to_string(i);
    }
    return "mt::kNoList";
}

std::string write_lists(const std::vector<OutputList>& lists, const Definition& output) {
    std::string code;
    for (const OutputList& list : lists) {
        const bool plain_values = output.find(list.output) != nullptr;
        FieldInfo enclosing;
        enclosing.steps.assign(list.output.begin(), list.output.end() - 1);
        const auto parents = lists_around(enclosing);
        code += "    {mt::ListInfo{" + steps_literal(list.input) + ", false},\n     mt::ListInfo{" +
                steps_literal(list.output) + ", " + (plain_values ? "true" : "false") + "},\n     " +
                (parents.empty() ? "mt::kNoList" : list_index(lists, parents.back())) + "},\n";
    }
    return code;
}

std::string write_source(const std::string& name, const Definition& input, const Definition& output,
                         const std::map<std::string, Lookup>& lookups, const std::vector<Rule>& rules,
                         const std::vector<OutputList>& lists) {
    Constants constants(lookups);
    std::string functions;
    for (std::size_t i = 0; i < rules.size(); ++i) functions += RuleWriter(constants).write(rules[i], i);

    std::string plans;
    std::size_t next = 0;
    for (const FieldInfo& field : output.fields) {
        const auto around = lists_around(field);
        const std::string list = around.empty() ? "mt::kNoList" : list_index(lists, around.back());
        // Without rules for a list there are no items, and so nothing to write for its fields.
        if (!around.empty() && list == "mt::kNoList") continue;
        plans += "    {" + field_literal(field) + ",\n     " + list + ",\n     {";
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
           "const std::vector<mt::ListPlan> kLists = {\n" + write_lists(lists, output) + "};\n\n"
           "const std::vector<mt::OutputPlan> kPlans = {\n" + plans + "};\n\n"
           "}  // namespace\n\n"
           "mt::Result transform(const mt::Reader& input, mt::Writer& output, const mt::Options& options) {\n"
           "    return mt::run(kLists, kPlans, input, output, options);\n"
           "}\n\n"
           "}  // namespace mt::generated::" + name + "\n";
}

std::string write_report(const std::string& name, const Definition& input, const std::set<std::size_t>& used,
                         const Definition& output, const std::vector<Rule>& rules,
                         const std::vector<OutputList>& lists) {
    std::string report = "Transformation " + name + ": " + std::to_string(rules.size()) + " rules, " +
                         std::to_string(input.fields.size()) + " input fields, " +
                         std::to_string(output.fields.size()) + " output fields\n";
    std::string unused;
    for (const FieldInfo& field : input.fields) {
        if (used.count(field.index) == 0) unused += "  " + format_path(field.steps) + "\n";
    }
    report += "Input fields that no rule uses (dropped):\n" + (unused.empty() ? "  none\n" : unused);

    std::string without_rules;
    for (const FieldInfo& field : output.fields) {
        const bool found = std::any_of(rules.begin(), rules.end(), [&](const Rule& r) { return r.target == &field; });
        if (!found) without_rules += "  " + format_path(field.steps) + "\n";
    }
    report += "Output fields without rules:\n" + (without_rules.empty() ? "  none\n" : without_rules);
    if (!lists.empty()) report += "Output lists:\n";
    for (const OutputList& list : lists) {
        report += "  " + format_path(list.output) + " from " + format_path(list.input) + "\n";
    }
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
    std::map<std::string, Lookup> lookups;
    for (const LookupSource& source : configuration.lookups) {
        if (!lookups.emplace(source.name, load_lookup(source.file, result.errors)).second) {
            result.errors.push_back(source.file.name + ": another lookup table is also named \"" + source.name + "\"");
        }
    }
    // Problems in a definition would cause misleading errors about unknown fields in the rules.
    if (!result.errors.empty()) return result;

    std::set<std::size_t> used;
    Checker checker(input, lookups, used);
    ListMapping mapping;
    const std::vector<Rule> rules = load_rules(configuration.rules, output, lookups, checker, mapping, result.errors);
    if (!result.errors.empty()) return result;

    for (const FieldInfo& field : output.fields) {
        const bool has_rule = std::any_of(rules.begin(), rules.end(), [&](const Rule& r) { return r.target == &field; });
        if (field.mandatory && !has_rule && !output.defaults[field.index]) {
            result.errors.push_back(configuration.output.name + ": field " + std::to_string(field.index + 1) + " (" +
                                    format_path(field.steps) + "): is mandatory but has no rule and no default, so every message " +
                                    "would be rejected");
        }
    }
    if (!result.errors.empty()) return result;

    const std::vector<OutputList> lists = filled_lists(output, mapping);
    result.header = write_header(configuration.name);
    result.source = write_source(configuration.name, input, output, lookups, rules, lists);
    result.report = write_report(configuration.name, input, used, output, rules, lists);
    return result;
}

}  // namespace mt::gen
