#include "csv.h"

#include <gtest/gtest.h>

using mt::gen::CsvRow;
using Cells = std::vector<std::string>;

TEST(Csv, ReadsQuotesLineEndingsAndRowNumbers) {
    std::vector<CsvRow> rows;
    std::string problem;
    std::size_t line = 0;
    ASSERT_TRUE(mt::gen::parse_csv("\xEF\xBB\xBF" "a,b\r\n\n\"x,\"\"y\"\"\nz\",\nlast,", rows, problem, line));
    ASSERT_EQ(rows.size(), 3U);
    EXPECT_EQ(rows[0].cells, (Cells{"a", "b"}));
    EXPECT_EQ(rows[1].cells, (Cells{"x,\"y\"\nz", ""}));
    EXPECT_EQ(rows[1].line, 3U);
    EXPECT_EQ(rows[2].cells, (Cells{"last", ""}));
    EXPECT_EQ(rows[2].line, 5U);
}

TEST(Csv, ReportsBrokenQuotes) {
    std::vector<CsvRow> rows;
    std::string problem;
    std::size_t line = 0;
    EXPECT_FALSE(mt::gen::parse_csv("a\n\"b\nc", rows, problem, line));
    EXPECT_EQ(line, 2U);
    EXPECT_FALSE(mt::gen::parse_csv("\"a\"b", rows, problem, line));
    EXPECT_FALSE(mt::gen::parse_csv("a\"b", rows, problem, line));
}
