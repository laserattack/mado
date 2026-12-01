#pragma once

#include <cstddef>
#include <filesystem>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

#include <mado/common/match_error.hpp>
#include <mado/entry/entry.hpp>
#include <mado/query/ast.hpp>

namespace mado::repository {

inline constexpr const char *TEMPLATE_DIR_NAMES[] = {"templates", ".templates", "_templates"};

inline constexpr size_t DEFAULT_WORKER_COUNT = 1;

inline constexpr char ENTRY_DIR[] = "MADO";

inline constexpr const char *MTIMES_FILE_NAMES[] = {"mtimes", ".mtimes", "_mtimes"};

/// Supported Markdown suffixes in lookup order; new files use the first suffix.
inline constexpr const char *MARKDOWN_EXTENSIONS[] = {
    ".md", ".markdown", ".mdown", ".mkdn", ".mkd", ".mdwn", ".mdtxt", ".mdtext"};

/// Basename shared by all supported entry filenames.
inline constexpr char ENTRY_FILE_STEM[] = "MAIN";

inline const std::string ENTRY_FILE = std::string(ENTRY_FILE_STEM) + MARKDOWN_EXTENSIONS[0];

/// Number of initial MAIN.md lines inspected for metadata.
inline constexpr int MAX_HEADER_LINES = 30;

/// Maximum bytes in each metadata header line, including prefixes and whitespace,
/// excluding a trailing LF or CRLF. Later body lines have no length limit.
inline constexpr size_t MAX_HEADER_LINE_BYTES = 64 * 1024;

/// Reports a metadata header line exceeding MAX_HEADER_LINE_BYTES.
class Metadata_Error : public std::runtime_error {
  public:
    /// Creates an error with the supplied diagnostic message.
    explicit Metadata_Error(const std::string &message)
        : std::runtime_error(message) {}
};

class Repository_Error : public std::runtime_error {
  public:
    /// Creates a repository error with the supplied diagnostic message.
    explicit Repository_Error(const std::string &message)
        : std::runtime_error(message) {}
};

/// Describes an entry whose removal failed and preserves the OS error.
struct Remove_Failure {
    mado::entry::Entry entry;
    std::error_code error;
};

/// Contains entries removed successfully and entries whose removal failed.
struct Remove_Result {
    std::vector<mado::entry::Entry> removed;
    std::vector<Remove_Failure> failed;
};

/// Accepts query filters returned by Parser::parse. Manually built filters
/// must first be normalized with Ast_Optimizer::optimize. Null filters match all.
class Repository {
  public:
    /// Finds a directory named exactly MADO/ starting from `from` and going up the tree.
    /// Returns std::nullopt if the starting path cannot be resolved
    /// or the search finds no repository.
    static std::optional<Repository> open(const std::filesystem::path &from);

    /// Opens a directory named exactly MADO/ directly inside `parent`.
    /// Returns std::nullopt if the path cannot be resolved or inspected,
    /// or if `parent` has no repository.
    static std::optional<Repository> open_at(const std::filesystem::path &parent);

    /// Initializes the nearest repository and restores its default templates.
    /// With `force`, creates a repository directly in `where` even if one
    /// exists above. Existing default template files are replaced when their
    /// contents differ from the built-in defaults.
    /// Each changed default template is written to temporary storage beside
    /// its destination and replaced after a successful close. A failed write
    /// or replacement preserves that template; templates are updated separately.
    /// Replacement replaces a destination symlink itself, leaving its target
    /// untouched, and uses the new file's permissions rather than the old file's.
    /// Existing template files must resolve to regular files; symbolic links
    /// to regular files and template directories are accepted.
    /// @throws Repository_Error If an existing template is not a regular file,
    /// or a directory with different casing prevents
    /// creating a directory named exactly MADO/.
    /// @throws std::runtime_error If a filesystem operation fails while
    /// resolving or inspecting the path, creating directories, or restoring templates.
    static Repository init(const std::filesystem::path &where, bool force = false);

