#pragma once

#include <cstddef>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "mt/functions.h"
#include "mt/message.h"

namespace mt::gen {

enum class NodeKind {
    number,
    text,
    boolean,
    field,
    call,
    negate,
    logical_not,
    logical_and,
    logical_or,
    equal,
    not_equal,
    less,
    less_equal,
    greater,
    greater_equal,
    add,
    subtract,
    multiply,
    divide,
};

// Syntax tree of a condition or expression.
struct Node {
    NodeKind kind = NodeKind::number;
    std::size_t position = 0;   // character in the source text, from 1
    std::string text;           // literal value or function name
    std::vector<PathStep> path;
    std::vector<std::unique_ptr<Node>> children;

    // Set by the type checker.
    Type type = Type::number;
    const FieldInfo* field = nullptr;
    const Function* function = nullptr;  // null for special functions
};

using NodePtr = std::unique_ptr<Node>;

class SyntaxError : public std::runtime_error {
public:
    SyntaxError(std::size_t position, const std::string& problem)
        : std::runtime_error(problem + " (at character " + std::to_string(position) + ")") {}
};

// Throws SyntaxError.
NodePtr parse_expression(std::string_view text);

// Parses a path from a message definition or the target column. Throws SyntaxError.
std::vector<PathStep> parse_path(std::string_view text);

}  // namespace mt::gen
