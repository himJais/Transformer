#include "mt/decimal.h"

#include <gtest/gtest.h>

#include <limits>
#include <stdexcept>

using mt::Decimal;

namespace {

Decimal d(const std::string& text) { return mt::decimal_literal(text); }

std::string text(const std::optional<Decimal>& value) { return value ? value->to_string() : "none"; }

}  // namespace

TEST(Decimal, ParsesAndPrints) {
    EXPECT_EQ(d("50.00").to_string(), "50");
    EXPECT_EQ(d("-0.050").to_string(), "-0.05");
    EXPECT_EQ(d("-0").to_string(), "0");
    EXPECT_EQ(d("007").to_string(), "7");
    EXPECT_EQ(d("1.25e3").to_string(), "1250");
    EXPECT_EQ(d("125E-4").to_string(), "0.0125");
    EXPECT_EQ(d("1000000000").to_string(), "1000000000");
    EXPECT_EQ(d("123456789012345678901234567890.123456789").to_string(), "123456789012345678901234567890.123456789");
}

TEST(Decimal, RejectsOtherText) {
    for (const char* bad : {"", "-", "+1", ".5", "5.", "1e", "1e+", "abc", "1 ", " 1", "1.2.3", "0x10", "NaN"}) {
        EXPECT_FALSE(Decimal::parse(bad)) << bad;
    }
}

TEST(Decimal, LimitsDigits) {
    EXPECT_TRUE(Decimal::parse("1e199"));
    EXPECT_FALSE(Decimal::parse("1e200"));
    EXPECT_TRUE(Decimal::parse("1e-199"));
    EXPECT_FALSE(Decimal::parse("1e-200"));
    EXPECT_FALSE(Decimal::parse("1e99999999999999999999999"));
    EXPECT_FALSE(Decimal::parse("1e-99999999999999999999999"));
    EXPECT_EQ(text(Decimal::parse("0e99999999999999999999999")), "0");
    EXPECT_EQ(text(Decimal::multiply(d("1e150"), d("1e150"))), "none");
    EXPECT_EQ(text(Decimal::add(d("1e199"), d("9e199"))), "none");
}

TEST(Decimal, ConvertsIntegers) {
    EXPECT_EQ(Decimal(std::numeric_limits<std::int64_t>::min()).to_string(), "-9223372036854775808");
    EXPECT_EQ(Decimal(0).to_string(), "0");
}

TEST(Decimal, AddsExactly) {
    EXPECT_EQ(text(Decimal::add(d("0.1"), d("0.2"))), "0.3");
    EXPECT_EQ(text(Decimal::add(d("999999999999999999"), d("1"))), "1000000000000000000");
    EXPECT_EQ(text(Decimal::subtract(d("1"), d("0.999999999999999999999"))), "0.000000000000000000001");
    EXPECT_EQ(text(Decimal::subtract(d("5"), d("7.5"))), "-2.5");
    EXPECT_EQ(text(Decimal::add(d("-1.5"), d("1.5"))), "0");
}

TEST(Decimal, MultipliesExactly) {
    EXPECT_EQ(text(Decimal::multiply(d("123456789.123456789"), d("-987654321.987654321"))),
              "-121932631356500531.347203169112635269");
    EXPECT_EQ(text(Decimal::multiply(d("0"), d("-5"))), "0");
}

TEST(Decimal, DividesToThirtyFourDigits) {
    EXPECT_EQ(text(Decimal::divide(d("1"), d("8"))), "0.125");
    EXPECT_EQ(text(Decimal::divide(d("7500"), d("0.5"))), "15000");
    EXPECT_EQ(text(Decimal::divide(d("1"), d("3"))), "0.3333333333333333333333333333333333");
    EXPECT_EQ(text(Decimal::divide(d("-2"), d("3"))), "-0.6666666666666666666666666666666667");
    EXPECT_EQ(text(Decimal::divide(d("1e50"), d("7e-3"))), "14285714285714285714285714285714290000000000000000000");
    EXPECT_EQ(text(Decimal::divide(d("9999999999999999999999999999999999.5"), d("1"))),
              "10000000000000000000000000000000000");
    EXPECT_EQ(text(Decimal::divide(d("1"), d("0"))), "none");
}

TEST(Decimal, Compares) {
    EXPECT_LT(Decimal::compare(d("-2"), d("1")), 0);
    EXPECT_LT(Decimal::compare(d("-2"), d("-1.999")), 0);
    EXPECT_GT(Decimal::compare(d("10"), d("9.99999999999999999999")), 0);
    EXPECT_EQ(d("1.0"), d("1"));
    EXPECT_LT(Decimal::compare(d("0"), d("0.0000000001")), 0);
}

TEST(Decimal, CountsDigitsInPlainNotation) {
    EXPECT_EQ(d("0").digit_count(), 1U);
    EXPECT_EQ(d("-0.05").digit_count(), 3U);
    EXPECT_EQ(d("1234567890.5").digit_count(), 11U);
}

TEST(Decimal, Rounds) {
    const auto round = [](const char* value, std::size_t places) { return Decimal::round(d(value), places).to_string(); };
    EXPECT_EQ(round("2.5", 0), "3");
    EXPECT_EQ(round("-2.5", 0), "-3");
    EXPECT_EQ(round("2.4999", 0), "2");
    EXPECT_EQ(round("0.05", 1), "0.1");
    EXPECT_EQ(round("-0.04", 1), "0");
    EXPECT_EQ(round("0.05", 0), "0");
    EXPECT_EQ(round("999.995", 2), "1000");
    EXPECT_EQ(round("1.5", 5), "1.5");
}

TEST(Decimal, Shifts) {
    EXPECT_EQ(text(Decimal::shift(d("12.345"), 2)), "1234.5");
    EXPECT_EQ(text(Decimal::shift(d("50"), 2)), "5000");
    EXPECT_EQ(text(Decimal::shift(d("-5"), -3)), "-0.005");
    EXPECT_EQ(text(Decimal::shift(d("1"), 200)), "none");
    EXPECT_EQ(text(Decimal::shift(d("1"), 99999999999)), "none");
}

TEST(Decimal, ConvertsToInteger) {
    EXPECT_EQ(d("-123456789012").to_integer(), -123456789012);
    EXPECT_EQ(d("0").to_integer(), 0);
    EXPECT_FALSE(d("1.5").to_integer());
    EXPECT_FALSE(d("1e30").to_integer());
}

TEST(Decimal, LiteralThrowsOnBadText) { EXPECT_THROW(mt::decimal_literal("x"), std::invalid_argument); }