    /// Loads entries matching the filter. Full MAIN.md text is read into
    /// Entry::body() only when `load_body` is true. Body comparisons read full
    /// text for filtering, including nested comparisons, but discard it before
    /// returning entries when `load_body` is false.
    /// Each entry's type, mtime and contents come from the same opened file
    /// object, even if its path is replaced. Concurrent writes to that object
    /// are not isolated from reads.
    /// Invalid entries are skipped, except oversized metadata header lines.
    /// The stored main filename must have ENTRY_FILE_STEM and a suffix from
    /// MARKDOWN_EXTENSIONS, including case. The first regular file in suffix
    /// order is used when multiple supported files exist.
    /// @throws Metadata_Error If any of the first MAX_HEADER_LINES lines exceeds
    /// MAX_HEADER_LINE_BYTES, regardless of whether the body is loaded.
    /// @throws mado::common::Match_Error If a glob comparison exhausts its step budget.
    /// @throws std::bad_variant_access If an Any comparison has neither
    /// a numeric nor a string value.
    /// @throws std::runtime_error If opening or advancing directory iteration,
    /// inspecting a directory entry, or reading an entry fails, or if an entry's path
    /// or modification time cannot be converted during loading or matching.
    std::vector<mado::entry::Entry> find(const mado::query::Ast_Node *filter,
                                       bool load_body = false) const;

    /// Loads and filters entries with `worker_count` threads, including
    /// the calling thread, preserving directory iteration order. A count of
    /// DEFAULT_WORKER_COUNT uses the sequential implementation. The requested
    /// thread count is not reduced for small or empty repositories.
    /// Full MAIN.md text is read into
    /// Entry::body() only when `load_body` is true. Body comparisons read full
    /// text for filtering, including nested comparisons, but discard it before
    /// returning entries when `load_body` is false.
    /// Each entry's type, mtime and contents come from the same opened file
    /// object, even if its path is replaced. Concurrent writes to that object
    /// are not isolated from reads.
    /// Invalid entries are skipped, except oversized metadata header lines.
    /// The stored main filename must have ENTRY_FILE_STEM and a suffix from
    /// MARKDOWN_EXTENSIONS, including case. The first regular file in suffix
    /// order is used when multiple supported files exist.
    /// @throws Repository_Error If `worker_count` is zero.
    /// @throws std::system_error If starting or joining a worker thread fails.
    /// @throws Metadata_Error If any of the first MAX_HEADER_LINES lines exceeds
    /// MAX_HEADER_LINE_BYTES, regardless of whether the body is loaded.
    /// @throws mado::common::Match_Error If a glob comparison exhausts its step budget.
    /// @throws std::bad_variant_access If an Any comparison has neither
    /// a numeric nor a string value.
    /// @throws std::runtime_error If opening or advancing directory iteration,
    /// inspecting a directory entry, or reading an entry fails, or if an entry's path
    /// or modification time cannot be converted during loading or matching.
    std::vector<mado::entry::Entry> find(const mado::query::Ast_Node *filter,
                                       bool load_body, size_t worker_count) const;

    /// Removes each matching entry directory recursively. Successful removals
    /// are listed in `removed`; per-entry deletion failures are listed in
    /// `failed` with their OS error. Matching entries are loaded before any
    /// deletion occurs. Returned entries have empty bodies.
    /// @throws Metadata_Error If any of the first MAX_HEADER_LINES lines exceeds
    /// MAX_HEADER_LINE_BYTES, regardless of whether the body is loaded.
    /// @throws mado::common::Match_Error If a glob comparison exhausts its step budget.
    /// @throws std::bad_variant_access If an Any comparison has neither
    /// a numeric nor a string value.
    /// @throws std::runtime_error If opening or advancing directory iteration,
    /// inspecting a directory entry, or reading an entry fails, or if an entry's path
    /// or modification time cannot be converted during loading or matching.
    Remove_Result remove(const mado::query::Ast_Node *filter) const;

