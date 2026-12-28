#include "mt/functions.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <stdexcept>

#include "calls.h"
#include "collecting_logger.h"
#include "mt/json.h"

namespace {

std::string text_of(const mt::Value& value) {
    if (const auto* text = std::get_if<std::string>(&value)) return *text;
    if (const auto* number = std::get_if<mt::Decimal>(&value)) return number->to_string();
    if (const auto* boolean = std::get_if<bool>(&value)) return *boolean ? "true" : "false";
    return *mt::format_date(std::get<mt::DateTime>(value), "yyyy-MM-dd HH:mm:ss");
}

std::string call(const std::string& name, const std::vector<mt::Value>& arguments) {
    std::vector<mt::Type> types;
    for (const auto& argument : arguments) types.push_back(mt::type_of(argument));
    const auto result = mt::find_function(name, types).implementation(arguments);
    return result ? text_of(*result) : "failed";
}

mt::Value t(const char* text) { return std::string(text); }
mt::Value n(const char* number) { return mt::decimal_literal(number); }

class FixedClock : public mt::Clock {
public:
    mt::DateTime now() const override { return {2026, 12, 27, 20, 12, 5}; }
};

mt::JsonResult transform(const std::string& input, CollectingLogger* logger = nullptr) {
    static const FixedClock clock;
    return mt::transform_json(mt::generated::calls::transform, input, mt::Options{logger, &clock});
}

std::string field(const std::string& input, const std::string& name) {
    mt::JsonNode document;
    std::string error;
    EXPECT_TRUE(mt::parse_json(transform(input).output, document, error));
    const auto* node = document.find(name);
    if (node == nullptr) return "absent";
    return node->kind == mt::JsonNode::Kind::boolean ? (node->boolean ? "true" : "false") : node->text;
}

}  // namespace

TEST(Functions, Text) {
    EXPECT_EQ(call("concat", {t("a"), t(""), t("bc")}), "abc");
    EXPECT_EQ(call("substring", {t("h\xC3\xA9llo"), n("2")}), "\xC3\xA9llo");
    EXPECT_EQ(call("substring", {t("h\xC3\xA9llo"), n("2"), n("2")}), "\xC3\xA9l");
    EXPECT_EQ(call("substring", {t("abc"), n("3"), n("9")}), "c");
    EXPECT_EQ(call("substring", {t("abc"), n("9"), n("1")}), "");
    EXPECT_EQ(call("substring", {t("abc"), n("0"), n("1")}), "failed");
    EXPECT_EQ(call("substring", {t("abc"), n("1"), n("-1")}), "failed");
    EXPECT_EQ(call("substring", {t("abc"), n("1.5")}), "failed");
    EXPECT_EQ(call("trim", {t(" \ta b\n")}), "a b");
    EXPECT_EQ(call("trim", {t("  ")}), "");
    EXPECT_EQ(call("upper", {t("aZ\xC3\xA9")}), "AZ\xC3\xA9");
    EXPECT_EQ(call("lower", {t("AbC1")}), "abc1");
    EXPECT_EQ(call("pad_left", {t("42"), n("5"), t("0")}), "00042");
    EXPECT_EQ(call("pad_right", {t("\xC3\xA9"), n("3"), t(".")}), "\xC3\xA9..");
    EXPECT_EQ(call("pad_left", {t("12345"), n("3"), t("0")}), "12345");
    EXPECT_EQ(call("pad_left", {t("1"), n("3"), t("ab")}), "failed");
    EXPECT_EQ(call("pad_left", {t("1"), n("1e18"), t("0")}), "failed");
    EXPECT_EQ(call("replace", {t("a-b-"), t("-"), t("--")}), "a--b--");
    EXPECT_EQ(call("replace", {t("a"), t(""), t("x")}), "failed");
}

TEST(Functions, Mask) {
    EXPECT_EQ(call("mask", {t("4111111111111111")}), "************1111");
    EXPECT_EQ(call("mask", {t("4111111111111111"), n("6"), n("4")}), "411111******1111");
    EXPECT_EQ(call("mask", {t("1234")}), "****");
    EXPECT_EQ(call("mask", {t("12345678"), n("6"), n("4")}), "********");
    EXPECT_EQ(call("mask", {t("1234"), n("-1"), n("0")}), "failed");
}

TEST(Functions, Numbers) {
    EXPECT_EQ(call("round", {n("-2.5")}), "-3");
    EXPECT_EQ(call("round", {n("1.005"), n("2")}), "1.01");
    EXPECT_EQ(call("round", {n("1.005"), n("-2")}), "failed");
    EXPECT_EQ(call("min", {n("3"), n("-1"), n("2")}), "-1");
    EXPECT_EQ(call("max", {n("3"), n("-1"), n("3.01")}), "3.01");
    EXPECT_EQ(call("abs", {n("-0.5")}), "0.5");
    EXPECT_EQ(call("abs", {n("7")}), "7");
}

