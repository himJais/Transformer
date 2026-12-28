// The generic example from examples/generic, from configuration to output.
#include <gtest/gtest.h>

#include "collecting_logger.h"
#include "generic_example.h"
#include "generic_mandatory.h"
#include "mt/json.h"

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
