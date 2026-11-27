#pragma once

#include <mado/entry/entry.hpp>

#include <cstddef>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace cli {

enum class Sort_Field { Time,
                        Mtime,
                        Path,
                        Name,
                        Priority,
                        Deadline,
                        Status,
                        Tags,
                        Body };

struct Sort_Criterion {
    Sort_Field field;
    bool descending;
};

class Sort_Error : public std::runtime_error {
  public:
    /// Creates a sorting error with the supplied diagnostic message.
    explicit Sort_Error(const std::string &message) : std::runtime_error(message) {}
};

/// Parses comma-separated sort fields with optional `+`/`-` direction
/// prefixes. Returns nullopt if the specification is empty or contains an
/// unknown/empty field.
std::optional<std::vector<Sort_Criterion>> parse_sort(const std::string &spec);

/// Returns whether any criterion sorts by `field`; false for empty criteria.
/// Does not modify the criteria.
bool sort_uses_field(const std::vector<Sort_Criterion> &criteria, Sort_Field field);

/// Stable-sorts entries by the given criteria in order; leaves them unchanged
/// when `criteria` is empty.
/// @throws std::bad_alloc If sorting or constructing comparison keys runs out of memory.
/// @throws std::length_error If a comparison key exceeds its string capacity.
void sort_entries(std::vector<mado::entry::Entry> &entries,
                  const std::vector<Sort_Criterion> &criteria);

/// Stable-sorts entries by the criteria using `worker_count` threads,
/// including the calling thread, regardless of the number of entries.
/// Empty criteria skip sorting and leave entries unchanged.
/// Equal keys retain input order.
/// @throws Sort_Error If `worker_count` is zero or exceeds the synchronization limit.
/// @throws std::system_error If starting or joining a sorting worker fails.
/// @throws std::bad_alloc If sorting or constructing comparison keys runs out of memory.
/// @throws std::length_error If a comparison key exceeds its string capacity.
void sort_entries(std::vector<mado::entry::Entry> &entries,
                  const std::vector<Sort_Criterion> &criteria, size_t worker_count);

} // namespace cli
