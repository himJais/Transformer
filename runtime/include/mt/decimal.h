#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mt {

// Exact decimal number: coefficient / 10^scale. Never uses floating point.
// Values are normalized (no trailing zeros after the decimal point), so equal numbers are identical.
class Decimal {
public:
    // Limit on digits before and after the decimal point together. Operations beyond it return no value.
    static constexpr std::size_t kMaxDigits = 200;
    static constexpr std::size_t kDivisionDigits = 34;

    Decimal() = default;
    explicit Decimal(std::int64_t value);

    // Accepts JSON number syntax, plus leading zeros. Returns no value for other text.
    static std::optional<Decimal> parse(std::string_view text);

    // Plain notation without an exponent, for example "-0.05".
    std::string to_string() const;

    // Digits in plain notation, without the sign and decimal point ("0.05" has 3).
    std::size_t digit_count() const;

    bool is_zero() const { return limbs_.empty(); }
    bool is_negative() const { return negative_; }
    Decimal negated() const;

    static std::optional<Decimal> add(const Decimal& a, const Decimal& b);
    static std::optional<Decimal> subtract(const Decimal& a, const Decimal& b);
    static std::optional<Decimal> multiply(const Decimal& a, const Decimal& b);
    // At most kDivisionDigits significant digits, rounded half away from zero. No value if b is zero.
    static std::optional<Decimal> divide(const Decimal& a, const Decimal& b);

    // Multiplies by 10^places, exactly. `places` may be negative.
    static std::optional<Decimal> shift(const Decimal& value, std::int64_t places);
    // Rounds half away from zero to the given number of decimal places.
    static Decimal round(const Decimal& value, std::size_t places);

    // The value as a whole number, or no value if it has decimals or does not fit.
    std::optional<std::int64_t> to_integer() const;

    // Negative, zero or positive, like std::string::compare.
    static int compare(const Decimal& a, const Decimal& b);

    friend bool operator==(const Decimal& a, const Decimal& b) { return compare(a, b) == 0; }
    friend bool operator!=(const Decimal& a, const Decimal& b) { return compare(a, b) != 0; }

private:
    using Limbs = std::vector<std::uint32_t>;  // base 10^9, least significant first, no leading zeros

    static std::optional<Decimal> make(bool negative, Limbs limbs, std::size_t scale);

    bool negative_ = false;
    Limbs limbs_;
    std::size_t scale_ = 0;
};

// For numbers that were already validated, such as those in generated code. Throws std::invalid_argument.
Decimal decimal_literal(std::string_view text);

}  // namespace mt