TEST(Functions, Conversions) {
    EXPECT_EQ(call("to_text", {n("-1.50")}), "-1.5");
    EXPECT_EQ(call("to_text", {true}), "true");
    EXPECT_EQ(call("to_number", {t("0012.50")}), "12.5");
    EXPECT_EQ(call("to_number", {t(" 1")}), "failed");
    EXPECT_EQ(call("parse_date", {t("27/12/2026"), t("dd/MM/yyyy")}), "2026-12-27 00:00:00");
    EXPECT_EQ(call("parse_date", {t("x"), t("dd/MM/yyyy")}), "failed");
    EXPECT_EQ(call("format_date", {mt::DateTime{2026, 1, 2, 3, 4, 5}, t("ssmmHHddMMyy")}), "050403020126");
}

TEST(Functions, CustomFunction) {
    EXPECT_EQ(call("shift_decimal", {n("12.34"), n("2")}), "1234");
    EXPECT_EQ(call("shift_decimal", {n("5"), n("-2")}), "0.05");
    EXPECT_EQ(call("shift_decimal", {n("5"), n("0.5")}), "failed");
}

TEST(Functions, RegistryRejectsMistakes) {
    mt::FunctionRegistry registry;
    std::optional<std::string> (*function)(const std::string&) = [](const std::string& text) {
        return std::optional<std::string>(text);
    };
    registry.add("same", function);
    EXPECT_THROW(registry.add("same", function), std::logic_error);
    for (const char* name : {"", "Upper", "a b", "1a", "lookup", "now", "first_non_empty", "and"}) {
        EXPECT_THROW(registry.add(name, function), std::logic_error) << name;
    }
    EXPECT_THROW(mt::find_function("trim", {mt::Type::number}), std::logic_error);
}

TEST(Calls, ConvertAmountsWithLookups) {
    EXPECT_EQ(field(R"({"amount": "50.00", "unit": "cent"})", "minor"), "000000005000");
    EXPECT_EQ(field(R"({"amount": "5000", "unit": "none"})", "minor"), "000000005000");
    EXPECT_EQ(field(R"({"amount": "5000", "unit": "none"})", "code"), "392");
    EXPECT_EQ(field(R"({"amount": "50.005", "unit": "cent"})", "minor"), "absent");
    EXPECT_EQ(field(R"({"amount": "9999999999999", "unit": "cent"})", "minor"), "absent");
    EXPECT_EQ(field(R"({"color": "say \"hi\""})", "color"), "quoted key");
}

TEST(Calls, FailuresAreLoggedWithoutValues) {
    CollectingLogger logger;
    transform(R"({"amount": "4111x", "unit": "4111", "date": "4111", "card": 4111})", &logger);
    const auto logged = [&](const char* line) {
        return std::find(logger.lines.begin(), logger.lines.end(), line) != logger.lines.end();
    };
    EXPECT_TRUE(logged("minor||function to_number cannot produce a result from its arguments"));
    EXPECT_TRUE(logged("code||lookup key is not in the table"));
    EXPECT_TRUE(logged("date||function parse_date cannot produce a result from its arguments"));
    EXPECT_TRUE(logged("card|card|input field has the wrong type"));
    for (const auto& line : logger.lines) EXPECT_EQ(line.find("4111"), std::string::npos) << line;
}

TEST(Calls, FirstNonEmptyAcceptsMissingFields) {
    EXPECT_EQ(field(R"({"first": "Ann", "second": "Bob"})", "name"), "Ann");
    EXPECT_EQ(field(R"({"first": "", "second": "Bob"})", "name"), "Bob");
    EXPECT_EQ(field(R"({"first": null})", "name"), "nobody");
    EXPECT_EQ(field("{}", "name"), "nobody");
    EXPECT_EQ(field(R"({"second": "Bob"})", "tidy_name"), "BOB");
    EXPECT_EQ(field(R"({"first": "  ", "second": "Bob"})", "tidy_name"), "BOB");
    // The wrong type is an error, not a missing field.
    EXPECT_EQ(field(R"({"first": 1, "second": "Bob"})", "name"), "absent");

    CollectingLogger logger;
    transform("{}", &logger);
    EXPECT_EQ(std::count_if(logger.lines.begin(), logger.lines.end(),
                            [](const std::string& line) { return line.rfind("name|", 0) == 0; }),
              0);
    EXPECT_EQ(std::count(logger.lines.begin(), logger.lines.end(), "tidy||every argument of first_non_empty is empty"),
              1);
}

TEST(Calls, DatesUseTheGivenClock) {
    EXPECT_EQ(field("{}", "sent"), "2026-12-27T20:12:05Z");
    EXPECT_EQ(field(R"({"date": "2026-12-27"})", "expired"), "true");
    EXPECT_EQ(field(R"({"date": "2026-12-28"})", "expired"), "false");
    EXPECT_EQ(field(R"({"date": "2026-12-28"})", "date"), "281226");
    EXPECT_EQ(field(R"({"date": "2026-02-30"})", "date"), "absent");
}

TEST(Calls, MaskHidesTheMiddle) { EXPECT_EQ(field(R"({"card": "4111111111111111"})", "card"), "411111******1111"); }
