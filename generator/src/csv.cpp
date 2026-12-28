#include "csv.h"

#include <utility>

namespace mt::gen {

bool parse_csv(std::string_view text, std::vector<CsvRow>& rows, std::string& problem, std::size_t& problem_line) {
    if (text.substr(0, 3) == "\xEF\xBB\xBF") text.remove_prefix(3);

    std::size_t line = 1;
    std::size_t pos = 0;
    const auto at_line_end = [&] {
        return pos >= text.size() || text[pos] == '\n' || (text[pos] == '\r' && text.substr(pos, 2) == "\r\n");
    };

    while (pos < text.size()) {
        CsvRow row;
        row.line = line;
        bool quoted_cell = false;
        while (true) {
            std::string cell;
            if (pos < text.size() && text[pos] == '"') {
                quoted_cell = true;
                const std::size_t opened = line;
                ++pos;
                while (true) {
                    if (pos >= text.size()) {
                        problem = "quoted cell is never closed";
                        problem_line = opened;
                        return false;
                    }
                    if (text[pos] == '"') {
                        if (text.substr(pos, 2) != "\"\"") break;
                        ++pos;
                    }
                    if (text[pos] == '\n') ++line;
                    cell += text[pos++];
                }
                ++pos;
                if (!at_line_end() && text[pos] != ',') {
                    problem = "unexpected text after a quoted cell";
                    problem_line = line;
                    return false;
                }
            } else {
                while (!at_line_end() && text[pos] != ',') {
                    if (text[pos] == '"') {
                        problem = "a cell that contains a double quote must be quoted";
                        problem_line = line;
                        return false;
                    }
                    cell += text[pos++];
                }
            }
            row.cells.push_back(std::move(cell));
            if (at_line_end()) break;
            ++pos;  // comma
        }
        if (pos < text.size()) {
            pos += text[pos] == '\r' ? 2 : 1;
            ++line;
        }
        const bool blank = row.cells.size() == 1 && row.cells[0].empty() && !quoted_cell;
        if (!blank) rows.push_back(std::move(row));
    }
    return true;
}

}  // namespace mt::gen
