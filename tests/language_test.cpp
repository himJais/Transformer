// Compiles and runs the rules in config/language_rules.csv.
#include <gtest/gtest.h>

#include <algorithm>

#include "collecting_logger.h"
#include "language.h"
#include "mt/json.h"

namespace {

struct Run {
    std::string output;
    std::vector<std::string> warnings;

    bool warned(const std::string& line) const {
        return std::find(warnings.begin(), warnings.end(), line) != warnings.end();
    }
    bool wrote(const std::string& part) const { return output.find(part) != std::string::npos; }
};

Run run(const std::string& input) {
    CollectingLogger logger;
    const auto result = mt::transform_json(mt::generated::language::transform, input, mt::Options{&logger});
    EXPECT_TRUE(result) << result.message;
    return {result.output, logger.lines};
}

}  // namespace

TEST(Language, EvaluatesEveryKindOfRule) {
    const auto result = run(R"({"a": 0.1, "b": 0.2, "short": "abc", "secret": "s", "flag": false,
                                "customer": {"name": "Ann", "expiry-date": "2030"}, "unused": "dropped"})");
    EXPECT_EQ(result.output,
              R"({"sum":0.3,"quotient":0.5,"precedence":0.3,"limited":"Ann","or_result":"yes",)"
              R"("person":{"name":"Ann","expiry":"2030"},"2":"s","quoted":"it's, \"quoted\"","negated":true,)"
              "\"constant\":\"it's \\\"ok\\\" ?\?/ \\\\ \xC3\xA9\"}");
    EXPECT_TRUE(result.warnings.empty());
}

TEST(Language, ShortCircuits) {
    const auto or_result = run(R"({"a": 1})");
    EXPECT_TRUE(or_result.wrote(R"("or_result":"yes")"));
    EXPECT_FALSE(or_result.warned("or|b|input field is missing"));
    const auto and_result = run(R"({"a": 0})");
    EXPECT_TRUE(and_result.wrote(R"("and_result":"no")"));
    EXPECT_FALSE(and_result.warned("and|b|input field is missing"));
    EXPECT_TRUE(and_result.warned("or|b|input field is missing"));
}

TEST(Language, DivisionByZeroFallsBackToTheDefault) {
    const auto result = run(R"({"a": 1, "b": 0})");
    EXPECT_TRUE(result.wrote(R"("quotient":-1.5)"));
    EXPECT_TRUE(result.warned("quotient||division by zero"));
}

TEST(Language, UnusableInputTriesTheNextRule) {
    EXPECT_TRUE(run("{}").wrote(R"("limited":"low")"));
    EXPECT_TRUE(run("{}").warned("limited-1|customer.name|input field is missing"));
    EXPECT_TRUE(run(R"({"customer": {"name": null}})").warned("limited-1|customer.name|input field is null"));
    EXPECT_TRUE(run(R"({"short": "abcd"})").warned("quoted|short|input field is longer than its definition allows"));
}

TEST(Language, ResultThatDoesNotFitLeavesTheFieldWithoutValue) {
    const auto result = run(R"({"customer": {"name": "Alexander"}})");
    EXPECT_FALSE(result.wrote(R"("limited")"));
    EXPECT_TRUE(result.warned("limited-1|limited|result does not fit the output field"));
}

TEST(Language, WarningsNeverContainValues) {
    const auto result = run(R"({"a": "4111111111111111", "secret": 4111111111111111, "short": "4111111111111111",
                                "customer": {"name": "4111111111111111"}})");
    EXPECT_FALSE(result.warnings.empty());
    for (const auto& line : result.warnings) EXPECT_EQ(line.find("4111"), std::string::npos) << line;
}
