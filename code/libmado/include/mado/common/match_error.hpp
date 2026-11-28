#pragma once

#include <cstddef>
#include <stdexcept>
#include <string>

namespace mado::common {

/// Maximum matching transitions for one glob match or fuzzy score calculation.
inline constexpr size_t MATCH_STEP_LIMIT = 10'000'000;

class Match_Error : public std::runtime_error {
  public:
    /// Creates an error for a matching resource limit violation.
    explicit Match_Error(const std::string &message) : std::runtime_error(message) {}
};

} // namespace mado::common
