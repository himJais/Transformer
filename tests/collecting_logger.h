#pragma once

#include <string>
#include <vector>

#include "mt/transform.h"

class CollectingLogger : public mt::Logger {
public:
    void warn(const mt::Warning& warning) override {
        lines.push_back(warning.rule_id + "|" + warning.field + "|" + warning.problem);
    }
    std::vector<std::string> lines;
};
