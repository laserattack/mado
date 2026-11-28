#include "test_utils.hpp"
#include "matching_reference.hpp"

#include <mado/common/fuzzy_match.hpp>
#include <mado/common/glob_pattern.hpp>
#include <mado/common/text_utils.hpp>
#include <mado/common/thread_group.hpp>

#include <atomic>
#include <cstdlib>
#include <memory>
#include <random>
#include <stdexcept>
#include <utility>

using namespace mado::common;

static void test_fuzzy_matching_boundaries() {
    test(fuzzy_match("", "", false) == 100 &&
         fuzzy_match("", "anything", true) == 100 &&
         fuzzy_match("fB", "fooBar", false) == 141 &&
         fuzzy_match("fb", "foo_bar", false) == 140 &&
         fuzzy_match("AB", "ab", true) == 115 &&
         !fuzzy_match("AB", "ab", false).has_value() &&
         !fuzzy_match("longer", "short", true).has_value() &&
         !fuzzy_match("ba", "ab", true).has_value());
}

static void test_glob_matching() {
    struct Match_Case {
        const char *pattern;
        const char *matching;
        const char *different;
    };
    const Match_Case cases[] = {
        {"", "", "x"}, {"*", "anything", nullptr},
        {"?", "a", ""}, {"?", "a", "ab"},
        {"a*b*c", "axbyc", "axbyd"}, {"a**", "a", "b"},
        {"[ab]", "a", "c"}, {"[]", nullptr, "a"},
        {R"(\*\?\[\]\\)", R"(*?[]\)", "other"},
        {R"([\*\?\[\]\\])", "*", "a"},
    };

    bool correct = true;
    for (const auto &item : cases) {
        Glob_Pattern pattern(item.pattern);
        if (item.matching)
            correct &= pattern.matches(item.matching) == true;
        if (item.different)
            correct &= pattern.matches(item.different) == false;
    }
    const Glob_Pattern bytes("a?b");
    test(correct && bytes.matches(std::string("a\0b", 3)) == true);
}

static void test_glob_long_patterns() {
    constexpr size_t long_pattern_length = 1024;
    const std::string literal(long_pattern_length, 'a');
    const Glob_Pattern pattern(literal.c_str());
    const Glob_Pattern wildcards((std::string(long_pattern_length, '?') + "*z").c_str());

    test(pattern.matches(literal) == true && pattern.matches(literal + "a") == false &&
         pattern.matches(literal.substr(1)) == false &&
         wildcards.matches(literal + "z") == true && wildcards.matches(literal) == false);
}

static void test_glob_syntax_errors() {
    bool correct = true;
    for (const char *pattern : {R"(ab\)", R"(ab\x)", R"([a\)", R"([a\x])", "[ab", "[a*]", "[a?]", "[a[]", "]"})
        correct &= !Glob_Pattern(pattern).matches("anything").has_value();
    test(correct);
}

static void test_thread_group_joins() {
    std::atomic<int> visited{0};
    bool joined = false;
    {
        mado::common::Thread_Group workers;
        workers.start([&] { ++visited; });
        workers.start([&] { ++visited; });
        workers.join();
        workers.join();
        joined = visited.load() == 2;
        workers.start([&] { ++visited; });
    }
    test(joined && visited.load() == 3);
}

static void test_thread_group_failed_start() {
    struct Throwing_Function {
        Throwing_Function() = default;
        Throwing_Function(const Throwing_Function &) {
            throw std::runtime_error("test callable copy failed");
        }
        void operator()() const {}
    };

    std::atomic<int> visited{0};
    mado::common::Thread_Group workers;
    workers.start([&] { ++visited; });
    const Throwing_Function function;
    bool rejected = false;
    try {
        workers.start(function);
    } catch (const std::runtime_error &) {
        rejected = true;
    }
    workers.join();
    test(rejected && visited.load() == 1);
}

static void test_trim() {
    const std::pair<const char *, const char *> cases[] = {
        {"", ""}, {" \t\r\n", ""}, {"value", "value"},
        {" \tvalue\r\n", "value"}, {"a b", "a b"}, {"\n a b \t", "a b"},
        {"\u00a0value\u00a0", "\u00a0value\u00a0"},
    };

    bool correct = true;
    for (const auto &[value, expected] : cases) {
        std::string inplace = value;
        trim_inplace(inplace);
        correct &= trim(value) == expected && inplace == expected;
    }
    test(correct);
}