    /// Removes each matching entry directory recursively. Successful removals
    /// are listed in `removed`; per-entry deletion failures are listed in
    /// `failed` with their OS error. Matching entries are loaded before any
    /// deletion occurs. Loading and filtering use `worker_count` threads;
    /// deletion remains sequential. Returned entries have empty bodies.
    /// @throws Repository_Error If `worker_count` is zero.
    /// @throws std::system_error If starting or joining a worker thread fails.
    /// @throws Metadata_Error If any of the first MAX_HEADER_LINES lines exceeds
    /// MAX_HEADER_LINE_BYTES, regardless of whether the body is loaded.
    /// @throws mado::common::Match_Error If a glob comparison exhausts its step budget.
    /// @throws std::bad_variant_access If an Any comparison has neither
    /// a numeric nor a string value.
    /// @throws std::runtime_error If opening or advancing directory iteration,
    /// inspecting a directory entry, or reading an entry fails, or if an entry's path
    /// or modification time cannot be converted during loading or matching.
    Remove_Result remove(const mado::query::Ast_Node *filter, size_t worker_count) const;

    /// Removes each matching entry directory recursively when `should_remove`
    /// returns true. The callback is called once for each matching entry before
    /// deletion; entries declined by the callback are omitted from the result.
    /// Successful removals are listed in `removed`; per-entry deletion failures
    /// are listed in `failed` with their OS error. Matching entries are loaded
    /// before any deletion occurs. Callback and returned entries have empty bodies.
    /// @throws Any exception thrown by `should_remove`.
    /// @throws Metadata_Error If any of the first MAX_HEADER_LINES lines exceeds
    /// MAX_HEADER_LINE_BYTES, regardless of whether the body is loaded.
    /// @throws mado::common::Match_Error If a glob comparison exhausts its step budget.
    /// @throws std::bad_variant_access If an Any comparison has neither
    /// a numeric nor a string value.
    /// @throws std::runtime_error If opening or advancing directory iteration,
    /// inspecting a directory entry, or reading an entry fails, or if an entry's path
    /// or modification time cannot be converted during loading or matching.
    Remove_Result remove(
        const mado::query::Ast_Node *filter,
        const std::function<bool(const mado::entry::Entry &)> &should_remove) const;

    /// Removes each matching entry directory recursively when `should_remove`
    /// returns true. The callback is called once for each matching entry before
    /// deletion; entries declined by the callback are omitted from the result.
    /// Successful removals are listed in `removed`; per-entry deletion failures
    /// are listed in `failed` with their OS error. Matching entries are loaded
    /// before any deletion occurs. Loading and filtering use
    /// `worker_count` threads; callbacks and deletion remain sequential.
    /// Callback and returned entries have empty bodies.
    /// @throws Repository_Error If `worker_count` is zero.
    /// @throws std::system_error If starting or joining a worker thread fails.
    /// @throws Any exception thrown by `should_remove`.
    /// @throws Metadata_Error If any of the first MAX_HEADER_LINES lines exceeds
    /// MAX_HEADER_LINE_BYTES, regardless of whether the body is loaded.
    /// @throws mado::common::Match_Error If a glob comparison exhausts its step budget.
    /// @throws std::bad_variant_access If an Any comparison has neither
    /// a numeric nor a string value.
    /// @throws std::runtime_error If opening or advancing directory iteration,
    /// inspecting a directory entry, or reading an entry fails, or if an entry's path
    /// or modification time cannot be converted during loading or matching.
    Remove_Result remove(
        const mado::query::Ast_Node *filter,
        const std::function<bool(const mado::entry::Entry &)> &should_remove,
        size_t worker_count) const;

    /// Creates and returns an entry with a directory name based on the current
    /// UTC time in YYYYMMDD-HHMMSS, optionally followed by `suffix`. Uses the
    /// built-in task template unless `template_name` selects a file from the
    /// repository's templates directory. Template lookup tries MARKDOWN_EXTENSIONS
    /// in order; the new main file always uses the first extension.
    /// The returned entry has an empty body().
    /// @throws Repository_Error If the suffix or template name is invalid,
    /// the requested template is unavailable, the entry path already exists,
    /// or the entry file is missing or non-regular when loaded.
    /// @throws Metadata_Error If a written entry exceeds the metadata header line
    /// limit when loaded. Cleanup of its new file and directory is attempted.
    /// @throws mado::entry::Entry_Error If the entry's creation or modification
    /// timestamp is invalid when loaded.
    /// @throws std::runtime_error If reading or converting the current time fails,
    /// or if a filesystem, I/O, path conversion, or UTC conversion error occurs
    /// while reading the template or creating or loading the entry.
    mado::entry::Entry create(
        const std::string &suffix = "",
        const std::optional<std::string> &template_name = std::nullopt) const;

