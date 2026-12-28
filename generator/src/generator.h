#pragma once

#include <string>
#include <vector>

namespace mt::gen {

struct SourceFile {
    std::string name;  // used in error messages
    std::string text;
};

struct LookupSource {
    std::string name;  // used in rules
    SourceFile file;
};

struct Configuration {
    std::string name;  // C++ identifier for the generated namespace and files
    SourceFile input;  // message definition
    SourceFile output;
    SourceFile rules;
    std::vector<LookupSource> lookups = {};
};

struct Generated {
    std::vector<std::string> errors;  // when not empty, the other members are empty
    std::string header;
    std::string source;
    std::string report;
};

// Validates the configuration and produces C++ code. The result depends on the arguments only.
Generated generate(const Configuration& configuration);

}  // namespace mt::gen
