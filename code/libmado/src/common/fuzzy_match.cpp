/*
 * Based on fuzzy_match by Philip Jones (MIT).
 * https://opensource.org/licenses/MIT
 */

#include <mado/common/fuzzy_match.hpp>

#include <algorithm>
#include <cctype>
#include <vector>

namespace mado::common {
namespace {

constexpr int32_t UNMATCHED_LETTER_PENALTY = -1;

constexpr int32_t SEPARATOR_BONUS = 30;

constexpr int32_t CAMEL_BONUS = 30;

constexpr int32_t FIRST_LETTER_BONUS = 15;

constexpr int32_t LEADING_LETTER_PENALTY = -5;

constexpr int32_t MAX_LEADING_LETTER_PENALTY = -15;

int32_t compute_score(size_t position, bool first_char,
                      char current, char previous) {

    int32_t score = 0;

    if (!first_char || position > 0) {
        if (std::isupper(static_cast<unsigned char>(current)) &&
            std::islower(static_cast<unsigned char>(previous))) {
            score += CAMEL_BONUS;
        }
        if (std::isalnum(static_cast<unsigned char>(current)) &&
            !std::isalnum(static_cast<unsigned char>(previous))) {
            score += SEPARATOR_BONUS;
        }
    }
    if (first_char && position == 0) {
        score += FIRST_LETTER_BONUS;
    }

    if (first_char) {
        score += std::max(LEADING_LETTER_PENALTY * static_cast<int32_t>(position),
                          MAX_LEADING_LETTER_PENALTY);
    }

    return score;
}

} // namespace

std::optional<int32_t> fuzzy_match(const std::string &pattern,
                                   const std::string &str,
                                   bool ignore_case) {

    if (pattern.empty()) {
        return 100;
    }
    if (str.size() < pattern.size()) {
        return std::nullopt;
    }

    const size_t width = str.size() - pattern.size() + 1;
    if (width > MATCH_STEP_LIMIT)
        throw Match_Error("Fuzzy matching exceeds " + std::to_string(MATCH_STEP_LIMIT) + " steps");

    // Each row stores the best score ending at pattern_pos + offset. Positions
    // outside this band cannot leave enough bytes for the remaining pattern.
    std::vector<std::optional<int32_t>> previous(width);
    std::vector<std::optional<int32_t>> current(width);
    size_t steps = 0;
    const int32_t initial_score = 100 + UNMATCHED_LETTER_PENALTY *
                                          static_cast<int32_t>(str.size() - pattern.size());
    for (size_t pattern_pos = 0; pattern_pos < pattern.size(); ++pattern_pos) {
        std::optional<int32_t> best_prefix;
        bool found = false;
        for (size_t offset = 0; offset < width; ++offset) {
            if (steps++ == MATCH_STEP_LIMIT)
                throw Match_Error("Fuzzy matching exceeds " + std::to_string(MATCH_STEP_LIMIT) + " steps");

            if (previous[offset] && (!best_prefix || *previous[offset] > *best_prefix))
                best_prefix = previous[offset];
            current[offset].reset();
            const size_t position = pattern_pos + offset;
            const auto expected = static_cast<unsigned char>(pattern[pattern_pos]);
            const auto actual = static_cast<unsigned char>(str[position]);
            const bool same = ignore_case ? std::tolower(expected) == std::tolower(actual) : expected == actual;
            if (!same || (pattern_pos != 0 && !best_prefix))
                continue;

            const char preceding = position > 0 ? str[position - 1] : '\0';
            const int32_t score = compute_score(position, pattern_pos == 0, str[position], preceding);
            current[offset] = (pattern_pos == 0 ? initial_score : *best_prefix) + score;
            found = true;
        }
        if (!found)
            return std::nullopt;
        previous.swap(current);
    }

    std::optional<int32_t> best;
    for (const auto score : previous)
        if (score && (!best || *score > *best))
            best = score;
    return best;
}

} // namespace mado::common