    /// Calls `action` with each matching entry by value, stopping if it returns
    /// false. Full MAIN.md text is retained only when `load_body` is true.
    /// Body comparisons read text for filtering but discard it before calling
    /// `action` when `load_body` is false.
    /// Each entry's type, mtime and contents come from the same opened file
    /// object, even if its path is replaced. Concurrent writes to that object
    /// are not isolated from reads.
    /// Invalid entries are skipped, except oversized metadata header lines.
    /// The stored main filename must have ENTRY_FILE_STEM and a suffix from
    /// MARKDOWN_EXTENSIONS, including case. The first regular file in suffix
    /// order is used when multiple supported files exist.
    /// If `action` throws Repository_Error
    /// or mado::entry::Entry_Error, iteration continues with the next entry.
    /// @throws std::bad_function_call If `action` is empty and an entry matches.
    /// @throws Metadata_Error If any of the first MAX_HEADER_LINES lines exceeds
    /// MAX_HEADER_LINE_BYTES, regardless of whether the body is loaded.
    /// @throws mado::common::Match_Error If a glob comparison exhausts its step budget.
    /// @throws std::bad_variant_access If an Any comparison has neither
    /// a numeric nor a string value.
    /// @throws std::runtime_error If opening or advancing directory iteration,
    /// inspecting a directory entry, or reading an entry fails, or if an entry's path
    /// or modification time cannot be converted during loading or matching.
    /// @throws ... Any other exception thrown by `action`.
    void for_each_matching(const mado::query::Ast_Node *filter,
                           std::function<bool(mado::entry::Entry)> action,
                           bool load_body = false) const;

    /// Writes a sorted modification-time index for regular, non-symlink entry
    /// files and returns the destination path. An empty `file` selects the
    /// default index path in the repository root. Writes to a temporary file beside
    /// the destination and replaces it only after the complete file is closed.
    /// A failed write or replacement preserves the previous index. Replacement
    /// replaces a destination symlink itself, without modifying its target.
    /// This does not guarantee durability across power loss.
    /// @throws Repository_Error If the destination would overwrite an entry file,
    /// an entry identifier is invalid, or a modification time is outside the
    /// index format's range, or an existing destination is not a regular file.
    /// @throws std::runtime_error If resolving the destination, inspecting
    /// entries, converting an entry path, creating temporary storage, writing the
    /// index, or replacing the destination fails.
    std::filesystem::path dump_mtimes(const std::filesystem::path &file = {}) const;

    /// Restores entry file modification times from the index and returns its
    /// path. If `file` is empty, searches the supported index filenames in
    /// order. Missing entry files and symlinked entries or files are skipped
    /// unless `strict` is true. With `keep_newer`, existing mtimes later than
    /// the indexed time are preserved.
    /// @throws Repository_Error If the index header is unreadable or invalid,
    /// a record is invalid, a timestamp is outside the filesystem clock's range,
    /// or the index or an entry file is non-regular. Index symlinks to regular
    /// files are accepted. In strict mode, also throws for entries
    /// that would otherwise be skipped.
    /// @throws std::runtime_error If resolving or opening the index, reading
    /// its records, inspecting entry paths, or accessing modification times fails.
    std::filesystem::path restore_mtimes(const std::filesystem::path &file = {}, bool strict = false,
                        bool keep_newer = false) const;

    /// Returns the absolute path of this repository's MADO directory.
    const std::filesystem::path &root() const { return root_; }

  private:
    explicit Repository(std::filesystem::path root) : root_(std::move(root)) {}

    // Load one entry from MADO/<timestamp>/MAIN.md.
    mado::entry::Entry load_one(const std::filesystem::path &entry_dir, bool load_body) const;

    std::filesystem::path root_;
};

} // namespace mado::repository
