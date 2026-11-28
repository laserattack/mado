#pragma once

#include <mado/common/glob.h>

#include <cstdlib>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

namespace mado::common {

class Match_Error : public std::runtime_error {
  public:
    /// Creates an error for a matching resource limit violation.
    explicit Match_Error(const std::string &message) : std::runtime_error(message) {}
};

class Glob_Pattern {
  public:
    /// Compiles a non-null glob pattern. An invalid pattern is retained as a
    /// failed compilation and causes `matches` to return `std::nullopt`.
    explicit Glob_Pattern(const char *pattern)
        : result_(glob_compile(pattern, &glob_)) {}

    /// Copying is disabled because the object owns the compiled command array.
    Glob_Pattern(const Glob_Pattern &) = delete;
    /// Copy assignment is disabled because the object owns the compiled command array.
    Glob_Pattern &operator=(const Glob_Pattern &) = delete;

    /// Releases storage allocated while compiling the pattern.
    ~Glob_Pattern() {
        std::free(glob_.items);
    }

    /// Returns whether `text` matches the compiled pattern, or `std::nullopt`
    /// if the pattern was invalid. Uses iterative matching with constant stack space.
    /// @throws Match_Error If matching exceeds 10 million command steps.
    std::optional<bool> matches(std::string_view text) const {
        if (result_.error)
            return std::nullopt;

        constexpr size_t MAX_MATCH_STEPS = 10'000'000;
        size_t steps = 0;
        size_t position = 0;
        size_t command = 0;
        size_t retry_command = 0;
        size_t retry_position = 0;
        bool has_star = false;

        while (position < text.size() || command < glob_.count) {
            if (steps++ == MAX_MATCH_STEPS)
                throw Match_Error("Glob matching exceeds " + std::to_string(MAX_MATCH_STEPS) + " steps");

            if (command < glob_.count && glob_.items[command].kind == CMD_MANY) {
                has_star = true;
                retry_command = ++command;
                retry_position = position;
            } else if (position < text.size() && command < glob_.count &&
                       char_set_contains(&glob_.items[command].cs,
                                         static_cast<uint8_t>(text[position]))) {
                ++position;
                ++command;
            } else if (has_star && retry_position < text.size()) {
                position = ++retry_position;
                command = retry_command;
            } else {
                return false;
            }
        }

        return true;
    }

  private:
    Glob glob_{};
    Glob_Result result_;
};

} // namespace mado::common
