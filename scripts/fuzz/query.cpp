#include "../../code/test/matching_reference.hpp"

#include <mado/common/fuzzy_match.hpp>
#include <mado/common/glob_pattern.hpp>
#include <mado/interpreter/interpreter.hpp>
#include <mado/query/lexer.hpp>
#include <mado/query/parser.hpp>
#include <mado/query/ast_optimizer.hpp>

#include <algorithm>
#include <cstdlib>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

// libFuzzer supplies arbitrary bytes, including embedded nulls and malformed UTF-8.
extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    const std::string query(reinterpret_cast<const char *>(data), size);
    mado::query::Lexer lexer(query);
    mado::query::Parser parser(lexer.tokenize());

    try {
        const auto ast = parser.parse();
    } catch (const mado::query::Parse_Error &error) {
        // Invalid syntax is expected; diagnostic formatting must also be safe.
        const auto diagnostic = error.format(query);
    }

    // Bound the independent DP oracle inputs. Large-input termination is
    // checked by ordinary tests.
    constexpr size_t max_reference_pattern = 8;
    constexpr size_t max_reference_text = 16;
    if (size == 0)
        return 0;
    const size_t pattern_size = std::min(size - 1, static_cast<size_t>(data[0]) % (max_reference_pattern + 1));
    const std::string pattern(reinterpret_cast<const char *>(data + 1), pattern_size);
    const size_t text_size = std::min(size - 1 - pattern_size, max_reference_text);
    const std::string text(reinterpret_cast<const char *>(data + 1 + pattern_size), text_size);
    const auto lower_pattern = mado::common::utf8_tolower(pattern);
    const auto lower_text = mado::common::utf8_tolower(text);

    if (lower_text.size() <= 10) {
        for (const bool ignore_case : {false, true})
            if (mado::common::fuzzy_match(lower_pattern, lower_text, ignore_case) !=
                reference_fuzzy_score(lower_pattern, lower_text, ignore_case))
                std::abort();
    }

    mado::entry::Entry entry;
    entry.set_body(text);
    const mado::interpreter::Interpreter interpreter;
    const bool fuzzy_expected = mado::common::fuzzy_match(lower_pattern, lower_text, false).has_value();
    for (const auto op : {mado::query::Ast_Comparison_Operator::Fuzzy,
                          mado::query::Ast_Comparison_Operator::Nfuzzy}) {
        const auto ast = mado::query::Ast_Optimizer::optimize(
            mado::query::ast_make_comparison(mado::query::Ast_Comparison_Field::Body, op, pattern));
        const bool expected = op == mado::query::Ast_Comparison_Operator::Fuzzy ? fuzzy_expected : !fuzzy_expected;
        if (interpreter.evaluate(ast.get(), entry) != expected)
            std::abort();
    }

    const mado::common::Glob_Pattern compiled(lower_pattern.c_str());
    if (compiled.matches(lower_text) != reference_glob_match(lower_pattern, lower_text))
        std::abort();

    for (const auto op : {mado::query::Ast_Comparison_Operator::Glob,
                          mado::query::Ast_Comparison_Operator::Nglob}) {
        const auto ast = mado::query::Ast_Optimizer::optimize(
            mado::query::ast_make_comparison(mado::query::Ast_Comparison_Field::Body, op, pattern));
        const auto result = reference_glob_match(lower_pattern, lower_text);
        const bool expected = result == (op == mado::query::Ast_Comparison_Operator::Glob);
        if (interpreter.evaluate(ast.get(), entry) != expected)
            std::abort();
    }

    return 0;
}
