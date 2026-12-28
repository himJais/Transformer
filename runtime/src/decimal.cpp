#include "mt/decimal.h"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace mt {
namespace {

constexpr std::uint32_t kBase = 1000000000U;
constexpr std::size_t kBaseDigits = 9;

using Limbs = std::vector<std::uint32_t>;

void trim(Limbs& limbs) {
    while (!limbs.empty() && limbs.back() == 0) limbs.pop_back();
}

int compare_limbs(const Limbs& a, const Limbs& b) {
    if (a.size() != b.size()) return a.size() < b.size() ? -1 : 1;
    for (std::size_t i = a.size(); i-- > 0;) {
        if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
    }
    return 0;
}

Limbs add_limbs(const Limbs& a, const Limbs& b) {
    Limbs result;
    result.reserve(std::max(a.size(), b.size()) + 1);
    std::uint32_t carry = 0;
    for (std::size_t i = 0; i < std::max(a.size(), b.size()) || carry != 0; ++i) {
        std::uint32_t sum = carry;
        if (i < a.size()) sum += a[i];
        if (i < b.size()) sum += b[i];
        carry = sum >= kBase ? 1U : 0U;
        result.push_back(carry != 0 ? sum - kBase : sum);
    }
    return result;
}

// Requires a >= b.
Limbs subtract_limbs(const Limbs& a, const Limbs& b) {
    Limbs result = a;
    std::uint32_t borrow = 0;
    for (std::size_t i = 0; i < result.size(); ++i) {
        const std::uint32_t take = (i < b.size() ? b[i] : 0U) + borrow;
        borrow = result[i] < take ? 1U : 0U;
        result[i] = borrow != 0 ? result[i] + kBase - take : result[i] - take;
    }
    trim(result);
    return result;
}

void multiply_small(Limbs& limbs, std::uint32_t factor, std::uint32_t addend = 0) {
    std::uint64_t carry = addend;
    for (auto& limb : limbs) {
        const std::uint64_t value = std::uint64_t{limb} * factor + carry;
        limb = static_cast<std::uint32_t>(value % kBase);
        carry = value / kBase;
    }
    if (carry != 0) limbs.push_back(static_cast<std::uint32_t>(carry));
}

std::uint32_t divide_small(Limbs& limbs, std::uint32_t divisor) {
    std::uint64_t remainder = 0;
    for (std::size_t i = limbs.size(); i-- > 0;) {
        const std::uint64_t value = remainder * kBase + limbs[i];
        limbs[i] = static_cast<std::uint32_t>(value / divisor);
        remainder = value % divisor;
    }
    trim(limbs);
    return static_cast<std::uint32_t>(remainder);
}

Limbs shifted(Limbs limbs, std::size_t places) {
    if (limbs.empty()) return limbs;
    for (std::size_t i = 0; i < places % kBaseDigits; ++i) multiply_small(limbs, 10);
    limbs.insert(limbs.begin(), places / kBaseDigits, 0U);
    return limbs;
}

std::string to_digits(const Limbs& limbs) {
    std::string digits;
    for (std::size_t i = limbs.size(); i-- > 0;) {
        std::string part = std::to_string(limbs[i]);
        if (!digits.empty()) part.insert(0, kBaseDigits - part.size(), '0');
        digits += part;
    }
    return digits;
}

Limbs from_digits(std::string_view digits) {
    Limbs limbs;
    std::size_t end = digits.size();
    while (end > 0) {
        const std::size_t begin = end > kBaseDigits ? end - kBaseDigits : 0;
        std::uint32_t limb = 0;
        for (std::size_t i = begin; i < end; ++i) limb = limb * 10 + static_cast<std::uint32_t>(digits[i] - '0');
        limbs.push_back(limb);
        end = begin;
    }
    trim(limbs);
    return limbs;
}

bool is_digit(char c) { return c >= '0' && c <= '9'; }

}  // namespace

Decimal::Decimal(std::int64_t value) : negative_(value < 0) {
    std::uint64_t magnitude = static_cast<std::uint64_t>(value);
    if (negative_) magnitude = ~magnitude + 1;
    for (; magnitude != 0; magnitude /= kBase) limbs_.push_back(static_cast<std::uint32_t>(magnitude % kBase));
}

