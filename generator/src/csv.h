#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace mt::gen {

struct CsvRow {
    std::size_t line = 0;  // line in the file where the row starts, from 1
    std::vector<std::string> cells;
};

// Reads RFC 4180 CSV. Skips blank lines and a byte order mark. Returns false with a problem and its line.
bool parse_csv(std::string_view text, std::vector<CsvRow>& rows, std::string& problem, std::size_t& problem_line);

}  // namespace mt::gen
