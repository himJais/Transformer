// Compiles and runs the rules in config/lists_rules.csv.
#include <gtest/gtest.h>

#include "collecting_logger.h"
#include "lists.h"
#include "mt/json.h"

namespace {

mt::JsonResult transform(const std::string& input, CollectingLogger* logger = nullptr) {
    return mt::transform_json(mt::generated::lists::transform, input, mt::Options{logger});
}

using Lines = std::vector<std::string>;

}  // namespace

TEST(Lists, MapEveryItemInOrder) {
    const auto result = transform(R"({"order": {"currency": "EUR", "items": [
        {"price": 0.1, "name": "a", "parts": [{"id": "p1"}, {"id": "p2"}]},
        {"price": 100, "name": "b", "parts": []},
        {"price": 3, "name": "c", "parts": [{}, {"id": "p3"}]}]}, "tags": ["x", 5, "z"]})");
    ASSERT_TRUE(result) << result.message;
    EXPECT_EQ(result.output,
              R"({"first":"start","lines":[)"
              R"({"amount":0.2,"currency":"EUR","size":"small","detail":{"parts":[{"id":"p1","owner":"a"},{"id":"p2","owner":"a"}]}},)"
              R"({"amount":200,"currency":"EUR","size":"large","detail":{"parts":[]}},)"
              R"({"amount":6,"currency":"EUR","size":"small","detail":{"parts":[{"owner":"c"},{"id":"p3","owner":"c"}]}}],)"
              R"("labels":["X",null,"Z"]})");
}

TEST(Lists, AnEmptyListStaysEmpty) {
    const auto result = transform(R"({"order": {"items": []}, "tags": []})");
    ASSERT_TRUE(result) << result.message;
    EXPECT_EQ(result.output, R"({"first":"start","lines":[],"labels":[]})");
}

TEST(Lists, WarningsAndErrorsNameTheItem) {
    CollectingLogger logger;
    const auto result = transform(R"({"order": {"currency": "EUR", "items": [
        {"price": 1, "name": "a", "parts": [{"id": 1}]}, {"name": "b", "parts": []}, null]}, "tags": []})",
                                  &logger);
    EXPECT_EQ(result.code, mt::ErrorCode::missing_mandatory_fields);
    EXPECT_EQ(result.missing_fields, (Lines{"lines[1].amount", "lines[2].amount"}));
    EXPECT_EQ(result.output, "");
    EXPECT_EQ(logger.lines,
              (Lines{"|order.items[2].parts[]|input list is null", "amount|order.items[1].price|input field is missing",
                     "amount|order.items[2].price|input field is null",
                     "size|order.items[1].price|input field is missing", "size|order.items[2].price|input field is null",
                     "part|order.items[0].parts[0].id|input field has the wrong type"}));
}

TEST(Lists, AMissingListLeavesMandatoryFieldsWithoutValue) {
    for (const char* input : {"{}", R"({"order": null})", R"({"order": {"items": {}}})", R"({"order": {"items": null}})"}) {
        const auto result = transform(input);
        EXPECT_EQ(result.code, mt::ErrorCode::missing_mandatory_fields) << input;
        EXPECT_EQ(result.missing_fields, Lines{"lines[].amount"}) << input;
    }
}

TEST(Lists, AMissingOptionalListIsLeftOut) {
    CollectingLogger logger;
    const auto result = transform(R"({"order": {"items": [{"price": 1}]}})", &logger);
    ASSERT_TRUE(result) << result.message;
    EXPECT_EQ(result.output, R"({"first":"start","lines":[{"amount":2,"size":"small"}]})");
    EXPECT_EQ(logger.lines[0], "|order.items[0].parts[]|input list is missing");
    EXPECT_EQ(logger.lines[1], "|tags[]|input list is missing");
}
