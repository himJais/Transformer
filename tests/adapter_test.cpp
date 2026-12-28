// Runs the example transformations through an adapter that has nothing to do with JSON: messages are flat maps from
// paths such as "order.items[0].price" to values. The generated code is the same as in example_test.cpp.
#include <gtest/gtest.h>

#include <map>

#include "card_example.h"
#include "generic_example.h"
#include "order_example.h"

namespace {

struct FlatMessage {
    std::map<std::string, mt::Value> values;
    std::map<std::string, std::size_t> lists;  // sizes by path
};

// "lines[]" with no index for the list itself becomes "lines".
std::string list_path(const mt::ListInfo& list, const mt::Position& parent) {
    std::string path = mt::format_path(list.steps, parent);
    return path.substr(0, path.size() - 2);
}

class FlatReader : public mt::Reader {
public:
    explicit FlatReader(const FlatMessage& message) : message_(message) {}

    mt::ReadStatus read(const mt::FieldInfo& field, const mt::Position& position, mt::Value& out) const override {
        const auto entry = message_.values.find(mt::format_path(field.steps, position));
        if (entry == message_.values.end()) return mt::ReadStatus::missing;
        if (mt::type_of(entry->second) != field.type) return mt::ReadStatus::wrong_type;
        out = entry->second;
        return mt::ReadStatus::ok;
    }

    mt::ReadStatus list_size(const mt::ListInfo& list, const mt::Position& parent, std::size_t& out) const override {
        const auto entry = message_.lists.find(list_path(list, parent));
        if (entry == message_.lists.end()) return mt::ReadStatus::missing;
        out = entry->second;
        return mt::ReadStatus::ok;
    }

private:
    const FlatMessage& message_;
};

class FlatWriter : public mt::Writer {
public:
    void write_list(const mt::ListInfo& list, const mt::Position& parent, std::size_t size) override {
        message.lists[list_path(list, parent)] = size;
    }
    void write(const mt::FieldInfo& field, const mt::Position& position, const mt::Value& value) override {
        message.values[mt::format_path(field.steps, position)] = value;
    }
    FlatMessage message;
};

mt::Value text(const char* value) { return std::string(value); }
mt::Value number(const char* value) { return mt::decimal_literal(value); }

FlatMessage run(mt::TransformFunction transform, const FlatMessage& input) {
    FlatWriter writer;
    const mt::Result result = transform(FlatReader(input), writer, {});
    EXPECT_TRUE(result) << result.message;
    return writer.message;
}

using Values = std::map<std::string, mt::Value>;
using Lists = std::map<std::string, std::size_t>;

}  // namespace

TEST(SecondAdapter, RunsTheGenericExample) {
    EXPECT_EQ(run(mt::generated::generic_example::transform, {{{"field1", number("50")}, {"field2", number("3")}}, {}})
                  .values,
              (Values{{"field4", number("2000")}}));
}

TEST(SecondAdapter, RunsTheCardExample) {
    const FlatMessage input{{{"type", text("authorization")},
                             {"card.number", text("4111111111111111")},
                             {"amount", text("50.00")},
                             {"currency", text("USD")}},
                            {}};
    EXPECT_EQ(run(mt::generated::card_example::transform, input).values,
              (Values{{"mti", text("0100")}, {"2", text("4111111111111111")}, {"4", text("000000005000")},
                      {"49", text("840")}}));
}

TEST(SecondAdapter, RunsTheOrderExample) {
    const FlatMessage input{{{"order.id", text("A-1")},
                             {"order.items[0].price", number("0.1")},
                             {"order.items[0].quantity", number("3")},
                             {"order.items[1].price", number("2")}},
                            {{"order.items", 2}}};
    const FlatMessage output = run(mt::generated::order_example::transform, input);
    EXPECT_EQ(output.lists, (Lists{{"lines", 2}}));
    EXPECT_EQ(output.values, (Values{{"reference", text("A-1")},
                                     {"lines[0].amount", number("0.3")},
                                     {"lines[0].description", text("unnamed")},
                                     {"lines[1].amount", number("2")},
                                     {"lines[1].description", text("unnamed")}}));
}