std::optional<Decimal> Decimal::make(bool negative, Limbs limbs, std::size_t scale) {
    Decimal result;
    trim(limbs);
    if (limbs.empty()) return result;
    while (scale > 0 && limbs[0] % 10 == 0) {
        divide_small(limbs, 10);
        --scale;
    }
    result.negative_ = negative;
    result.limbs_ = std::move(limbs);
    result.scale_ = scale;
    if (result.digit_count() > kMaxDigits) return std::nullopt;
    return result;
}

std::optional<Decimal> Decimal::parse(std::string_view text) {
    std::size_t pos = 0;
    const bool negative = !text.empty() && text[0] == '-';
    if (negative) ++pos;

    std::string digits;
    const std::size_t whole_begin = pos;
    while (pos < text.size() && is_digit(text[pos])) digits += text[pos++];
    if (pos == whole_begin) return std::nullopt;

    std::size_t fraction = 0;
    if (pos < text.size() && text[pos] == '.') {
        ++pos;
        while (pos < text.size() && is_digit(text[pos])) {
            digits += text[pos++];
            ++fraction;
        }
        if (fraction == 0) return std::nullopt;
    }

    bool exponent_negative = false;
    std::size_t exponent = 0;
    if (pos < text.size() && (text[pos] == 'e' || text[pos] == 'E')) {
        ++pos;
        if (pos < text.size() && (text[pos] == '+' || text[pos] == '-')) exponent_negative = text[pos++] == '-';
        const std::size_t exponent_begin = pos;
        while (pos < text.size() && is_digit(text[pos])) {
            // The cap keeps the number small enough to work with and still far outside kMaxDigits.
            exponent = std::min<std::size_t>(exponent * 10 + static_cast<std::size_t>(text[pos] - '0'), 1000000);
            ++pos;
        }
        if (pos == exponent_begin) return std::nullopt;
    }
    if (pos != text.size()) return std::nullopt;

    // Trailing zeros carry no information, so remove them before checking the limit.
    const std::size_t first = digits.find_first_not_of('0');
    if (first == std::string::npos) return Decimal();
    digits.erase(0, first);
    while (fraction > 0 && digits.back() == '0') {
        digits.pop_back();
        --fraction;
    }
    if (digits.size() > kMaxDigits + exponent) return std::nullopt;

    if (exponent_negative) {
        fraction += exponent;
    } else if (exponent >= fraction) {
        const std::size_t zeros = exponent - fraction;
        if (digits.size() + zeros > kMaxDigits) return std::nullopt;
        digits.append(zeros, '0');
        fraction = 0;
    } else {
        fraction -= exponent;
    }
    return make(negative, from_digits(digits), fraction);
}

std::string Decimal::to_string() const {
    if (is_zero()) return "0";
    std::string digits = to_digits(limbs_);
    if (scale_ > 0) {
        if (digits.size() <= scale_) digits.insert(0, scale_ + 1 - digits.size(), '0');
        digits.insert(digits.size() - scale_, 1, '.');
    }
    return negative_ ? "-" + digits : digits;
}

std::size_t Decimal::digit_count() const {
    if (is_zero()) return 1;
    std::size_t digits = (limbs_.size() - 1) * kBaseDigits;
    for (std::uint32_t top = limbs_.back(); top != 0; top /= 10) ++digits;
    return std::max(digits, scale_ + 1);
}

Decimal Decimal::negated() const {
    Decimal result = *this;
    if (!is_zero()) result.negative_ = !negative_;
    return result;
}

std::optional<Decimal> Decimal::add(const Decimal& a, const Decimal& b) {
    const std::size_t scale = std::max(a.scale_, b.scale_);
    const Limbs left = shifted(a.limbs_, scale - a.scale_);
    const Limbs right = shifted(b.limbs_, scale - b.scale_);
    if (a.negative_ == b.negative_) return make(a.negative_, add_limbs(left, right), scale);
    if (compare_limbs(left, right) >= 0) return make(a.negative_, subtract_limbs(left, right), scale);
    return make(b.negative_, subtract_limbs(right, left), scale);
}

std::optional<Decimal> Decimal::subtract(const Decimal& a, const Decimal& b) { return add(a, b.negated()); }

std::optional<Decimal> Decimal::multiply(const Decimal& a, const Decimal& b) {
    if (a.is_zero() || b.is_zero()) return Decimal();
    Limbs product(a.limbs_.size() + b.limbs_.size(), 0U);
    for (std::size_t i = 0; i < a.limbs_.size(); ++i) {
        std::uint64_t carry = 0;
        for (std::size_t j = 0; j < b.limbs_.size(); ++j) {
            const std::uint64_t value = std::uint64_t{a.limbs_[i]} * b.limbs_[j] + product[i + j] + carry;
            product[i + j] = static_cast<std::uint32_t>(value % kBase);
            carry = value / kBase;
        }
        product[i + b.limbs_.size()] = static_cast<std::uint32_t>(carry);
    }
    return make(a.negative_ != b.negative_, std::move(product), a.scale_ + b.scale_);
}

