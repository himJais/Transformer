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

Generated run_with_lookup(const std::string& rows, const std::string& table, const std::string& file = "codes.csv") {
    return generate({"example",
                     {"input.json", R"({"fields": [{"path": "s", "type": "text"}, {"path": "a", "type": "number"}]})"},
                     {"output.json", R"({"fields": [{"path": "t", "type": "text", "max_length": 3}]})"},
                     {"rules.csv", kHeader + rows},
                     {{"codes", {file, table}}}});
}

const std::string kListInput = R"({"fields": [
    {"path": "currency", "type": "text"}, {"path": "items[].price", "type": "number"},
    {"path": "items[].parts[].id", "type": "text"}, {"path": "fees[].amount", "type": "number"},
    {"path": "tags[]", "type": "text"}]})";
const std::string kListOutput = R"({"fields": [
    {"path": "total", "type": "number"}, {"path": "lines[].amount", "type": "number"},
    {"path": "lines[].fee", "type": "number"}, {"path": "lines[].currency", "type": "text"},
    {"path": "lines[].parts[].id", "type": "text"}, {"path": "tag", "type": "text"}]})";

std::string list_error(const std::string& rows) {
    const auto generated = run(rows, kListOutput, kListInput);
    return generated.errors.size() == 1 ? generated.errors[0] : std::to_string(generated.errors.size()) + " errors";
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

TEST(GeneratorErrors, FunctionCalls) {
    EXPECT_EQ(run("R1,t,1,,upper(a),\n").errors,
              Errors{"rules.csv: row 2: rule R1: expression: function upper takes (text) but is called with (number) "
                     "(at character 1)"});
    EXPECT_EQ(run("R1,t,1,,\"substring(s, s)\",\n").errors,
              Errors{"rules.csv: row 2: rule R1: expression: function substring takes (text, number) or "
                     "(text, number, number) but is called with (text, text) (at character 1)"});
    EXPECT_EQ(run("R1,n,1,,to_number('x'),\n").errors,
              Errors{"rules.csv: row 2: rule R1: expression: function to_number always fails with these arguments "
                     "(at character 1)"});
    EXPECT_EQ(run("R1,t,1,,\"format_date(now(), 'YYYY')\",\n").errors,
              Errors{"rules.csv: row 2: rule R1: expression: the date pattern may only use yyyy, yy, MM, dd, HH, mm, "
                     "ss, T and Z as letters (at character 1)"});
    for (const char* call : {"now()", "format_date(now(1), 'dd')", "first_non_empty()", "first_non_empty(s, a)",
                             "concat()", "concat(s, a)", "lookup('x', s)", "min(s)"}) {
        EXPECT_EQ(run(std::string("R1,t,1,,\"") + call + "\",\n").errors.size(), 1U) << call;
    }
}

TEST(GeneratorErrors, CalculatedTextThatIsAlwaysTooLong) {
    const Errors expected{"rules.csv: row 2: rule R1: the result is always longer than output field \"t\" allows"};
    EXPECT_EQ(run("R1,t,1,,\"pad_left(s, 4, '0')\",\n").errors, expected);
    EXPECT_EQ(run("R1,t,1,,\"concat(s, 'ab', 'cd')\",\n").errors, expected);
    EXPECT_EQ(run_with_lookup("R1,t,1,,\"lookup('codes', s)\",\n", "key,value\nA,1234\nB,12345\n").errors, expected);
    EXPECT_TRUE(run_with_lookup("R1,t,1,,\"lookup('codes', s)\",\n", "key,value\nA,123\nB,12345\n").errors.empty());
    EXPECT_TRUE(run("R1,t,1,,\"pad_left(s, 3, '0')\",\n").errors.empty());
}

TEST(GeneratorErrors, Lookups) {
    const std::string table = "key,number,places\nUSD,840,2\n";
    const auto error = [&](const std::string& call) {
        const auto generated = run_with_lookup("R1,t,1,,\"" + call + "\",\n", table);
        return generated.errors.empty() ? "" : generated.errors[0];
    };
    EXPECT_EQ(error("lookup('codes', s, 'number')"), "");
    EXPECT_EQ(error("lookup('other', s)"),
              "rules.csv: row 2: rule R1: expression: unknown lookup table \"other\" (at character 8)");
    EXPECT_EQ(error("lookup('codes', s, 'x')"),
              "rules.csv: row 2: rule R1: expression: lookup table \"codes\" has no column \"x\" (at character 20)");
    EXPECT_EQ(error("lookup('codes', 'EUR', 'number')"),
              "rules.csv: row 2: rule R1: expression: lookup table \"codes\" has no key \"EUR\" (at character 17)");
    EXPECT_NE(error("lookup('codes', s)"), "");
    EXPECT_NE(error("lookup('codes', a, 'number')"), "");
    EXPECT_NE(error("lookup(s, s)"), "");
    EXPECT_NE(error("lookup('codes')"), "");
}

TEST(GeneratorErrors, LookupFiles) {
    EXPECT_EQ(run_with_lookup("", "key,value\nA,1\nA,2\n").errors, Errors{"codes.csv: row 3: key \"A\" is repeated"});
    EXPECT_EQ(run_with_lookup("", "key,value\nA\n").errors,
              Errors{"codes.csv: row 2: expected 2 columns but found 1"});
    for (const char* bad : {"", "key\nA\n", "key,a,a\n", "key,\n", "key,a\n\"A"}) {
        EXPECT_EQ(run_with_lookup("", bad).errors.size(), 1U) << bad;
    }
    EXPECT_TRUE(run_with_lookup("", R"({"A": "1", "B": 2})", "codes.json").errors.empty());
    EXPECT_TRUE(run_with_lookup("", R"({"A": {"x": "1", "y": 2}, "B": {"y": 3, "x": 4}})", "codes.json").errors.empty());
    for (const char* bad : {"{", "{}", "[]", R"({"A": true})", R"({"A": "1", "A": "2"})", R"({"A": {}})",
                            R"({"A": {"x": 1}, "B": {"y": 1}})", R"({"A": "1", "B": {"y": 1}})"}) {
        EXPECT_EQ(run_with_lookup("", bad, "codes.json").errors.size(), 1U) << bad;
    }
}

TEST(GeneratorErrors, AmbiguousLists) {
    EXPECT_EQ(list_error("R1,total,1,,items[].price,\n"),
              "rules.csv: row 2: rule R1: reads input list \"items[]\" but output field \"total\" is not in a list, so "
              "the item to use is ambiguous");
    EXPECT_EQ(list_error("R1,lines[].amount,1,items[].parts[].id = 'a',1,\n"),
              "rules.csv: row 2: rule R1: reads input list \"items[].parts[]\" but output field \"lines[].amount\" is in "
              "fewer lists, so the item to use is ambiguous");
    EXPECT_EQ(list_error("R1,lines[].amount,1,,items[].price + fees[].amount,\n"),
              "rules.csv: row 2: rule R1: reads both input list \"items[]\" and \"fees[]\", so the items to combine are "
              "ambiguous");
    EXPECT_EQ(list_error("R1,lines[].amount,1,,items[].price,\nR2,lines[].fee,1,,fees[].amount,\n"),
              "rules.csv: row 3: rule R2: fills output list \"lines[]\" from input list \"fees[]\", but rule R1 fills it "
              "from \"items[]\"");
    EXPECT_EQ(list_error("R1,lines[].currency,1,,currency,\n"),
              "rules.csv: row 2: rule R1: no rule for output list \"lines[]\" reads an input list, so its number of "
              "items is unknown");
    EXPECT_EQ(list_error("R1,lines[].parts[].id,1,,tags[],\n"),
              "rules.csv: row 2: rule R1: no rule for output list \"lines[].parts[]\" reads an input list, so its number "
              "of items is unknown");
    EXPECT_EQ(definition_error(R"({"path": "x[]", "type": "text"}, {"path": "x.y", "type": "text"})"),
              "output.json: field 2 (x.y): \"x\" is an object here but a list in field \"x[]\"");
    EXPECT_EQ(definition_error(R"({"path": "x[]", "type": "text"}, {"path": "x[].y", "type": "text"})"),
              "output.json: field 2 (x[].y): \"x[]\" is an object here but a value in field \"x[]\"");
}

TEST(Generator, ReportsWhereListsComeFrom) {
    const auto generated = run("R1,lines[].amount,1,,items[].price,\nR2,lines[].currency,1,,currency,\n", kListOutput,
                               kListInput);
    ASSERT_TRUE(generated.errors.empty());
    EXPECT_NE(generated.report.find("Output lists:\n  lines[] from items[]\n"), std::string::npos);
}

TEST(GeneratorErrors, BadRows) {
    for (const char* priority : {"0", "-1", "1.5", "x", "", "99999999999"}) {
        EXPECT_EQ(run(std::string("R1,n,") + priority + ",,a,\n").errors.size(), 1U) << priority;
    }
    EXPECT_EQ(run("R1,n,1,,,\n").errors, Errors{"rules.csv: row 2: rule R1: expression is empty"});
    EXPECT_EQ(run("R1,n,1,,a\n").errors, Errors{"rules.csv: row 2: rule R1: expected 6 columns but found 5"});
    EXPECT_EQ(run("R1,n,1,,\"a\n").errors, Errors{"rules.csv: row 2: quoted cell is never closed"});
    EXPECT_EQ(run("R1,n[],1,,a,\n").errors.size(), 1U);
    EXPECT_EQ(run("R1,n,1,,a[],\n").errors.size(), 1U);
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
              "output.json: field 2 (x.y): \"x\" is an object here but a value in field \"x\"");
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
