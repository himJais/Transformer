// The transformations in examples/, from configuration to output.
#include <gtest/gtest.h>

#include "card_example.h"
#include "collecting_logger.h"
#include "generic_example.h"
#include "generic_mandatory.h"
#include "mt/json.h"
#include "order_example.h"

namespace {

std::string output_of(const char* input) {
    const auto result = mt::transform_json(mt::generated::generic_example::transform, input);
    EXPECT_TRUE(result) << result.message;
    return result.output;
}

}  // namespace

TEST(GenericExample, UsesTheFirstMatchingRule) {
    EXPECT_EQ(output_of(R"({"field1": 50, "field2": 3})"), R"({"field4":2000})");
    EXPECT_EQ(output_of(R"({"field1": 150, "field2": 3})"), R"({"field4":7500})");
}

TEST(GenericExample, LeavesTheFieldOutWhenNothingMatches) {
    EXPECT_EQ(output_of(R"({"field1": 10, "field2": 3})"), "{}");
}

TEST(GenericExample, WarnsAboutWrongTypes) {
    CollectingLogger logger;
    const auto result = mt::transform_json(mt::generated::generic_example::transform,
                                           R"({"field1": "abc", "field2": 3})", mt::Options{&logger});
    EXPECT_TRUE(result);
    EXPECT_EQ(result.output, "{}");
    EXPECT_EQ(logger.lines, (std::vector<std::string>{"R1|field1|input field has the wrong type",
                                                      "R2|field1|input field has the wrong type"}));
}

TEST(GenericExample, RejectsTheMessageWhenAMandatoryFieldHasNoValue) {
    for (const char* input : {R"({"field1": 10, "field2": 3})", R"({"field1": "abc", "field2": 3})"}) {
        const auto result = mt::transform_json(mt::generated::generic_mandatory::transform, input);
        EXPECT_EQ(result.code, mt::ErrorCode::missing_mandatory_fields);
        EXPECT_EQ(result.missing_fields, std::vector<std::string>{"field4"});
        EXPECT_EQ(result.message, "mandatory output fields have no value: field4");
        EXPECT_EQ(result.output, "");
    }
    EXPECT_EQ(mt::transform_json(mt::generated::generic_mandatory::transform, R"({"field1": 50, "field2": 3})").output,
              R"({"field4":2000})");
}

TEST(CardExample, ProducesFieldsByNumber) {
    const auto dollars = mt::transform_json(
        mt::generated::card_example::transform,
        R"({"type": "authorization", "card": {"number": "4111111111111111"}, "amount": "50.00", "currency": "USD"})");
    EXPECT_EQ(dollars.output, R"({"mti":"0100","2":"4111111111111111","4":"000000005000","49":"840"})");
    const auto yen = mt::transform_json(
        mt::generated::card_example::transform,
        R"({"type": "authorization", "card": {"number": "4111111111111111"}, "amount": "5000", "currency": "JPY"})");
    EXPECT_EQ(yen.output, R"({"mti":"0100","2":"4111111111111111","4":"000000005000","49":"392"})");
}

TEST(CardExample, RejectsBadRequestsWithoutRevealingValues) {
    CollectingLogger logger;
    const auto result = mt::transform_json(
        mt::generated::card_example::transform,
        R"({"type": "refund", "card": {"number": 4111111111111111}, "amount": "50.005", "currency": "USD"})",
        mt::Options{&logger});
    EXPECT_EQ(result.missing_fields, (std::vector<std::string>{"mti", "2", "4"}));
    EXPECT_EQ(result.output, "");
    EXPECT_EQ(result.message.find("4111"), std::string::npos);
    EXPECT_EQ(logger.lines, std::vector<std::string>{"PAN|card.number|input field has the wrong type"});
}

TEST(CardExample, RejectsAmountsThatCannotBeSent) {
    for (const char* amount : {"-1", "12345678901.00", "x", ""}) {
        const auto result = mt::transform_json(mt::generated::card_example::transform,
                                               std::string(R"({"type": "authorization", "card": {"number": "1"}, )") +
                                                   R"("currency": "USD", "amount": ")" + amount + "\"}");
        EXPECT_EQ(result.missing_fields, std::vector<std::string>{"4"}) << amount;
    }
}

TEST(OrderExample, MapsEachItemToALine) {
    const auto result = mt::transform_json(mt::generated::order_example::transform, R"({"order": {"id": "A-1",
        "currency": "EUR", "items": [{"name": "Pen", "price": 0.1, "quantity": 3}, {"price": 12.50},
                                     {"name": "A very long product name", "price": 1, "quantity": 2}]}})");
    EXPECT_EQ(result.output, R"({"reference":"A-1","lines":[{"description":"Pen","amount":0.3,"currency":"EUR"},)"
                             R"({"description":"unnamed","amount":12.5,"currency":"EUR"},)"
                             R"({"description":"A very long product ","amount":2,"currency":"EUR"}]})");
}
