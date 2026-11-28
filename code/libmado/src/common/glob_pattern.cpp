#include <mado/common/glob_pattern.hpp>

#include <string>

namespace mado::common {
namespace {

bool is_special(char byte) {
    return byte == '*' || byte == '?' || byte == '[' || byte == ']' || byte == '\\';
}

} // namespace

Glob_Pattern::Glob_Pattern(const char *pattern) {
    size_t position = 0;
    while (pattern[position] != '\0') {
        Glob_Command command;
        const char byte = pattern[position++];
        if (byte == '*') {
            command.many = true;
        } else if (byte == '?') {
            command.bytes.set();
        } else if (byte == '[') {
            while (pattern[position] != '\0' && pattern[position] != ']') {
                char member = pattern[position++];
                if (member == '\\') {
                    member = pattern[position++];
                    if (!is_special(member))
                        return;
                } else if (is_special(member)) {
                    return;
                }
                command.bytes.set(static_cast<unsigned char>(member));
            }
            if (pattern[position] != ']')
                return;
            ++position;
        } else {
            char member = byte;
            if (byte == '\\') {
                member = pattern[position++];
                if (!is_special(member))
                    return;
            } else if (is_special(byte)) {
                return;
            }
            command.bytes.set(static_cast<unsigned char>(member));
        }
        commands_.push_back(command);
    }
    valid_ = true;
}

std::optional<bool> Glob_Pattern::matches(std::string_view text) const {
    if (!valid_)
        return std::nullopt;

    size_t steps = 0;
    size_t position = 0;
    size_t command = 0;
    size_t retry_command = 0;
    size_t retry_position = 0;
    bool has_star = false;

    while (position < text.size() || command < commands_.size()) {
        if (steps++ == MATCH_STEP_LIMIT)
            throw Match_Error("Glob matching exceeds " + std::to_string(MATCH_STEP_LIMIT) + " steps");

        if (command < commands_.size() && commands_[command].many) {
            has_star = true;
            retry_command = ++command;
            retry_position = position;
        } else if (position < text.size() && command < commands_.size() &&
                   commands_[command].bytes.test(static_cast<unsigned char>(text[position]))) {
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

} // namespace mado::common