std::optional<Decimal> Decimal::divide(const Decimal& a, const Decimal& b) {
    if (b.is_zero()) return std::nullopt;
    if (a.is_zero()) return Decimal();

    // Extend the numerator so that the quotient has at least one digit more than we keep.
    std::string numerator = to_digits(a.limbs_);
    const std::size_t wanted = to_digits(b.limbs_).size() + kDivisionDigits + 1;
    const std::size_t extension = wanted > numerator.size() ? wanted - numerator.size() : 0;
    numerator.append(extension, '0');

    std::string quotient;
    Limbs remainder;
    for (const char digit : numerator) {
        multiply_small(remainder, 10, static_cast<std::uint32_t>(digit - '0'));
        char count = '0';
        while (compare_limbs(remainder, b.limbs_) >= 0) {
            remainder = subtract_limbs(remainder, b.limbs_);
            ++count;
        }
        if (!quotient.empty() || count != '0') quotient += count;
    }

    // Exact value: quotient * 10^-(a.scale + extension - b.scale). The first dropped digit alone decides
    // rounding half away from zero, so the division remainder is not needed.
    const std::size_t dropped = quotient.size() - kDivisionDigits;
    const bool round_up = quotient[kDivisionDigits] >= '5';
    Limbs limbs = from_digits(std::string_view(quotient).substr(0, kDivisionDigits));
    if (round_up) limbs = add_limbs(limbs, Limbs{1U});

    const std::size_t scale = a.scale_ + extension;
    const std::size_t shift = b.scale_ + dropped;
    const bool negative = a.negative_ != b.negative_;
    if (scale >= shift) return make(negative, std::move(limbs), scale - shift);
    return make(negative, shifted(std::move(limbs), shift - scale), 0);
}

std::optional<Decimal> Decimal::shift(const Decimal& value, std::int64_t places) {
    if (value.is_zero()) return value;
    const auto limit = static_cast<std::int64_t>(2 * kMaxDigits);
    if (places > limit || places < -limit) return std::nullopt;
    if (places < 0) return make(value.negative_, value.limbs_, value.scale_ + static_cast<std::size_t>(-places));
    const auto up = static_cast<std::size_t>(places);
    if (up <= value.scale_) return make(value.negative_, value.limbs_, value.scale_ - up);
    return make(value.negative_, shifted(value.limbs_, up - value.scale_), 0);
}

Decimal Decimal::round(const Decimal& value, std::size_t places) {
    if (value.scale_ <= places) return value;
    std::string digits = to_digits(value.limbs_);
    const std::size_t dropped = value.scale_ - places;
    if (digits.size() < dropped) return Decimal();
    const bool round_up = digits[digits.size() - dropped] >= '5';
    digits.resize(digits.size() - dropped);
    Limbs limbs = from_digits(digits);
    if (round_up) limbs = add_limbs(limbs, Limbs{1U});
    // At least one digit was dropped, so the result cannot exceed the limit.
    return *make(value.negative_, std::move(limbs), places);
}

std::optional<std::int64_t> Decimal::to_integer() const {
    if (scale_ > 0 || limbs_.size() > 2) return std::nullopt;  // up to 18 digits always fit
    std::int64_t result = 0;
    for (std::size_t i = limbs_.size(); i-- > 0;) result = result * kBase + limbs_[i];
    return negative_ ? -result : result;
}

int Decimal::compare(const Decimal& a, const Decimal& b) {
    if (a.negative_ != b.negative_) return a.negative_ ? -1 : 1;
    const std::size_t scale = std::max(a.scale_, b.scale_);
    const int magnitude = a.scale_ == b.scale_ ? compare_limbs(a.limbs_, b.limbs_)
                                               : compare_limbs(shifted(a.limbs_, scale - a.scale_),
                                                               shifted(b.limbs_, scale - b.scale_));
    return a.negative_ ? -magnitude : magnitude;
}

Decimal decimal_literal(std::string_view text) {
    auto value = Decimal::parse(text);
    if (!value) throw std::invalid_argument("invalid decimal literal");
    return *std::move(value);
}

}  // namespace mt
