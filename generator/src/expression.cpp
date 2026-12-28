#include "expression.h"

#include <utility>

namespace mt::gen {
namespace {

constexpr int kMaxDepth = 100;

bool is_digit(char c) { return c >= '0' && c <= '9'; }
bool is_name_start(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
bool is_name_part(char c) { return is_name_start(c) || is_digit(c); }
bool is_space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

// Reads text enclosed in `quote`, in which a doubled quote stands for one. `pos` is at the opening quote.
std::string read_quoted(std::string_view text, std::size_t& pos, const char* what) {
    const char quote = text[pos];
    const std::size_t start = pos++;
    std::string value;
    while (true) {
        if (pos >= text.size()) throw SyntaxError(start + 1, std::string(what) + " is never closed");
        if (text[pos] == quote) {
            ++pos;
            if (pos >= text.size() || text[pos] != quote) return value;
        }
        value += text[pos++];
    }
}

enum class TokenKind { number, text, name, quoted_name, symbol, end };

struct Token {
    TokenKind kind = TokenKind::end;
    std::string text;
    std::size_t position = 0;
};

std::vector<Token> tokenize(std::string_view text) {
    std::vector<Token> tokens;
    std::size_t pos = 0;
    while (true) {
        while (pos < text.size() && is_space(text[pos])) ++pos;
        Token token;
        token.position = pos + 1;
        if (pos >= text.size()) {
            tokens.push_back(token);
            return tokens;
        }
        const char c = text[pos];
        if (is_digit(c)) {
            token.kind = TokenKind::number;
            while (pos < text.size() && is_digit(text[pos])) token.text += text[pos++];
            if (pos < text.size() && text[pos] == '.') {
                token.text += text[pos++];
                if (pos >= text.size() || !is_digit(text[pos])) {
                    throw SyntaxError(token.position, "a number needs a digit after its decimal point");
                }
                while (pos < text.size() && is_digit(text[pos])) token.text += text[pos++];
            }
            if (pos < text.size() && is_name_start(text[pos])) {
                throw SyntaxError(token.position,
                                  "a number is followed directly by a letter; put names that start with a digit "
                                  "in backticks");
            }
        } else if (is_name_start(c)) {
            token.kind = TokenKind::name;
            while (pos < text.size() && is_name_part(text[pos])) token.text += text[pos++];
        } else if (c == '\'') {
            token.kind = TokenKind::text;
            token.text = read_quoted(text, pos, "text");
        } else if (c == '`') {
            token.kind = TokenKind::quoted_name;
            token.text = read_quoted(text, pos, "quoted name");
            if (token.text.empty()) throw SyntaxError(token.position, "a quoted name is empty");
        } else {
            token.kind = TokenKind::symbol;
            const std::string_view two = text.substr(pos, 2);
            if (two == "!=" || two == "<=" || two == ">=" || two == "[]") {
                token.text = two;
            } else if (std::string_view("=<>+-*/().,").find(c) != std::string_view::npos) {
                token.text = std::string(1, c);
            } else {
                throw SyntaxError(token.position, "unexpected character");
            }
            pos += token.text.size();
        }
        tokens.push_back(std::move(token));
    }
}

class Parser {
public:
    explicit Parser(std::string_view text) : tokens_(tokenize(text)) {}

    NodePtr parse() {
        NodePtr node = parse_or();
        if (current().kind != TokenKind::end) {
            throw SyntaxError(current().position, "unexpected \"" + current().text + "\"");
        }
        return node;
    }

private:
    // Limits recursion, so that a hostile or broken rule cannot exhaust the stack.
    class DepthGuard {
    public:
        DepthGuard(int& depth, std::size_t position) : depth_(depth) {
            if (++depth_ > kMaxDepth) throw SyntaxError(position, "the expression is nested too deeply");
        }
        ~DepthGuard() { --depth_; }
        DepthGuard(const DepthGuard&) = delete;
        DepthGuard& operator=(const DepthGuard&) = delete;

    private:
        int& depth_;
    };

    const Token& current() const { return tokens_[index_]; }

    bool at_symbol(std::string_view symbol) const {
        return current().kind == TokenKind::symbol && current().text == symbol;
    }

    bool accept_symbol(std::string_view symbol) {
        if (!at_symbol(symbol)) return false;
        ++index_;
        return true;
    }

    bool at_keyword(std::string_view upper) const {
        const Token& token = current();
        if (token.kind != TokenKind::name || token.text.size() != upper.size()) return false;
        for (std::size_t i = 0; i < upper.size(); ++i) {
            const char c = token.text[i];
            if ((c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c) != upper[i]) return false;
        }
        return true;
    }

    static NodePtr make(NodeKind kind, std::size_t position) {
        auto node = std::make_unique<Node>();
        node->kind = kind;
        node->position = position;
        return node;
    }

    static NodePtr binary(NodeKind kind, std::size_t position, NodePtr left, NodePtr right) {
        NodePtr node = make(kind, position);
        node->children.push_back(std::move(left));
        node->children.push_back(std::move(right));
        return node;
    }

    NodePtr parse_or() {
        const DepthGuard guard(depth_, current().position);
        NodePtr left = parse_and();
        while (at_keyword("OR")) {
            const std::size_t position = tokens_[index_++].position;
            left = binary(NodeKind::logical_or, position, std::move(left), parse_and());
        }
        return left;
    }

    NodePtr parse_and() {
        NodePtr left = parse_not();
        while (at_keyword("AND")) {
            const std::size_t position = tokens_[index_++].position;
            left = binary(NodeKind::logical_and, position, std::move(left), parse_not());
        }
        return left;
    }

    NodePtr parse_not() {
        if (!at_keyword("NOT")) return parse_comparison();
        const DepthGuard guard(depth_, current().position);
        NodePtr node = make(NodeKind::logical_not, tokens_[index_++].position);
        node->children.push_back(parse_not());
        return node;
    }

    bool comparison_operator(NodeKind& kind) const {
        if (at_symbol("=")) kind = NodeKind::equal;
        else if (at_symbol("!=")) kind = NodeKind::not_equal;
        else if (at_symbol("<")) kind = NodeKind::less;
        else if (at_symbol("<=")) kind = NodeKind::less_equal;
        else if (at_symbol(">")) kind = NodeKind::greater;
        else if (at_symbol(">=")) kind = NodeKind::greater_equal;
        else return false;
        return true;
    }

    NodePtr parse_comparison() {
        NodePtr left = parse_sum();
        NodeKind kind{};
        if (!comparison_operator(kind)) return left;
        const std::size_t position = tokens_[index_++].position;
        NodePtr node = binary(kind, position, std::move(left), parse_sum());
        if (comparison_operator(kind)) {
            throw SyntaxError(current().position, "comparisons cannot be chained; join them with AND");
        }
        return node;
    }

    NodePtr parse_sum() {
        NodePtr left = parse_product();
        while (at_symbol("+") || at_symbol("-")) {
            const NodeKind kind = at_symbol("+") ? NodeKind::add : NodeKind::subtract;
            const std::size_t position = tokens_[index_++].position;
            left = binary(kind, position, std::move(left), parse_product());
        }
        return left;
    }

    NodePtr parse_product() {
        NodePtr left = parse_unary();
        while (at_symbol("*") || at_symbol("/")) {
            const NodeKind kind = at_symbol("*") ? NodeKind::multiply : NodeKind::divide;
            const std::size_t position = tokens_[index_++].position;
            left = binary(kind, position, std::move(left), parse_unary());
        }
        return left;
    }

    NodePtr parse_unary() {
        if (!at_symbol("-")) return parse_primary();
        const DepthGuard guard(depth_, current().position);
        NodePtr node = make(NodeKind::negate, tokens_[index_++].position);
        node->children.push_back(parse_unary());
        return node;
    }

    NodePtr parse_primary() {
        const Token token = current();
        if (accept_symbol("(")) {
            NodePtr node = parse_or();
            expect_close(token.position);
            return node;
        }
        if (token.kind == TokenKind::number || token.kind == TokenKind::text) {
            ++index_;
            NodePtr node = make(token.kind == TokenKind::number ? NodeKind::number : NodeKind::text, token.position);
            node->text = token.text;
            return node;
        }
        if (at_keyword("TRUE") || at_keyword("FALSE")) {
            NodePtr node = make(NodeKind::boolean, token.position);
            node->text = at_keyword("TRUE") ? "true" : "false";
            ++index_;
            return node;
        }
        if (token.kind == TokenKind::end) throw SyntaxError(token.position, "the expression ends too early");
        if (token.kind == TokenKind::symbol || at_keyword("AND") || at_keyword("OR") || at_keyword("NOT")) {
            throw SyntaxError(token.position, "expected a value but found \"" + token.text + "\"");
        }
        ++index_;
        if (token.kind == TokenKind::name && accept_symbol("(")) return parse_call(token);

        NodePtr node = make(NodeKind::field, token.position);
        node->path.push_back(PathStep{token.text, accept_symbol("[]")});
        while (accept_symbol(".")) {
            const Token part = current();
            if (part.kind != TokenKind::name && part.kind != TokenKind::quoted_name) {
                throw SyntaxError(part.position,
                                  "expected a name after \".\"; put names that are not identifiers in backticks");
            }
            ++index_;
            node->path.push_back(PathStep{part.text, accept_symbol("[]")});
        }
        return node;
    }

    NodePtr parse_call(const Token& name) {
        NodePtr node = make(NodeKind::call, name.position);
        node->text = name.text;
        if (accept_symbol(")")) return node;
        do {
            node->children.push_back(parse_or());
        } while (accept_symbol(","));
        expect_close(name.position);
        return node;
    }

    void expect_close(std::size_t opened) {
        if (!accept_symbol(")")) {
            throw SyntaxError(current().position,
                              "expected \")\" to close the one opened at character " + std::to_string(opened));
        }
    }

    std::vector<Token> tokens_;
    std::size_t index_ = 0;
    int depth_ = 0;
};

}  // namespace

NodePtr parse_expression(std::string_view text) { return Parser(text).parse(); }

std::vector<PathStep> parse_path(std::string_view text) {
    std::vector<PathStep> path;
    std::size_t pos = 0;
    while (true) {
        PathStep step;
        const std::size_t start = pos + 1;
        if (pos < text.size() && text[pos] == '`') {
            step.name = read_quoted(text, pos, "quoted name");
        } else {
            while (pos < text.size() && std::string_view(".[]`").find(text[pos]) == std::string_view::npos) {
                step.name += text[pos++];
            }
            if (!step.name.empty() && (is_space(step.name.front()) || is_space(step.name.back()))) {
                throw SyntaxError(start, "a name in the path starts or ends with a space");
            }
        }
        if (step.name.empty()) throw SyntaxError(start, "the path has an empty name");
        if (text.substr(pos, 2) == "[]") {
            step.is_list = true;
            pos += 2;
        }
        path.push_back(std::move(step));
        if (pos == text.size()) return path;
        if (text[pos] != '.') throw SyntaxError(pos + 1, "unexpected character in the path");
        ++pos;
    }
}

}  // namespace mt::gen