static void test_validate_utf8() {
    bool correct = is_valid_utf8("") && is_valid_utf8("ASCII Я é € 😀") &&
                   is_valid_utf8(std::string("a\0b", 3));
    for (unsigned first = 0; first <= 255; ++first) {
        correct &= is_valid_utf8(std::string(1, static_cast<char>(first))) == (first < 128);
        for (unsigned second = 0; second <= 255; ++second) {
            const std::string text{static_cast<char>(first), static_cast<char>(second)};
            const bool expected = (first < 128 && second < 128) ||
                (first >= 0xc2 && first <= 0xdf && second >= 0x80 && second <= 0xbf);
            correct &= is_valid_utf8(text) == expected;
        }
    }

    for (const std::string invalid : {"\xc0\x80", "\xe0\x80\x80", "\xed\xa0\x80",
                                     "\xf0\x80\x80\x80", "\xf4\x90\x80\x80",
                                     "\xf5\x80\x80\x80", "\xe2\x82", "\xf0\x90\x80"})
        correct &= !is_valid_utf8(invalid) && !is_valid_utf8("a" + invalid + "Я");

    test(correct);
}

static void test_lowercase_invalid_utf8() {
    bool correct = true;
    for (const std::string &invalid : {std::string("\xff"), std::string("\xc3"),
                                      std::string("\xc0\xaf"), std::string("\xed\xa0\x80"),
                                      std::string("\xf4\x90\x80\x80")}) {
        correct &= utf8_tolower("A" + invalid + "Я") == "a" + invalid + "я";
    }
    test(correct && utf8_tolower(std::string("A\0B", 3)) == std::string("a\0b", 3));
}

static void test_timestamp_validation() {
    bool correct = true;
    for (const std::string value : {"0000", "20000229", "20240229", "19000228",
                                    "20260430", "20261231-235959"})
        correct &= is_timestamp(value);
    for (const std::string value : {"", "202", "20240", "2024xx", "202400", "202413",
                                    "202402xx", "20240200", "20240230", "19000229",
                                    "20230229", "20260431", "20240101T", "20240101-xx",
                                    "20240101-24", "20240101-12xx", "20240101-1260",
                                    "20240101-1234xx", "20240101-123460", "20240101-1234567"})
        correct &= !is_timestamp(value);
    test(correct);
}

static void test_glob_iterative_equivalence() {
    bool correct = true;
    std::vector<std::string> patterns{""};
    std::vector<std::string> texts{""};
    for (size_t length = 0, begin = 0, end = 1; length < 5; ++length) {
        for (size_t i = begin; i < end; ++i)
            for (char byte : std::string("ab?*"))
                patterns.push_back(patterns[i] + byte);
        begin = end;
        end = patterns.size();
    }
    for (size_t length = 0, begin = 0, end = 1; length < 6; ++length) {
        for (size_t i = begin; i < end; ++i)
            for (char byte : std::string("ab"))
                texts.push_back(texts[i] + byte);
        begin = end;
        end = texts.size();
    }
    for (const auto &pattern : patterns) {
        const Glob_Pattern compiled(pattern.c_str());
        for (const auto &text : texts)
            correct &= compiled.matches(text) == reference_glob_match(pattern, text);
    }
    test(correct);
}

static void test_glob_generated_equivalence() {
    std::mt19937 random(0x6d61646f);
    const std::vector<std::string> tokens = {"a", "b", "?", "*", "[ab]", "[]", "[a]", R"(\*)", R"(\?)", R"(\[)", R"(\])", R"(\\)", "Я", "я", "[Яя]", "a*"};
    const std::string alphabet = std::string("ab*?[]\\Яя") + '\0';
    bool correct = true;
    for (size_t trial = 0; trial < 20000; ++trial) {
        std::string pattern;
        std::string text;
        const auto pattern_length = random() % 9;
        const auto text_length = random() % 17;
        for (size_t i = 0; i < pattern_length; ++i)
            pattern += tokens[random() % tokens.size()];
        for (size_t i = 0; i < text_length; ++i)
            text += alphabet[random() % alphabet.size()];

        const Glob_Pattern compiled(pattern.c_str());
        correct &= compiled.matches(text) == reference_glob_match(pattern, text);
    }
    test(correct);
}

static void test_glob_budget_boundary() {
    const Glob_Pattern pattern("*");
    std::string text(9999999, 'a');
    const bool accepted = pattern.matches(text) == true;
    text += 'a';
    bool exhausted = false;
    try {
        pattern.matches(text);
    } catch (const Match_Error &) {
        exhausted = true;
    }
    test(accepted && exhausted);
}

