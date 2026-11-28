#pragma once

#include <algorithm>
#include <bit>
#include <bitset>
#include <cctype>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

// Independent, small-input glob oracle for tests and fuzzing. A full DP table
// explores every reachable pattern/text prefix, without greedy backtracking.
inline std::optional<bool> reference_glob_match(std::string_view pattern, std::string_view text) {
    std::vector<std::optional<std::bitset<256>>> tokens;
    const auto special = [](char c) { return std::string_view("*?[]\\").find(c) != std::string_view::npos; };
    pattern = pattern.substr(0, pattern.find('\0'));
    for (size_t i = 0; i < pattern.size(); ++i) {
        if (pattern[i] == '*') {
            tokens.push_back(std::nullopt);
            continue;
        }
        std::bitset<256> bytes;
        if (pattern[i] == '?') {
            bytes.set();
        } else if (pattern[i] == '[') {
            ++i;
            while (i < pattern.size() && pattern[i] != ']') {
                if (pattern[i] == '\\') {
                    if (++i == pattern.size() || !special(pattern[i]))
                        return std::nullopt;
                } else if (special(pattern[i])) {
                    return std::nullopt;
                }
                bytes.set(static_cast<unsigned char>(pattern[i++]));
            }
            if (i == pattern.size())
                return std::nullopt;
        } else {
            if (pattern[i] == '\\') {
                if (++i == pattern.size() || !special(pattern[i]))
                    return std::nullopt;
            } else if (special(pattern[i])) {
                return std::nullopt;
            }
            bytes.set(static_cast<unsigned char>(pattern[i]));
        }
        tokens.push_back(bytes);
    }

    std::vector<std::vector<bool>> reachable(tokens.size() + 1, std::vector<bool>(text.size() + 1));
    reachable[0][0] = true;
    for (size_t i = 0; i < tokens.size(); ++i) {
        for (size_t j = 0; j <= text.size(); ++j) {
            if (!tokens[i]) {
                reachable[i + 1][j] = reachable[i][j] || (j > 0 && reachable[i + 1][j - 1]);
            } else if (j < text.size() && reachable[i][j] && tokens[i]->test(static_cast<unsigned char>(text[j]))) {
                reachable[i + 1][j + 1] = true;
            }
        }
    }
    return reachable.back().back();
}

// Exhaustive, non-recursive score oracle for inputs of at most ten bytes.
// These weights freeze the legacy scoring semantics, including absolute
// positions for leading penalties and word-boundary bonuses.
inline std::optional<int32_t> reference_fuzzy_score(std::string_view pattern,
                                                  std::string_view text, bool ignore_case) {
    std::optional<int32_t> best;
    for (unsigned mask = 0; mask < (1U << text.size()); ++mask) {
        if (static_cast<size_t>(std::popcount(mask)) != pattern.size())
            continue;
        size_t matched = 0;
        int32_t score = 100 - static_cast<int32_t>(text.size() - pattern.size());
        for (size_t i = 0; i < text.size(); ++i) {
            if (!(mask & (1U << i)))
                continue;
            const auto byte = static_cast<unsigned char>(text[i]);
            const auto expected = static_cast<unsigned char>(pattern[matched]);
            if (ignore_case ? std::tolower(byte) != std::tolower(expected) : byte != expected)
                break;
            const auto previous = i > 0 ? static_cast<unsigned char>(text[i - 1]) : 0;
            if (matched == 0) {
                score += i == 0 ? 15 : std::max(-5 * static_cast<int32_t>(i), -15);
            }
            if (i > 0) {
                if (std::isupper(byte) && std::islower(previous))
                    score += 30;
                if (std::isalnum(byte) && !std::isalnum(previous))
                    score += 30;
            }
            ++matched;
        }
        if (matched == pattern.size() && (!best || score > *best))
            best = score;
    }
    return pattern.empty() ? std::optional<int32_t>{100} : best;
}
