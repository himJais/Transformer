#include "lookup.h"

#include <algorithm>
#include <set>
#include <utility>

#include "csv.h"
#include "mt/json.h"

namespace mt::gen {
namespace {

using Kind = JsonNode::Kind;

Lookup load_csv(const SourceFile& file, std::vector<std::string>& errors) {
    Lookup lookup;
    const auto report = [&](std::size_t row, const std::string& problem) {
        errors.push_back(file.name + ": row " + std::to_string(row) + ": " + problem);
    };
    std::vector<CsvRow> rows;
    std::string problem;
    std::size_t line = 0;
    if (!parse_csv(file.text, rows, problem, line)) {
        report(line, problem);
        return lookup;
    }
    if (rows.empty() || rows[0].cells.size() < 2) {
        report(1, "a lookup table needs a header with a key column and at least one value column");
        return lookup;
    }
    lookup.columns.assign(rows[0].cells.begin() + 1, rows[0].cells.end());
    std::set<std::string> names;
    for (const std::string& column : lookup.columns) {
        if (column.empty()) report(rows[0].line, "a value column has no name");
        else if (!names.insert(column).second) report(rows[0].line, "column \"" + column + "\" is repeated");
    }
    for (std::size_t i = 1; i < rows.size(); ++i) {
        std::vector<std::string>& cells = rows[i].cells;
        if (cells.size() != rows[0].cells.size()) {
            report(rows[i].line, "expected " + std::to_string(rows[0].cells.size()) + " columns but found " +
                                     std::to_string(cells.size()));
            continue;
        }
        const std::string key = cells[0];
        if (!lookup.rows.emplace(key, std::vector<std::string>(cells.begin() + 1, cells.end())).second) {
            report(rows[i].line, "key \"" + key + "\" is repeated");
        }
    }
    return lookup;
}

bool to_cell(const JsonNode& node, std::string& cell) {
    if (node.kind == Kind::text) cell = node.text;
    else if (node.kind == Kind::number) cell = node.number.to_string();
    else return false;
    return true;
}

Lookup load_json(const SourceFile& file, std::vector<std::string>& errors) {
    Lookup lookup;
    const auto report = [&](const std::string& problem) { errors.push_back(file.name + ": " + problem); };
    JsonNode root;
    std::string problem;
    if (!parse_json(file.text, root, problem)) {
        report(problem);
        return lookup;
    }
    if (root.kind != Kind::object || root.members.empty()) {
        report("a lookup table must be an object with at least one key");
        return lookup;
    }
    // The first entry decides between {"key": value} and {"key": {"column": value}}.
    const JsonNode& first = root.members[0].second;
    if (first.kind == Kind::object) {
        for (const auto& member : first.members) lookup.columns.push_back(member.first);
    } else {
        lookup.columns.emplace_back();
    }
    for (const auto& entry : root.members) {
        const std::string where = "key \"" + entry.first + "\": ";
        std::vector<std::string> cells(lookup.columns.size());
        bool ok = true;
        if (first.kind != Kind::object) {
            ok = to_cell(entry.second, cells[0]);
        } else {
            ok = entry.second.kind == Kind::object && entry.second.members.size() == cells.size() && !cells.empty();
            for (std::size_t i = 0; ok && i < cells.size(); ++i) {
                const JsonNode* cell = entry.second.find(lookup.columns[i]);
                ok = cell != nullptr && to_cell(*cell, cells[i]);
            }
        }
        if (!ok) report(where + "values must be text or numbers, with the same columns for every key");
        else if (!lookup.rows.emplace(entry.first, std::move(cells)).second) report(where + "is repeated");
    }
    return lookup;
}

}  // namespace

Lookup load_lookup(const SourceFile& file, std::vector<std::string>& errors) {
    const std::string extension = ".json";
    const bool is_json = file.name.size() >= extension.size() &&
                         std::equal(extension.rbegin(), extension.rend(), file.name.rbegin());
    return is_json ? load_json(file, errors) : load_csv(file, errors);
}

}  // namespace mt::gen
