#pragma once

#include <map>
#include <string>
#include <vector>

#include "generator.h"

namespace mt::gen {

struct Lookup {
    std::vector<std::string> columns;                      // value columns; a single unnamed one for simple JSON
    std::map<std::string, std::vector<std::string>> rows;  // by key, one value for each column
};

// Reads CSV (first column is the key) or, if the file name ends in .json, JSON.
Lookup load_lookup(const SourceFile& file, std::vector<std::string>& errors);

}  // namespace mt::gen
