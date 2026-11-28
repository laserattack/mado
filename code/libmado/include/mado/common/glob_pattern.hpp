#pragma once

#include <mado/common/match_error.hpp>

#include <bitset>
#include <optional>
#include <string_view>
#include <vector>

namespace mado::common {

class Glob_Pattern {
  public:
    /// Compiles a non-null, null-terminated byte-oriented pattern. `*` matches
    /// any byte sequence, `?` one byte, and `[chars]` one byte from the set.
    /// Backslash escapes special characters. Invalid syntax makes `matches`
    /// return std::nullopt; bytes after the first null are ignored.
    explicit Glob_Pattern(const char *pattern);

    /// Copying is disabled for consistency with the owning pattern API.
    Glob_Pattern(const Glob_Pattern &) = delete;
    /// Copy assignment is disabled for consistency with the owning pattern API.
    Glob_Pattern &operator=(const Glob_Pattern &) = delete;

    /// Returns whether the entire text matches, or std::nullopt for invalid
    /// syntax. Embedded null bytes in text are matched as ordinary bytes.
    /// Uses iterative matching with constant stack space.
    /// @throws Match_Error If matching exceeds 10 million command steps.
    std::optional<bool> matches(std::string_view text) const;

  private:
    struct Glob_Command {
        bool many = false;
        std::bitset<256> bytes;
    };

    std::vector<Glob_Command> commands_;
    bool valid_ = false;
};

} // namespace mado::common
