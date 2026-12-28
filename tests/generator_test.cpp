#include "generator.h"

#include <gtest/gtest.h>

using namespace mt::gen;

namespace {

const std::string kHeader = "rule_id,target,priority,condition,expression,description\n";

Generated run(const std::string& rows,
              const std::string& output = R"({"fields": [{"path": "n", "type": "number", "max_length": 4},
                                                         {"path": "t", "type": "text", "max_length": 3}]})",
              const std::string& input = R"({"fields": [{"path": "a", "type": "number"},
                                                        {"path": "s", "type": "text"},
                                                        {"path": "f", "type": "boolean"}]})") {
    return generate({"example", {"input.json", input}, {"output.json", output}, {"rules.csv", kHeader + rows}});
}

using Errors = std::vector<std::string>;

std::string definition_error(const std::string& field) {
    const auto generated = run("", R"({"fields": [)" + field + "]}");
    return generated.errors.size() == 1 ? generated.errors[0] : std::to_string(generated.errors.size()) + " errors";
}

}  // namespace

TEST(GeneratorErrors, NameFileRowRuleAndProblem) {
    EXPECT_EQ(run("R1,n,1,,missing + 1,\n").errors,
              Errors{"rules.csv: row 2: rule R1: expression: unknown input field \"missing\" (at character 1)"});
    EXPECT_EQ(run("R1,x,1,,a,\n").errors, Errors{"rules.csv: row 2: rule R1: unknown output field \"x\""});
    EXPECT_EQ(run("R1,n,1,,twice(a),\n").errors,
              Errors{"rules.csv: row 2: rule R1: expression: unknown function \"twice\" (at character 1)"});
}

TEST(GeneratorErrors, ReportsEveryBadRow) {
    EXPECT_EQ(run("R1,n,1,,b,\nR2,n,2,,a,\nR3,n,3,,c,\n").errors.size(), 2U);
}

TEST(GeneratorErrors, DuplicatePriority) {
    EXPECT_EQ(run("R1,n,1,,a,\nR2,n,1,,a,\n").errors,
              Errors{"rules.csv: row 3: rule R2: output field \"n\" already has priority 1 in rule R1"});
}

TEST(GeneratorErrors, DuplicateRuleId) {
    EXPECT_EQ(run("R1,n,1,,a,\nR1,n,2,,a,\n").errors,
              Errors{"rules.csv: row 3: rule R1: rule_id is already used in row 2"});
}

TEST(GeneratorErrors, WrongTypes) {
    EXPECT_EQ(run("R1,n,1,,a + s,\n").errors,
              Errors{"rules.csv: row 2: rule R1: expression: arithmetic needs a number but this is a text "
                     "(at character 5)"});
    EXPECT_EQ(run("R1,n,1,a = s,a,\n").errors,
              Errors{"rules.csv: row 2: rule R1: condition: cannot compare a number with a text (at character 3)"});
    EXPECT_EQ(run("R1,n,1,a,a,\n").errors.size(), 1U);
    EXPECT_EQ(run("R1,n,1,NOT a,a,\n").errors.size(), 1U);
    EXPECT_EQ(run("R1,n,1,f < TRUE,a,\n").errors.size(), 1U);
}

TEST(GeneratorErrors, ResultsThatCannotFit) {
    EXPECT_EQ(run("R1,n,1,,s,\n").errors,
              Errors{"rules.csv: row 2: rule R1: the result is a text but output field \"n\" is a number"});
    EXPECT_EQ(run("R1,t,1,,'long',\n").errors,
              Errors{"rules.csv: row 2: rule R1: the result is always longer than output field \"t\" allows"});
    EXPECT_EQ(run("R1,n,1,,100 * 100,\n").errors.size(), 1U);
    EXPECT_EQ(run("R1,n,1,,a / (1 - 1),\n").errors.size(), 1U);
    EXPECT_TRUE(run("R1,n,1,,99 * 100,\n").errors.empty());
}