static void test_glob_resource_limits() {
    const std::string large(1000000, 'a');
    const Glob_Pattern literal(large.c_str());
    const Glob_Pattern stars(std::string(100000, '*').c_str());
    const Glob_Pattern expensive(("*" + std::string(10000, 'a') + "b").c_str());
    bool exhausted = false;
    try {
        expensive.matches(large);
    } catch (const Match_Error &error) {
        exhausted = std::string(error.what()) == "Glob matching exceeds 10000000 steps";
    }
    test(literal.matches(large) == true && literal.matches(large + "b") == false &&
         stars.matches(large) == true && stars.matches("") == true && exhausted);
}

static void test_fuzzy_legacy_scores() {
    std::mt19937 random(0x66757a7a);
    const std::string alphabet = std::string("aaaabb_ABЯя") + '\0';
    constexpr uint64_t fnv_offset_basis = 14695981039346656037ULL;
    constexpr uint64_t fnv_prime = 1099511628211ULL;
    uint64_t hash = fnv_offset_basis;
    for (size_t trial = 0; trial < 20000; ++trial) {
        std::string pattern;
        std::string value;
        const auto pattern_length = random() % 9;
        const auto value_length = random() % 17;
        for (size_t i = 0; i < pattern_length; ++i)
            pattern += alphabet[random() % alphabet.size()];
        for (size_t i = 0; i < value_length; ++i)
            value += alphabet[random() % alphabet.size()];
        for (const bool ignore_case : {false, true}) {
            const auto score = fuzzy_match(pattern, value, ignore_case);
            hash = (hash ^ score.has_value()) * fnv_prime;
            hash = (hash ^ static_cast<uint32_t>(score.value_or(0))) * fnv_prime;
        }
    }
    // Recorded from the recursive implementation at 0cd5906f; checks exact
    // scores, not merely matching, without retaining its recursive code.
    test(hash == 652263518091379058ULL);
}

static void test_fuzzy_resource_limits() {
    const std::string large(1000000, 'a');
    bool exhausted = false;
    bool wide_exhausted = false;
    try {
        fuzzy_match(std::string(50000, 'a') + "b", large, false);
    } catch (const Match_Error &error) {
        exhausted = std::string(error.what()) == "Fuzzy matching exceeds 10000000 steps";
    }
    try {
        fuzzy_match("a", std::string(10000001, 'a'), false);
    } catch (const Match_Error &) {
        wide_exhausted = true;
    }
    test(fuzzy_match(large, large, false) == 115 &&
         !fuzzy_match(large + "b", large, false) && exhausted && wide_exhausted);
}

static void test_fuzzy_budget_boundary() {
    std::string text(MATCH_STEP_LIMIT, 'a');
    const bool accepted = fuzzy_match(text, text, false) == 115;
    text += 'a';
    bool exhausted = false;
    try {
        fuzzy_match(text, text, false);
    } catch (const Match_Error &) {
        exhausted = true;
    }
    test(accepted && exhausted);
}

int main() {
    const std::vector<Test_Case> tests = {
        {"Fuzzy budget boundary", "accept exact step budget and reject the next step", test_fuzzy_budget_boundary},
        {"Legacy fuzzy scores", "40000 exact scores recorded from the original implementation", test_fuzzy_legacy_scores},
        {"Fuzzy resource limits", "million-byte direct calls and explicit budget failures", test_fuzzy_resource_limits},
        {"Generated glob equivalence", "20000 reproducible patterns with classes, escapes and arbitrary bytes", test_glob_generated_equivalence},
        {"Glob equivalence", "exhaustive small patterns against an independent DP oracle", test_glob_iterative_equivalence},
        {"Glob budget boundary", "accept exact budget and reject the next step", test_glob_budget_boundary},
        {"Glob resource limits", "huge patterns and bounded pathological matching", test_glob_resource_limits},
        {"Fuzzy matching boundaries", "empty patterns, case, order and word boundaries", test_fuzzy_matching_boundaries},
        {"Thread group failed start", "keep existing threads joinable after callable construction fails", test_thread_group_failed_start},
        {"Thread group", "join explicitly, repeatedly, and on destruction", test_thread_group_joins},
        {"Glob matching", "wildcards, sets, escapes and full byte matching", test_glob_matching},
        {"Long glob patterns", "grow command storage and backtrack through wildcards", test_glob_long_patterns},
        {"Glob syntax errors", "error types, byte positions and failed wrapper matching", test_glob_syntax_errors},
        {"Trim", "empty, whitespace, padded and unchanged strings", test_trim},
        {"Validate UTF-8", "validate Unicode boundaries and exhaustive one- and two-byte strings", test_validate_utf8},
        {"Invalid UTF-8", "preserve malformed bytes while lowercasing adjacent text", test_lowercase_invalid_utf8},
        {"Timestamps", "calendar boundaries, digit fields and separators", test_timestamp_validation},
    };
    return run_tests(tests, "common: ");
}
