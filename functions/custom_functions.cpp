// Your own rule functions. Write the function, then add one line to register_custom_functions.
// The README explains the steps with shift_decimal as the example.
#include "mt/functions.h"

namespace {

// Moves the decimal point: shift_decimal(12.34, 2) is 1234 and shift_decimal(5, -2) is 0.05.
std::optional<mt::Decimal> shift_decimal(const mt::Decimal& value, const mt::Decimal& places) {
    const auto count = places.to_integer();
    if (!count) return std::nullopt;  // not a whole number: the rule does not match
    return mt::Decimal::shift(value, *count);
}

}  // namespace

void mt::register_custom_functions(FunctionRegistry& registry) {
    registry.add("shift_decimal", shift_decimal);
}