TEST(GeneratorErrors, BadRows) {
    for (const char* priority : {"0", "-1", "1.5", "x", "", "99999999999"}) {
        EXPECT_EQ(run(std::string("R1,n,") + priority + ",,a,\n").errors.size(), 1U) << priority;
    }
    EXPECT_EQ(run("R1,n,1,,,\n").errors, Errors{"rules.csv: row 2: rule R1: expression is empty"});
    EXPECT_EQ(run("R1,n,1,,a\n").errors, Errors{"rules.csv: row 2: rule R1: expected 6 columns but found 5"});
    EXPECT_EQ(run("R1,n,1,,\"a\n").errors, Errors{"rules.csv: row 2: quoted cell is never closed"});
    EXPECT_EQ(run("R1,n[],1,,a,\n").errors.size(), 1U);
    EXPECT_EQ(generate({"x", {"i", R"({"fields": []})"}, {"o", R"({"fields": []})"}, {"r.csv", "id,x\n"}}).errors.size(),
              1U);
}

TEST(GeneratorErrors, BadDefinitions) {
    EXPECT_EQ(definition_error(R"({"path": "x", "type": "float"})"),
              "output.json: field 1 (x): unknown type \"float\"; use text, number or boolean");
    EXPECT_EQ(definition_error(R"({"path": "x", "type": "text", "size": 1})"),
              "output.json: field 1 (x): unknown property \"size\"");
    EXPECT_EQ(definition_error(R"({"path": "x", "type": "text", "max_length": 2, "default": "abc"})"),
              "output.json: field 1 (x): the default does not fit the field's type or max_length");
    EXPECT_EQ(definition_error(R"({"path": "x", "type": "text"}, {"path": "`x`", "type": "text"})"),
              "output.json: field 2 (`x`): this path is already defined");
    EXPECT_EQ(definition_error(R"({"path": "x", "type": "text"}, {"path": "x.y", "type": "text"})"),
              "output.json: x: is a value but also contains x.y");
    EXPECT_EQ(definition_error(R"({"path": "x", "type": "text", "mandatory": true})"),
              "output.json: field 1 (x): is mandatory but has no rule and no default, so every message would be "
              "rejected");
    for (const char* bad : {R"({"type": "text"})", R"({"path": "x"})", R"("x")",
                            R"({"path": "x", "type": "text", "max_length": 0})",
                            R"({"path": "x", "type": "text", "max_length": 1.5})",
                            R"({"path": "x", "type": "text", "mandatory": 1})",
                            R"({"path": "x", "path": "y", "type": "text"})", "{"}) {
        EXPECT_EQ(definition_error(bad).rfind("output.json: ", 0), 0U) << bad;
    }
    EXPECT_EQ(run("", R"({"fields": []})", R"({"fields": [{"path": "x", "type": "text", "default": "a"}]})").errors,
              Errors{"input.json: field 1 (x): \"default\" is allowed in the output definition only"});
}

TEST(Generator, IsRepeatableAndNamesRules) {
    const auto first = run("R-1,n,1,a > 1,a,\nR.2,t,1,,'x',\n");
    const auto second = run("R-1,n,1,a > 1,a,\nR.2,t,1,,'x',\n");
    EXPECT_EQ(first.source, second.source);
    EXPECT_EQ(first.header, second.header);
    EXPECT_NE(first.source.find("// Rule R-1\n"), std::string::npos);
    EXPECT_NE(first.source.find("// Rule R.2\n"), std::string::npos);
}

TEST(Generator, ReportsUnusedInputFields) {
    EXPECT_EQ(run("R1,n,1,,a,\n").report,
              "Transformation example: 1 rules, 3 input fields, 2 output fields\n"
              "Input fields that no rule uses (dropped):\n  s\n  f\n"
              "Output fields without rules:\n  t\n");
}

TEST(Generator, KeepsConfigurationTextOutOfTheCode) {
    EXPECT_EQ(run("\"R1\nint x;\",n,1,,a,\n").errors.size(), 1U);
    const std::string output = R"({"fields": [{"path": "t", "type": "text"}]})";
    const auto generated = run("R1,t,1,,\"'\"\"); system(\"\"id\"\"); //\\'\",evil*/\n", output);
    ASSERT_TRUE(generated.errors.empty());
    EXPECT_EQ(generated.source.find("system("), std::string::npos);
    EXPECT_EQ(generated.source.find("evil"), std::string::npos);
    EXPECT_EQ(generate({"a b", {"i", "{}"}, {"o", "{}"}, {"r", ""}}).errors.size(), 1U);
}
