#include "mt/json.h"

#include <gtest/gtest.h>

#include "generic_example.h"

using mt::JsonNode;

namespace {

mt::FieldInfo field(std::vector<std::string> names, mt::Type type) {
    mt::FieldInfo info;
    for (auto& name : names) info.steps.push_back(mt::PathStep{std::move(name), false});
    info.type = type;
    return info;
}

mt::ReadStatus read(const char* json, const mt::FieldInfo& info) {
    JsonNode document;
    std::string error;
    EXPECT_TRUE(mt::parse_json(json, document, error)) << error;
    mt::Value value;
    return mt::JsonReader(document).read(info, {}, value);
}

std::string error_of(const std::string& json) {
    const auto result = mt::transform_json(mt::generated::generic_example::transform, json);
    EXPECT_EQ(result.code, mt::ErrorCode::invalid_input);
    EXPECT_EQ(result.output, "");
    return result.message;
}

}  // namespace

TEST(Json, KeepsNumbersExact) {
    JsonNode document;
    std::string error;
    ASSERT_TRUE(mt::parse_json("[0.1, 123456789012345678901234567890.12, -9223372036854775809, 1e2, 1e250]", document,
                               error));
    EXPECT_EQ(document.items[0].number.to_string(), "0.1");
    EXPECT_EQ(document.items[1].number.to_string(), "123456789012345678901234567890.12");
    EXPECT_EQ(document.items[2].number.to_string(), "-9223372036854775809");
    EXPECT_EQ(document.items[3].number.to_string(), "100");
    EXPECT_EQ(document.items[4].kind, JsonNode::Kind::oversized_number);
}

TEST(Json, DistinguishesMissingNullAndWrongType) {
    using mt::ReadStatus;
    const auto nested = field({"a", "b"}, mt::Type::number);
    EXPECT_EQ(read(R"({"a": {"b": 1}})", nested), ReadStatus::ok);
    EXPECT_EQ(read(R"({"a": {}})", nested), ReadStatus::missing);
    EXPECT_EQ(read(R"({"a": {"b": null}})", nested), ReadStatus::null_value);
    EXPECT_EQ(read(R"({"a": null})", nested), ReadStatus::null_value);
    EXPECT_EQ(read(R"({"a": 1})", nested), ReadStatus::wrong_type);
    EXPECT_EQ(read(R"({"a": {"b": "1"}})", nested), ReadStatus::wrong_type);
    EXPECT_EQ(read(R"({"a": {"b": 1e250}})", nested), ReadStatus::wrong_type);
}

TEST(Json, RejectsInvalidInputWithoutQuotingIt) {
    const std::string message = error_of(R"({"card": "4111111111111111", oops)");
    EXPECT_EQ(message.rfind("input is not valid JSON (at byte ", 0), 0U);
    EXPECT_EQ(message.find("4111"), std::string::npos);
    EXPECT_EQ(message.find("oops"), std::string::npos);
    EXPECT_EQ(error_of("[1]"), "input must be a JSON object");
    EXPECT_NE(error_of(""), "");
    EXPECT_NE(error_of("{} {}"), "");
    EXPECT_NE(error_of("{\"a\": \"\xff\"}"), "");
}

TEST(Json, LimitsNesting) {
    EXPECT_EQ(error_of("{\"a\": " + std::string(100000, '[')), "input is nested more than 64 levels deep");
}

TEST(Json, WritesNestedAndEscapedValues) {
    mt::JsonWriter writer;
    writer.write(field({"a", "x\"y"}, mt::Type::text), {}, std::string("line\nquote\" \\ \xC3\xA9"));
    writer.write(field({"n"}, mt::Type::number), {}, mt::decimal_literal("-0.10"));
    writer.write(field({"a", "z"}, mt::Type::boolean), {}, true);
    EXPECT_EQ(writer.to_string(), "{\"a\":{\"x\\\"y\":\"line\\u000aquote\\\" \\\\ \xC3\xA9\",\"z\":true},\"n\":-0.1}");
}
