#include "expression.h"

#include <gtest/gtest.h>

using namespace mt::gen;

namespace {

std::string show(const Node& node) {
    static const char* const names[] = {"num", "text", "bool", "field", "call", "neg", "not", "and", "or", "=",
                                        "!=",  "<",    "<=",   ">",     ">=",   "+",   "-",   "*",   "/"};
    std::string out;
    if (node.kind == NodeKind::field) {
        for (const auto& step : node.path) out += (out.empty() ? "" : ".") + step.name + (step.is_list ? "[]" : "");
        return out;
    }
    if (node.kind == NodeKind::text) return "'" + node.text + "'";
    if (node.kind == NodeKind::number || node.kind == NodeKind::boolean) return node.text;
    out = "(" + (node.kind == NodeKind::call ? node.text : names[static_cast<int>(node.kind)]);
    for (const auto& child : node.children) out += " " + show(*child);
    return out + ")";
}

std::string parse(const std::string& text) { return show(*parse_expression(text)); }

std::string error(const std::string& text) {
    try {
        parse_expression(text);
    } catch (const SyntaxError& e) {
        return e.what();
    }
    return "no error";
}

}  // namespace

TEST(Expression, FollowsPrecedence) {
    EXPECT_EQ(parse("a + b * c - d / -e"), "(- (+ a (* b c)) (/ d (neg e)))");
    EXPECT_EQ(parse("NOT a = 1 OR b AND c"), "(or (not (= a 1)) (and b c))");
    EXPECT_EQ(parse("(a OR b) and TRUE"), "(and (or a b) true)");
    EXPECT_EQ(parse("a - b - c"), "(- (- a b) c)");
    EXPECT_EQ(parse("a+1 >= b*2.50"), "(>= (+ a 1) (* b 2.50))");
}

TEST(Expression, ReadsPathsTextAndCalls) {
    EXPECT_EQ(parse("order.items[].`unit-price`"), "order.items[].unit-price");
    EXPECT_EQ(parse("`AND`.`2`.`a``b`"), "AND.2.a`b");
    EXPECT_EQ(parse("f(a, 'it''s', g())"), "(f a 'it's' (g))");
}

TEST(Expression, ReportsSyntaxErrorsWithPosition) {
    EXPECT_EQ(error("a +"), "the expression ends too early (at character 4)");
    EXPECT_EQ(error("a b"), "unexpected \"b\" (at character 3)");
    EXPECT_EQ(error("a < b < c"), "comparisons cannot be chained; join them with AND (at character 7)");
    EXPECT_EQ(error("(a"), "expected \")\" to close the one opened at character 1 (at character 3)");
    EXPECT_EQ(error("'abc"), "text is never closed (at character 1)");
    EXPECT_EQ(error("a; b"), "unexpected character (at character 2)");
    EXPECT_EQ(error("1."), "a number needs a digit after its decimal point (at character 1)");
    EXPECT_NE(error("2abc"), "no error");
    EXPECT_NE(error("a.2"), "no error");
    EXPECT_NE(error("AND a"), "no error");
    EXPECT_NE(error("``"), "no error");
    EXPECT_NE(error(std::string(100000, '(')), "no error");
    EXPECT_NE(error(std::string(100000, '-')), "no error");
}

TEST(Path, AllowsPlainNamesWithoutQuotes) {
    EXPECT_EQ(parse_path("2")[0].name, "2");
    const auto path = parse_path("lines[].`a.b`.unit-price");
    ASSERT_EQ(path.size(), 3U);
    EXPECT_TRUE(path[0].is_list);
    EXPECT_EQ(path[1].name, "a.b");
    EXPECT_EQ(path[2].name, "unit-price");
    for (const char* bad : {"", ".a", "a.", "a..b", "a[", "a[0]", "`a", "a b ", "a`b"}) {
        EXPECT_THROW(parse_path(bad), SyntaxError) << bad;
    }
}
