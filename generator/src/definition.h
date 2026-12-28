#pragma once

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "expression.h"
#include "generator.h"

namespace mt::gen {

struct Definition {
    std::vector<FieldInfo> fields;
    std::vector<std::optional<Value>> defaults;  // parallel to fields

    const FieldInfo* find(const std::vector<PathStep>& path) const;
};

// Adds a message to `errors` for every problem.
Definition load_definition(const SourceFile& file, bool is_output, std::vector<std::string>& errors);

}  // namespace mt::gen
