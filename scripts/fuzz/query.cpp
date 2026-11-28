#include <mado/common/fuzzy_match.hpp>
#include <mado/common/glob_pattern.hpp>
#include <mado/interpreter/interpreter.hpp>
#include <mado/query/lexer.hpp>
#include <mado/query/parser.hpp>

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

    // Bound the reference inputs: the original recursive matchers can take
    // exponential time. Large-input termination is checked by ordinary tests.
    constexpr size_t MAX_REFERENCE_PATTERN = 8;
    constexpr size_t MAX_REFERENCE_TEXT = 16;
    if (size == 0)
        return 0;
    const size_t pattern_size = std::min(size - 1, static_cast<size_t>(data[0]) % (MAX_REFERENCE_PATTERN + 1));
    const std::string pattern(reinterpret_cast<const char *>(data + 1), pattern_size);
    const size_t text_size = std::min(size - 1 - pattern_size, MAX_REFERENCE_TEXT);
    const std::string text(reinterpret_cast<const char *>(data + 1 + pattern_size), text_size);
    const auto lower_pattern = mado::common::utf8_tolower(pattern);
    const auto lower_text = mado::common::utf8_tolower(text);

    mado::entry::Entry entry;
    entry.set_body(text);
    const mado::interpreter::Interpreter interpreter;
    const bool fuzzy_expected = mado::common::fuzzy_match(lower_pattern, lower_text, false).has_value();
    for (const auto op : {mado::query::Ast_Comparison_Operator::Fuzzy,
                          mado::query::Ast_Comparison_Operator::Nfuzzy}) {
        const auto ast = mado::query::ast_make_comparison(mado::query::Ast_Comparison_Field::Body, op, pattern);
        const bool expected = op == mado::query::Ast_Comparison_Operator::Fuzzy ? fuzzy_expected : !fuzzy_expected;
        if (interpreter.evaluate(ast.get(), entry) != expected)
            std::abort();
    }

    Glob glob{};
    const auto result = glob_compile(lower_pattern.c_str(), &glob);
    const std::unique_ptr<Glob_Cmd, decltype(&std::free)> storage(glob.items, &std::free);
    const mado::common::Glob_Pattern compiled(lower_pattern.c_str());
    const auto actual = compiled.matches(lower_text);
    if (result.error) {
        if (actual.has_value())
            std::abort();
    } else if (actual != glob_match(lower_text.data(), lower_text.size(), glob.items, glob.count)) {
        std::abort();
    }

    return 0;
}
