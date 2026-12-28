#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace mt {

// A calendar date and time without a time zone.
struct DateTime {
    int year = 1970;
    int month = 1;
    int day = 1;
    int hour = 0;
    int minute = 0;
    int second = 0;

    static int compare(const DateTime& a, const DateTime& b);
    friend bool operator==(const DateTime& a, const DateTime& b) { return compare(a, b) == 0; }
    friend bool operator!=(const DateTime& a, const DateTime& b) { return compare(a, b) != 0; }
};

// Patterns consist of yyyy, yy, MM, dd, HH, mm and ss. The letters T and Z and all characters other than letters
// stand for themselves. yy means 2000 to 2099. Returns an empty string if the pattern is valid, or the problem.
std::string check_date_pattern(std::string_view pattern);

// The text must match the whole pattern and be a real date. Parts absent from the pattern keep their default,
// except that a pattern must contain a year, a month and a day.
std::optional<DateTime> parse_date(std::string_view text, std::string_view pattern);
std::optional<std::string> format_date(const DateTime& date, std::string_view pattern);

DateTime system_time_utc();

}  // namespace mt
