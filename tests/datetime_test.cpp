#include "mt/datetime.h"

#include <gtest/gtest.h>

#include <ctime>

using namespace mt;

namespace {

std::string convert(const char* text, const char* from, const char* to) {
    const auto date = parse_date(text, from);
    return date ? format_date(*date, to).value_or("bad pattern") : "none";
}

}  // namespace

TEST(DateTime, ParsesAndFormats) {
    EXPECT_EQ(convert("2026-12-27", "yyyy-MM-dd", "ddMMyy"), "271226");
    EXPECT_EQ(convert("20240229T235959", "yyyyMMddTHHmmss", "yyyy-MM-dd HH:mm:ss"), "2024-02-29 23:59:59");
    EXPECT_EQ(convert("310199", "ddMMyy", "yyyy/MM/dd"), "2099/01/31");
}

TEST(DateTime, RejectsTextThatIsNotARealDate) {
    for (const char* bad : {"2023-02-29", "1900-02-29", "2026-13-01", "2026-00-01", "2026-01-00", "2026-04-31", "26-01-01",
                            "2026-1-01", "2026-01-01 ", "2026/01/01", "2026-01", "", "+026-01-01"}) {
        EXPECT_EQ(convert(bad, "yyyy-MM-dd", "dd"), "none") << bad;
    }
    EXPECT_FALSE(parse_date("24:00 2026-01-01", "HH:mm yyyy-MM-dd"));
    EXPECT_FALSE(parse_date("1231", "MMdd"));  // no year
}

TEST(DateTime, ChecksPatterns) {
    EXPECT_EQ(check_date_pattern("yyyy-MM-ddTHH:mm:ssZ"), "");
    for (const char* bad : {"", "YYYY", "yyyy-MMM", "d"}) EXPECT_NE(check_date_pattern(bad), "") << bad;
}

TEST(DateTime, SystemTimeIsUtc) {
    const std::time_t before = std::time(nullptr);
    const DateTime now = system_time_utc();
    const std::time_t after = std::time(nullptr);
    const std::string text = *format_date(now, "yyyy-MM-ddTHH:mm:ss");
    const auto show = [](std::time_t time) {
        char buffer[32];
        std::tm parts{};
#ifdef _WIN32
        gmtime_s(&parts, &time);
#else
        gmtime_r(&time, &parts);
#endif
        std::strftime(buffer, sizeof buffer, "%Y-%m-%dT%H:%M:%S", &parts);
        return std::string(buffer);
    };
    EXPECT_GE(text, show(before));
    EXPECT_LE(text, show(after));
}
