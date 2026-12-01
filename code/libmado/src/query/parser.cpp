#include <mado/common/text_utils.hpp>
#include <mado/query/parser.hpp>
#include <mado/query/ast_optimizer.hpp>

#include <utf8proc/utf8proc.h>

#include <algorithm>

namespace mado::query {

namespace {

constexpr size_t MAX_QUERY_NESTING = 64;
constexpr size_t MAX_AST_DEPTH = 128;
constexpr size_t MAX_AST_NODES = 4096;

struct Nesting_Guard {
    size_t &nesting;

    Nesting_Guard(size_t &value, const Token &token) : nesting(value) {
        if (nesting == MAX_QUERY_NESTING)
            throw Parse_Error("Query nesting exceeds " + std::to_string(MAX_QUERY_NESTING), token);
        ++nesting;
    }

    ~Nesting_Guard() { --nesting; }
};

size_t tree_depth(const Ast_Node *node) {
    if (!node)
        return 0;
    if (node->type == Ast_Node_Type::Binary_Operator) {
        const auto *binary = static_cast<const Ast_Binary_Operator_Node *>(node);
        return 1 + std::max(tree_depth(binary->left.get()), tree_depth(binary->right.get()));
    }
    if (node->type == Ast_Node_Type::Unary_Operator)
        return 1 + tree_depth(static_cast<const Ast_Unary_Operator_Node *>(node)->expr.get());
    return 1;
}

std::string comparison_field_name(Ast_Comparison_Field field) {
    return mado::common::utf8_tolower(comparison_field_to_string(field));
}

std::string unexpected_input(const Token &token) {
    if (token.type == Token_Type::End)
        return ", but the query ended (recognized as End)";
    if (token.type == Token_Type::Invalid && token.value.empty())
        return ", got an invalid token (recognized as Invalid)";
    std::string text;
    for (char c : token.value) {
        switch (c) {
        case '\\': text += "\\\\"; break;
        case '\'': text += "\\'"; break;
        case '\n': text += "\\n"; break;
        case '\r': text += "\\r"; break;
        case '\t': text += "\\t"; break;
        default: text += c; break;
        }
    }
    return ", got '" + text + "' (recognized as " + token_type_to_string(token.type) + ")";
}

struct Display_Metrics {
    size_t codepoints;
    size_t columns;
};

// Codepoints and terminal columns occupied by the first byte_len
// bytes of str. Invalid UTF-8 bytes count as one column and are
// skipped as codepoints.
Display_Metrics utf8proc_metrics(const std::string &str, size_t byte_len) {
    Display_Metrics m{0, 0};
    size_t i = 0;
    const size_t n = std::min(byte_len, str.size());

    while (i < n) {
        utf8proc_int32_t codepoint = 0;
        utf8proc_ssize_t consumed = utf8proc_iterate(
            reinterpret_cast<const utf8proc_uint8_t *>(str.data() + i),
            static_cast<utf8proc_ssize_t>(n - i),
            &codepoint);

        if (consumed < 0) {
            // Invalid UTF-8: one byte, one column, not a codepoint
            m.columns += 1;
            i += 1;
            continue;
        }

        m.codepoints += 1;
        int w = utf8proc_charwidth(codepoint);
        if (w > 0) {
            m.columns += static_cast<size_t>(w);
        }
        i += static_cast<size_t>(consumed);
    }

    return m;
}

} // namespace

std::string Parse_Error::format(const std::string &query) const {
    size_t byte_pos = std::min(token_.position, query.size());

    Display_Metrics m = utf8proc_metrics(query, byte_pos);

    const size_t source_length = token_.length ? token_.length : token_.value.size();
    size_t span_length = std::min(source_length, query.size() - byte_pos);
    const auto line_end = query.find_first_of("\r\n", byte_pos);
    if (line_end != std::string::npos)
        span_length = std::min(span_length, line_end - byte_pos);
    const auto span = utf8proc_metrics(query.substr(byte_pos, span_length), span_length);
    const size_t width = token_.type == Token_Type::End ? 1 : std::max(size_t{1}, span.columns);

    std::string pos_str = std::to_string(m.codepoints + 1);
    std::string padding(pos_str.size(), ' ');

    std::string message = what();
    const std::string continuation = "\n" + padding + " | ";
    size_t newline = message.find('\n');
    while (newline != std::string::npos) {
        message.replace(newline, 1, continuation);
        newline = message.find('\n', newline + continuation.size());
    }

    return pos_str + " | " + query + "\n" +
           padding + " | " + std::string(m.columns, ' ') + std::string(width, '^') + "\n" +
           padding + " | " + message + "\n";
}

std::unique_ptr<Ast_Node> Parser::check_node(std::unique_ptr<Ast_Node> node) {
    if (++node_count_ > MAX_AST_NODES)
        throw Parse_Error("AST node count exceeds " + std::to_string(MAX_AST_NODES), get_it());
    if (tree_depth(node.get()) > MAX_AST_DEPTH)
        throw Parse_Error("AST depth exceeds " + std::to_string(MAX_AST_DEPTH), get_it());
    return node;
}

bool Parser::is_at_end() const {
    return get_it().type == Token_Type::End;
}

Token Parser::get_it(size_t n) const {
    if (current_ + n >= tokens_.size()) {
        return Token{Token_Type::End, "", tokens_.back().position};
    }
    return tokens_[current_ + n];
}

Token Parser::eat_it() {
    Token token = get_it();

    if (!is_at_end()) {
        current_++;
    }

    return token;
}

bool Parser::value_matches_field(Ast_Comparison_Field field, const Token &val) const {
    switch (field) {
    case Ast_Comparison_Field::Priority:
        return val.type == Token_Type::Number;
    case Ast_Comparison_Field::Time:
    case Ast_Comparison_Field::Deadline:
    case Ast_Comparison_Field::Mtime:
        return val.type == Token_Type::Timestamp;
    case Ast_Comparison_Field::Tag:
    case Ast_Comparison_Field::Status:
    case Ast_Comparison_Field::Path:
    case Ast_Comparison_Field::Body:
    case Ast_Comparison_Field::Name:
    case Ast_Comparison_Field::Any:
        return val.type == Token_Type::Number ||
               val.type == Token_Type::String ||
               val.type == Token_Type::Timestamp ||
               token_is_keyword(val.type);
    }
    return false;
}

std::string Parser::value_type_desc(Ast_Comparison_Field field) const {
    switch (field) {
    case Ast_Comparison_Field::Priority:
        return "a number";
    case Ast_Comparison_Field::Tag:
    case Ast_Comparison_Field::Status:
    case Ast_Comparison_Field::Path:
    case Ast_Comparison_Field::Body:
    case Ast_Comparison_Field::Name:
        return "a string";
    case Ast_Comparison_Field::Time:
    case Ast_Comparison_Field::Deadline:
    case Ast_Comparison_Field::Mtime:
        return "a timestamp";
    case Ast_Comparison_Field::Any:
        return "a value";
    }
    return "a value";
}

std::unique_ptr<Ast_Node> Parser::parse() {
    partial_ast_.reset();
    node_count_ = 0;
    if (is_at_end()) {
        throw Parse_Error("Empty query", get_it());
    }

    auto ast = parse_expression();

    if (!is_at_end()) {
        partial_ast_ = std::move(ast);
        throw Parse_Error("Expected a binary operator or the end of the query" + unexpected_input(get_it()), get_it());
    }

    return Ast_Optimizer::optimize(std::move(ast));
}

// expr bin_op expr
std::unique_ptr<Ast_Node> Parser::parse_expression() {
    return parse_or();
}

// expr or expr
std::unique_ptr<Ast_Node> Parser::parse_or() {
    auto left = parse_xor();

    while (get_it().type == Token_Type::Or) {
        eat_it();
        std::unique_ptr<Ast_Node> right;
        try {
            right = parse_xor();
        } catch (const Parse_Error &) {
            partial_ast_ = check_node(ast_make_binary(Ast_Binary_Operator::Or,
                                                     std::move(left), std::move(partial_ast_)));
            throw;
        }
        left = check_node(ast_make_binary(Ast_Binary_Operator::Or,
                                          std::move(left), std::move(right)));
    }

    return left;
}

// expr xor expr
std::unique_ptr<Ast_Node> Parser::parse_xor() {
    auto left = parse_and();

    while (get_it().type == Token_Type::Xor) {
        eat_it();
        std::unique_ptr<Ast_Node> right;
        try {
            right = parse_and();
        } catch (const Parse_Error &) {
            partial_ast_ = check_node(ast_make_binary(Ast_Binary_Operator::Xor,
                                                     std::move(left), std::move(partial_ast_)));
            throw;
        }
        left = check_node(ast_make_binary(Ast_Binary_Operator::Xor,
                                          std::move(left), std::move(right)));
    }

    return left;
}

// expr and expr
std::unique_ptr<Ast_Node> Parser::parse_and() {
    auto left = parse_not();

    while (get_it().type == Token_Type::And) {
        eat_it();
        std::unique_ptr<Ast_Node> right;
        try {
            right = parse_not();
        } catch (const Parse_Error &) {
            partial_ast_ = check_node(ast_make_binary(Ast_Binary_Operator::And,
                                                     std::move(left), std::move(partial_ast_)));
            throw;
        }
        left = check_node(ast_make_binary(Ast_Binary_Operator::And,
                                          std::move(left), std::move(right)));
    }

    return left;
}

// not expr
std::unique_ptr<Ast_Node> Parser::parse_not() {
    if (get_it().type == Token_Type::Not) {
        const Nesting_Guard guard(nesting_, get_it());
        eat_it();
        std::unique_ptr<Ast_Node> expr;
        try {
            expr = parse_not();
        } catch (const Parse_Error &) {
            partial_ast_ = check_node(ast_make_unary(Ast_Unary_Operator::Not, std::move(partial_ast_)));
            throw;
        }
        return check_node(ast_make_unary(Ast_Unary_Operator::Not, std::move(expr)));
    }

    return parse_primary();
}

std::unique_ptr<Ast_Node> Parser::parse_primary() {
    // (expr)
    if (get_it().type == Token_Type::Lparen) { // (
        const Nesting_Guard guard(nesting_, get_it());
        eat_it();
        auto expr = parse_expression();

        auto rparen = eat_it(); // )

        if (rparen.type != Token_Type::Rparen) {
            partial_ast_ = std::move(expr);
            throw Parse_Error("Expected ')'" + unexpected_input(rparen), rparen);
        }

        return expr;
    }

    return parse_field_and_special();
}

// expr
std::unique_ptr<Ast_Node> Parser::parse_field_and_special() {
    auto field = eat_it();

    const auto comparison = [&](Ast_Comparison_Field resolved_field) {
        try {
            return parse_comparison(resolved_field);
        } catch (const Parse_Error &error) {
            const auto name = mado::common::utf8_tolower(token_type_to_string(field.type));
            if (mado::common::equals_ignore_case(field.value, name))
                throw;
            throw Parse_Error(std::string(error.what()) + "\nField '" + name +
                                  "' matched from '" + field.value + "'",
                              error.token());
        }
    };

    switch (field.type) {

    // expr: special_expr
    case Token_Type::All:
        return check_node(ast_make_special(Ast_Node_Type::All));
    case Token_Type::Untagged:
        return check_node(ast_make_special(Ast_Node_Type::Untagged));
    case Token_Type::Unstatused:
        return check_node(ast_make_special(Ast_Node_Type::Unstatused));
    case Token_Type::Unnamed:
        return check_node(ast_make_special(Ast_Node_Type::Unnamed));
    case Token_Type::Unprioritized:
        return check_node(ast_make_special(Ast_Node_Type::Unprioritized));
    case Token_Type::Undeadlined:
        return check_node(ast_make_special(Ast_Node_Type::Undeadlined));

    // expr: field comp_op value
    // expr: field comp_op anyof(v,v,v,...)
    // expr: field comp_op allof(v,v,v,...)
    // expr: field in (v,v,v,...)
    // expr: field has (v,v,v,...)
    // expr: field in [v..v]
    // expr: field in [v..]
    // expr: field in [..v]
    case Token_Type::Priority:
        return comparison(Ast_Comparison_Field::Priority);
    case Token_Type::Tag:
        return comparison(Ast_Comparison_Field::Tag);
    case Token_Type::Status:
        return comparison(Ast_Comparison_Field::Status);
    case Token_Type::Path:
        return comparison(Ast_Comparison_Field::Path);
    case Token_Type::Body:
        return comparison(Ast_Comparison_Field::Body);
    case Token_Type::Name:
        return comparison(Ast_Comparison_Field::Name);
    case Token_Type::Time:
        return comparison(Ast_Comparison_Field::Time);
    case Token_Type::Deadline:
        return comparison(Ast_Comparison_Field::Deadline);
    case Token_Type::Mtime:
        return comparison(Ast_Comparison_Field::Mtime);
    case Token_Type::Any:
        return comparison(Ast_Comparison_Field::Any);

    default:
        throw Parse_Error("Expected a field name or a special keyword" + unexpected_input(field), field);
    }
}

std::unique_ptr<Ast_Node> Parser::parse_comparison(Ast_Comparison_Field field) {
    const std::string context = " for '" + std::string(comparison_field_name(field)) + "'";

    // expr: field in [v..v]
    // expr: field in [v..]
    // expr: field in [..v]
    // expr: field in (v,v,v,...)
    // expr: field has (v,v,v,...)
    if (get_it().type == Token_Type::In || get_it().type == Token_Type::Has) {
        bool combine_and = get_it().type == Token_Type::Has;
        eat_it(); // in / has

        auto next = get_it();

        // After 'in', both '[' (range) and '(' (list) are valid.
        // After 'has', only '(' (list) is valid.
        if (!combine_and && next.type == Token_Type::Lbracket) {
            return parse_range(field);
        }
        if (next.type == Token_Type::Lparen) {
            return parse_list(field, Ast_Comparison_Operator::Eq, combine_and);
        }

        if (combine_and) { // has
            throw Parse_Error("Expected '(' after 'has'" + context + unexpected_input(next), next);
        } else { // in
            throw Parse_Error("Expected '(' or '[' after 'in'" + context + unexpected_input(next), next);
        }
    }

    const auto operator_token = get_it();
    Ast_Comparison_Operator op;
    try {
        op = parse_comparison_operator();
    } catch (const Parse_Error &error) {
        throw Parse_Error("Expected a comparison operator, 'in', or 'has'" +
                              context + unexpected_input(error.token()),
                          error.token());
    }

    // expr: field comp_op anyof(v,v,v,...)
    // expr: field comp_op allof(v,v,v,...)
    if ((get_it().type == Token_Type::Allof || get_it().type == Token_Type::Anyof) &&
        // sugar only when followed by '(', otherwise they are plain string values
        get_it(1).type == Token_Type::Lparen) {

        bool combine_and = get_it().type == Token_Type::Allof;
        eat_it();
        return parse_list(field, op, combine_and);
    }

    // expr: field comp_op value
    auto tok = get_it();
    if (!value_matches_field(field, tok)) {
        partial_ast_ = check_node(ast_make_comparison(field, op, std::monostate{}));
        throw Parse_Error("Expected " + value_type_desc(field) +
                              ", anyof(...), or allof(...) after '" + operator_token.value +
                              "'" + context + unexpected_input(tok),
                          tok);
    }
    return parse_value(field, op);
}

std::unique_ptr<Ast_Node> Parser::parse_range(Ast_Comparison_Field field) {
    const std::string context = " in the range for '" + std::string(comparison_field_name(field)) + "'";

    // '[' is guaranteed by the caller
    eat_it(); // [

    std::unique_ptr<Ast_Node> low;
    if (get_it().type != Token_Type::DotDot) {
        auto tok = get_it();
        if (!value_matches_field(field, tok)) {
            throw Parse_Error("Expected " + value_type_desc(field) + " or '..' after '['" +
                                  context + unexpected_input(tok), tok);
        }
        low = parse_value(field, Ast_Comparison_Operator::Ge);
    }

    auto dots = eat_it(); // ..
    if (dots.type != Token_Type::DotDot) {
        partial_ast_ = std::move(low);
        throw Parse_Error("Expected '..' after the lower bound" + context + unexpected_input(dots), dots);
    }

    std::unique_ptr<Ast_Node> high;
    if (get_it().type != Token_Type::Rbracket) {
        auto tok = get_it();
        if (!value_matches_field(field, tok)) {
            if (low) {
                partial_ast_ = std::move(low);
                throw Parse_Error("Expected " + value_type_desc(field) + " or ']' after '..'" +
                                      context + unexpected_input(tok), tok);
            } else {
                throw Parse_Error("Expected " + value_type_desc(field) + " after '..'" +
                                      context + unexpected_input(tok), tok);
            }
        }
        high = parse_value(field, Ast_Comparison_Operator::Le);
    }

    auto rbr = eat_it(); // ]
    if (rbr.type != Token_Type::Rbracket) {
        if (low && high)
            partial_ast_ = check_node(ast_make_binary(Ast_Binary_Operator::And, std::move(low), std::move(high)));
        else
            partial_ast_ = low ? std::move(low) : std::move(high);
        throw Parse_Error("Expected ']' after the upper bound" + context + unexpected_input(rbr), rbr);
    }

    if (!low && !high) {
        throw Parse_Error("Range must have at least one bound. Expected " +
                              value_type_desc(field) + context,
                          rbr);
    }

    if (low && high) {
        return check_node(ast_make_binary(Ast_Binary_Operator::And, std::move(low), std::move(high)));
    }
    return low ? std::move(low) : std::move(high);
}

std::unique_ptr<Ast_Node> Parser::parse_list(
    Ast_Comparison_Field field,
    Ast_Comparison_Operator op,
    bool combine_and) {
    const std::string context = " in the value list for '" +
                                std::string(comparison_field_name(field)) + "'";

    // '(' is guaranteed by the caller
    eat_it(); // (

    if (get_it().type == Token_Type::Rparen) {
        auto rparen = eat_it(); // )
        throw Parse_Error("List cannot be empty, expected " + value_type_desc(field) +
                              " after '('" + context + unexpected_input(rparen),
                          rparen);
    }

    auto combine = combine_and ? Ast_Binary_Operator::And : Ast_Binary_Operator::Or;
    std::unique_ptr<Ast_Node> result;

    while (true) {
        auto tok = get_it();
        if (!value_matches_field(field, tok)) {
            const std::string delimiter = result ? "," : "(";
            partial_ast_ = std::move(result);
            throw Parse_Error("Expected " + value_type_desc(field) + " after '" + delimiter +
                                  "'" + context + unexpected_input(tok), tok);
        }
        auto cmp = parse_value(field, op);

        result = result
                     ? check_node(ast_make_binary(combine, std::move(result), std::move(cmp)))
                     : std::move(cmp);

        auto next = eat_it(); // , or )
        if (next.type == Token_Type::Comma) {
            continue;
        }
        if (next.type == Token_Type::Rparen) {
            break;
        }
        partial_ast_ = std::move(result);
        throw Parse_Error("Expected ',' or ')' after a value" + context + unexpected_input(next), next);
    }

    return result;
}

std::unique_ptr<Ast_Node> Parser::parse_value(
    Ast_Comparison_Field field,
    Ast_Comparison_Operator op) {

    auto val = eat_it();

    // caller guarantees val matches field (see value_matches_field)
    switch (field) {
    case Ast_Comparison_Field::Priority:
        // Lexer guarantees 1-3 digit positive numbers, so stoi can't overflow
        return check_node(ast_make_comparison(field, op, static_cast<uint16_t>(std::stoi(val.value))));

    case Ast_Comparison_Field::Tag:
    case Ast_Comparison_Field::Status:
    case Ast_Comparison_Field::Path:
    case Ast_Comparison_Field::Body:
    case Ast_Comparison_Field::Name:
        return check_node(ast_make_comparison(field, op, val.value));

    case Ast_Comparison_Field::Time:
    case Ast_Comparison_Field::Deadline:
    case Ast_Comparison_Field::Mtime:
        return check_node(ast_make_comparison(field, op, val.value));

    case Ast_Comparison_Field::Any:
        if (val.type == Token_Type::Number) {
            return check_node(ast_make_comparison(field, op, static_cast<uint16_t>(std::stoi(val.value))));
        }
        return check_node(ast_make_comparison(field, op, val.value));
    }

    // unreachable
    throw Parse_Error("Unknown field", val);
}

Ast_Comparison_Operator Parser::parse_comparison_operator() {
    auto op = eat_it();

    switch (op.type) {
    case Token_Type::Gt:
        return Ast_Comparison_Operator::Gt;
    case Token_Type::Lt:
        return Ast_Comparison_Operator::Lt;
    case Token_Type::Ge:
        return Ast_Comparison_Operator::Ge;
    case Token_Type::Le:
        return Ast_Comparison_Operator::Le;
    case Token_Type::Eq:
        return Ast_Comparison_Operator::Eq;
    case Token_Type::Ne:
        return Ast_Comparison_Operator::Ne;
    case Token_Type::Substr:
        return Ast_Comparison_Operator::Substr;
    case Token_Type::Nsubstr:
        return Ast_Comparison_Operator::Nsubstr;
    case Token_Type::Fuzzy:
        return Ast_Comparison_Operator::Fuzzy;
    case Token_Type::Nfuzzy:
        return Ast_Comparison_Operator::Nfuzzy;
    case Token_Type::Starts:
        return Ast_Comparison_Operator::Starts;
    case Token_Type::Nstarts:
        return Ast_Comparison_Operator::Nstarts;
    case Token_Type::Ends:
        return Ast_Comparison_Operator::Ends;
    case Token_Type::Nends:
        return Ast_Comparison_Operator::Nends;
    case Token_Type::Glob:
        return Ast_Comparison_Operator::Glob;
    case Token_Type::Nglob:
        return Ast_Comparison_Operator::Nglob;
    default:
        throw Parse_Error("Expected a comparison operator" + unexpected_input(op), op);
    }
}

} // namespace mado::query
