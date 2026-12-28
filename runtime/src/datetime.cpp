#include "mt/datetime.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <tuple>

namespace mt {
namespace {

struct Part {
    std::string_view name;
    int DateTime::*member;
};

constexpr Part kParts[] = {
    {"yyyy", &DateTime::year}, {"yy", &DateTime::year},     {"MM", &DateTime::month},  {"dd", &DateTime::day},
    {"HH", &DateTime::hour},   {"mm", &DateTime::minute}, {"ss", &DateTime::second},
};

bool is_letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

// The part at the start of the pattern, or null.
const Part* part_at(std::string_view pattern) {
    for (const Part& part : kParts) {
        if (pattern.substr(0, part.name.size()) == part.name) return &part;
    }
    return nullptr;
}

bool is_real(const DateTime& date) {
    if (date.month < 1 || date.month > 12 || date.hour > 23 || date.minute > 59 || date.second > 59) return false;
    static constexpr int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    const bool leap = (date.year % 4 == 0 && date.year % 100 != 0) || date.year % 400 == 0;
    const int last = days[date.month - 1] + (date.month == 2 && leap ? 1 : 0);
    return date.day >= 1 && date.day <= last;
}

}  // namespace

int DateTime::compare(const DateTime& a, const DateTime& b) {
    const auto left = std::tie(a.year, a.month, a.day, a.hour, a.minute, a.second);
    const auto right = std::tie(b.year, b.month, b.day, b.hour, b.minute, b.second);
    return left < right ? -1 : (right < left ? 1 : 0);
}

std::string check_date_pattern(std::string_view pattern) {
    if (pattern.empty()) return "the date pattern is empty";
    while (!pattern.empty()) {
        if (const Part* part = part_at(pattern)) {
            pattern.remove_prefix(part->name.size());
        } else if (is_letter(pattern[0]) && pattern[0] != 'T' && pattern[0] != 'Z') {
            return "the date pattern may only use yyyy, yy, MM, dd, HH, mm, ss, T and Z as letters";
        } else {
            pattern.remove_prefix(1);
        }
    }
    return "";
}

std::optional<DateTime> parse_date(std::string_view text, std::string_view pattern) {
    if (!check_date_pattern(pattern).empty()) return std::nullopt;
    DateTime date;
    bool has_year = false;
    bool has_month = false;
    bool has_day = false;
    while (!pattern.empty()) {
        const Part* part = part_at(pattern);
        const std::size_t length = part != nullptr ? part->name.size() : 1;
        if (text.size() < length) return std::nullopt;
        if (part == nullptr) {
            if (text[0] != pattern[0]) return std::nullopt;
        } else {
            int value = part->name == "yy" ? 20 : 0;
            for (const char c : text.substr(0, length)) {
                if (c < '0' || c > '9') return std::nullopt;
                value = value * 10 + (c - '0');
            }
            date.*(part->member) = value;
            has_year = has_year || part->member == &DateTime::year;
            has_month = has_month || part->member == &DateTime::month;
            has_day = has_day || part->member == &DateTime::day;
        }
        text.remove_prefix(length);
        pattern.remove_prefix(length);
    }
    if (!text.empty() || !has_year || !has_month || !has_day || !is_real(date)) return std::nullopt;
    return date;
}

std::optional<std::string> format_date(const DateTime& date, std::string_view pattern) {
    if (!check_date_pattern(pattern).empty()) return std::nullopt;
    std::string out;
    while (!pattern.empty()) {
        const Part* part = part_at(pattern);
        if (part == nullptr) {
            out += pattern[0];
            pattern.remove_prefix(1);
            continue;
        }
        const std::size_t length = part->name.size();
        std::string digits = std::to_string(date.*(part->member));
        if (digits.size() < length) digits.insert(0, length - digits.size(), '0');
        out += digits.substr(digits.size() - length);
        pattern.remove_prefix(length);
    }
    return out;
}

DateTime system_time_utc() {
    const auto since_epoch = std::chrono::system_clock::now().time_since_epoch();
    const std::int64_t seconds = std::chrono::duration_cast<std::chrono::seconds>(since_epoch).count();
    std::int64_t days = seconds / 86400;
    const auto rest = static_cast<int>(seconds % 86400);

    DateTime date;
    const auto days_in_year = [](int year) {
        return (year % 4 == 0 && year % 100 != 0) || year % 400 == 0 ? 366 : 365;
    };
    for (; days >= days_in_year(date.year); ++date.year) days -= days_in_year(date.year);
    date.day = static_cast<int>(days) + 1;
    // Move whole months from the day to the month until the date is real.
    while (!is_real(date)) {
        DateTime last = date;
        for (last.day = 31; !is_real(last);) --last.day;
        date.day -= last.day;
        ++date.month;
    }
    date.hour = rest / 3600;
    date.minute = rest / 60 % 60;
    date.second = rest % 60;
    return date;
}

}  // namespace mt
