#include <mado/query/lexer.hpp>
#include <mado/query/parser.hpp>

#include <cstddef>
#include <cstdint>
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

    return 0;
}
