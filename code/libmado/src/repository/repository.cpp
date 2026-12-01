#include <mado/repository/repository.hpp>

#include <mado/common/text_utils.hpp>
#include <mado/common/thread_group.hpp>
#include <mado/common/time_utils.hpp>
#include <mado/interpreter/interpreter.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <exception>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <latch>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <streambuf>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace mado::repository {

namespace {

constexpr const char *MTIMES_HEADER = "mado-mtimes-v1 unix-nanoseconds";

constexpr const char *INVALID_PATH_CHARS = "/\\:\r\n";

constexpr std::string_view NAME_PREFIX = "- NAME:";

constexpr std::string_view PRIORITY_PREFIX = "- PRIORITY:";

constexpr std::string_view TAGS_PREFIX = "- TAGS:";

constexpr std::string_view STATUS_PREFIX = "- STATUS:";

constexpr std::string_view DEADLINE_PREFIX = "- DEADLINE:";

const size_t MAX_PRIORITY_DIGITS = std::to_string(mado::entry::MAX_PRIORITY).size();

const std::string INVALID_SUFFIX_CHARS = std::string(INVALID_PATH_CHARS) + '.';

const std::string NOTE_TEMPLATE_FILE = std::string("note") + MARKDOWN_EXTENSIONS[0];
const std::string TASK_TEMPLATE_FILE = std::string("task") + MARKDOWN_EXTENSIONS[0];

const std::string TASK_TEMPLATE = std::string(NAME_PREFIX) + "\n" +
                                  std::string(PRIORITY_PREFIX) + "\n" + std::string(TAGS_PREFIX) + "\n" +
                                  std::string(STATUS_PREFIX) + "\n" + std::string(DEADLINE_PREFIX) + "\n";
const std::string NOTE_TEMPLATE = std::string(NAME_PREFIX) + "\n" + std::string(TAGS_PREFIX) + "\n";

template <typename Duration>
auto file_time_to_sys(std::chrono::time_point<std::filesystem::file_time_type::clock, Duration> time) {
#ifdef _MSC_VER
    // MSVC's file clock provides to_utc/from_utc rather than to_sys/from_sys.
    return std::chrono::clock_cast<std::chrono::system_clock>(time);
#else
    return std::filesystem::file_time_type::clock::to_sys(time);
#endif
}

template <typename Duration>
auto file_time_from_sys(std::chrono::sys_time<Duration> time) {
#ifdef _MSC_VER
    return std::chrono::clock_cast<std::filesystem::file_time_type::clock>(time);
#else
    return std::filesystem::file_time_type::clock::from_sys(time);
#endif
}

std::string describe_invalid_chars(std::string_view chars) {
    std::string result;

    for (char c : chars) {
        if (!result.empty())
            result += ", ";

        result += '\'';
        switch (c) {
        case '\r':
            result += "\\r";
            break;
        case '\n':
            result += "\\n";
            break;
        case '\\':
            result += "\\\\";
            break;
        case '\'':
            result += "\\'";
            break;
        default:
            result += c;
            break;
        }
        result += '\'';
    }

    return result;
}

std::optional<std::filesystem::path> find_templates(const std::filesystem::path &root) {
    for (const auto *name : TEMPLATE_DIR_NAMES) {
        auto dir = root / name;
        if (std::filesystem::is_directory(dir))
            return dir;
    }
    return std::nullopt;
}

// Check the stored spelling even on case-insensitive filesystems.
bool has_exact_filename(const std::filesystem::path &path) {
    for (const auto &entry : std::filesystem::directory_iterator(path.parent_path())) {
        if (entry.path().filename() == path.filename())
            return true;
    }
    return false;
}

// Resolve supported suffixes in declaration order, preserving exact spelling.
std::optional<std::filesystem::path> find_markdown_file(
    const std::filesystem::path &directory, const std::string &stem, bool exact = false) {
    for (const auto *extension : MARKDOWN_EXTENSIONS) {
        const auto path = directory / (stem + extension);
        if (std::filesystem::is_regular_file(path) && (!exact || has_exact_filename(path)))
            return path;
    }
    return std::nullopt;
}

// Owns the checked file object and buffers reads without reopening its path.
class Regular_File : public std::streambuf {
  public:
    explicit Regular_File(const std::filesystem::path &path, [[maybe_unused]] bool text_mode = false,
                          bool checked_regular = false)
        : path_(path) {
        if (!checked_regular && !std::filesystem::is_regular_file(path_))
            throw Repository_Error("Missing regular file " + path_.string());

#ifdef _WIN32
        descriptor_.value = _wopen(path_.c_str(), _O_RDONLY | (text_mode ? _O_TEXT : _O_BINARY) | _O_NOINHERIT);
#else
        // A FIFO substituted after the preliminary check must not block open().
        descriptor_.value = ::open(path_.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
#endif
        if (descriptor_.value < 0) {
            const int error = errno;
            if (error == ENOENT || error == ENOTDIR)
                throw Repository_Error("Missing regular file " + path_.string());
            fail("Cannot open", std::error_code(error, std::generic_category()));
        }

#ifdef _WIN32
        const auto handle = reinterpret_cast<HANDLE>(_get_osfhandle(descriptor_.value));
        SetLastError(ERROR_SUCCESS);
        const DWORD type = GetFileType(handle);
        const DWORD type_error = GetLastError();
        if (type == FILE_TYPE_UNKNOWN && type_error != ERROR_SUCCESS)
            fail("Cannot inspect", std::error_code(type_error, std::system_category()));
        if (type != FILE_TYPE_DISK)
            throw Repository_Error("Missing regular file " + path_.string());

        BY_HANDLE_FILE_INFORMATION information{};
        if (!GetFileInformationByHandle(handle, &information))
            fail("Cannot stat", std::error_code(GetLastError(), std::system_category()));
        if (information.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            throw Repository_Error("Missing regular file " + path_.string());

        constexpr uint64_t windows_ticks_per_second = 10000000;
        constexpr int64_t windows_epoch_seconds = 11644473600;
        const uint64_t ticks = (uint64_t{information.ftLastWriteTime.dwHighDateTime} << 32) |
                              information.ftLastWriteTime.dwLowDateTime;
        mtime_ = static_cast<std::time_t>(static_cast<int64_t>(ticks / windows_ticks_per_second) -
                                          windows_epoch_seconds);
#else
        struct stat information{};
        if (fstat(descriptor_.value, &information) != 0)
            fail("Cannot stat", std::error_code(errno, std::generic_category()));
        if (!S_ISREG(information.st_mode))
            throw Repository_Error("Missing regular file " + path_.string());

        mtime_ = information.st_mtime;
#ifdef __APPLE__
        const auto nanoseconds = std::chrono::nanoseconds(information.st_mtimespec.tv_nsec);
#else
        const auto nanoseconds = std::chrono::nanoseconds(information.st_mtim.tv_nsec);
#endif
        // Preserve the previous system_clock truncation before flooring seconds:
        // on a microsecond clock, -1 ns was represented as the Unix epoch.
        const auto until_next_second = std::chrono::seconds(1) - nanoseconds;
        if (mtime_ < 0 && std::chrono::duration_cast<std::chrono::system_clock::duration>(
                              until_next_second) == std::chrono::system_clock::duration::zero())
            ++mtime_;
#endif
    }

    Regular_File(const Regular_File &) = delete;
    Regular_File &operator=(const Regular_File &) = delete;

    std::time_t mtime() const { return mtime_; }

    std::string_view read_block() {
        if (eof_)
            return {};

#ifdef _WIN32
        const auto count = _read(descriptor_.value, buffer_.data(), static_cast<unsigned>(buffer_.size()));
#else
        const auto count = ::read(descriptor_.value, buffer_.data(), buffer_.size());
#endif
        if (count < 0)
            fail("Cannot read", std::error_code(errno ? errno : EIO, std::generic_category()));

        eof_ = count == 0;
        return {buffer_.data(), static_cast<size_t>(count)};
    }

    bool read_header_line(std::string_view &line, std::string &storage,
                          int line_number, std::string *body) {
        storage.clear();

        for (;;) {
            if (pending_.empty()) {
                pending_ = read_block();
                if (body)
                    body->append(pending_);

                if (pending_.empty()) {
                    if (storage.size() > MAX_HEADER_LINE_BYTES)
                        header_too_long(line_number);
                    line = storage;
                    return !line.empty();
                }
            }

            const auto newline = pending_.find('\n');
            const auto part = pending_.substr(0, newline);
            const auto length = storage.size() + part.size();
            const bool terminated = newline != std::string_view::npos;
            const bool trailing_cr = !part.empty() ? part.back() == '\r'
                                                  : !storage.empty() && storage.back() == '\r';
            // A CR at the limit is provisional until the next byte is known.
            if (length > MAX_HEADER_LINE_BYTES &&
                !(length == MAX_HEADER_LINE_BYTES + 1 && trailing_cr))
                header_too_long(line_number);

            if (terminated) {
                if (storage.empty()) {
                    line = part;
                } else {
                    storage.append(part);
                    line = storage;
                }
                pending_.remove_prefix(newline + 1);
                return true;
            }

            storage.append(part);
            pending_ = {};
        }
    }

  protected:
    int_type underflow() override {
        const auto block = read_block();
        if (block.empty())
            return traits_type::eof();

        setg(buffer_.data(), buffer_.data(), buffer_.data() + block.size());
        return traits_type::to_int_type(*gptr());
    }

  private:
    [[noreturn]] void fail(const char *operation, const std::error_code &error) const {
        throw std::runtime_error(std::string(operation) + " " + path_.string() + ": " + error.message());
    }

    [[noreturn]] void header_too_long(int line_number) const {
        throw Metadata_Error("Metadata line " + std::to_string(line_number) + " exceeds " +
                             std::to_string(MAX_HEADER_LINE_BYTES) + " bytes in " + path_.string());
    }

    struct File_Descriptor {
        int value = -1;

        ~File_Descriptor() {
            if (value >= 0) {
#ifdef _WIN32
                _close(value);
#else
                ::close(value);
#endif
            }
        }
    };

    static constexpr size_t buffer_bytes = 8192;
    std::filesystem::path path_;
    File_Descriptor descriptor_;
    std::array<char, buffer_bytes> buffer_;
    std::string_view pending_;
    std::time_t mtime_{};
    bool eof_ = false;
};

std::string_view trim_view(std::string_view text) {
    constexpr std::string_view whitespace = " \t\r\n";
    const auto start = text.find_first_not_of(whitespace);
    if (start == std::string_view::npos)
        return {};

    const auto end = text.find_last_not_of(whitespace);
    return text.substr(start, end - start + 1);
}

void write_default_template(const std::filesystem::path &path, const std::string &content) {
    {
        const auto status = std::filesystem::symlink_status(path);
        if (status.type() != std::filesystem::file_type::not_found) {
            if (!std::filesystem::is_regular_file(path))
                throw Repository_Error("Cannot write template " + path.string() +
                                       ": missing regular file");

            Regular_File file(path);
            std::istream in(&file);
            in.exceptions(std::ios::badbit);
            if (std::string(std::istreambuf_iterator<char>(in), {}) == content)
                return;
        }
    }
    // Reserve a unique sibling directory, as for the mtime index, so
    // concurrent writers never share a temporary file.
    constexpr std::string_view temp_prefix = ".mado-template-";
    constexpr const char *temp_file = "template";
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    std::filesystem::path temporary_dir;
    for (uint64_t attempt = 0;; ++attempt) {
        temporary_dir = path.parent_path() /
            (std::string(temp_prefix) + std::to_string(stamp) + "-" + std::to_string(attempt));
        std::error_code error;
        const bool created = std::filesystem::create_directory(temporary_dir, error);
        if (error)
            throw std::filesystem::filesystem_error("Cannot write template: create temporary directory",
                                                    path, temporary_dir, error);
        if (created)
            break;
    }

    try {
        const auto temporary = temporary_dir / temp_file;
        std::ofstream out(temporary, std::ios::binary);
        out << content;
        out.close();
        if (!out) {
            const auto error = std::error_code(errno, std::generic_category());
            throw std::runtime_error("Cannot write template " + path.string() +
                                     ": " + error.message());
        }

#ifdef _WIN32
        // std::filesystem::rename does not replace existing files on Windows.
        if (!MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING))
            throw std::filesystem::filesystem_error("Cannot write template: replace", temporary,
                path, std::error_code(GetLastError(), std::system_category()));
#else
        std::error_code error;
        std::filesystem::rename(temporary, path, error);
        if (error)
            throw std::filesystem::filesystem_error("Cannot write template: replace", temporary,
                                                    path, error);
#endif
    } catch (...) {
        std::error_code error;
        std::filesystem::remove_all(temporary_dir, error);
        throw;
    }

    std::error_code error;
    std::filesystem::remove(temporary_dir, error);
}

std::vector<std::string> split_tags(std::string_view text) {
    if (text.empty())
        return {""};

    std::vector<std::string> tags;
    std::unordered_set<std::string_view> seen;

    for (;;) {
        const auto separator = text.find(',');
        const auto tag = trim_view(text.substr(0, separator));
        if (seen.insert(tag).second)
            tags.emplace_back(tag);

        if (separator == std::string_view::npos)
            break;
        text.remove_prefix(separator + 1);
    }

    return tags;
}

// Parses "0".."999" into uint16_t. Returns std::nullopt on any error.
std::optional<uint16_t> parse_priority(std::string_view text) {
    if (text.empty() || text.size() > MAX_PRIORITY_DIGITS)
        return std::nullopt;

    uint16_t priority = 0;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), priority);
    if (result.ec != std::errc{} || result.ptr != text.data() + text.size() ||
        priority > mado::entry::MAX_PRIORITY)
        return std::nullopt;

    return priority;
}

bool is_repository_directory(const std::filesystem::path &path, std::error_code &error) {
    if (!std::filesystem::is_directory(path, error))
        return false;

    // Inspect the stored name since a path lookup can ignore case.
    const auto name = path.filename();
    const std::filesystem::directory_iterator end;
    for (std::filesystem::directory_iterator entry(path.parent_path(), error);
         !error && entry != end; entry.increment(error)) {
        if (entry->path().filename() == name)
            return true;
    }

    return false;
}

} // namespace

std::optional<Repository> Repository::open(const std::filesystem::path &from) {
    std::error_code ec;

    std::filesystem::path dir = std::filesystem::absolute(from, ec);
    if (ec)
        return std::nullopt;

    if (!std::filesystem::is_directory(dir, ec))
        dir = dir.parent_path();

    while (!dir.empty()) {
        if (auto repository = open_at(dir))
            return repository;

        auto parent = dir.parent_path();
        if (parent == dir)
            break;
        dir = parent;
    }

    return std::nullopt;
}

std::optional<Repository> Repository::open_at(const std::filesystem::path &parent) {
    std::error_code error;
    const auto absolute_parent = std::filesystem::absolute(parent, error);
    if (error)
        return std::nullopt;

    auto candidate = absolute_parent / ENTRY_DIR;
    if (!is_repository_directory(candidate, error))
        return std::nullopt;

    return Repository(std::move(candidate));
}

Repository Repository::init(const std::filesystem::path &where, bool force) {
    std::error_code ec;

    const auto abs_where = std::filesystem::absolute(where, ec);
    if (ec)
        throw std::runtime_error("Cannot resolve path " + where.string() + ": " + ec.message());

    auto mado_dir = abs_where / ENTRY_DIR;
    if (!force && !std::filesystem::exists(mado_dir)) {
        if (auto repo = open(abs_where))
            mado_dir = repo->root();
    }

    if (!std::filesystem::create_directory(mado_dir) && !is_repository_directory(mado_dir, ec)) {
        if (ec)
            throw std::filesystem::filesystem_error("Cannot inspect repository directory", mado_dir, ec);
        throw Repository_Error("Cannot initialize " + mado_dir.string() +
                               ": directory exists with different casing (case-insensitive FS?)");
    }

    const auto templates = find_templates(mado_dir).value_or(mado_dir / TEMPLATE_DIR_NAMES[0]);
    std::filesystem::create_directory(templates);
    write_default_template(templates / NOTE_TEMPLATE_FILE, NOTE_TEMPLATE);
    write_default_template(templates / TASK_TEMPLATE_FILE, TASK_TEMPLATE);
    return Repository(mado_dir);
}

std::vector<mado::entry::Entry> Repository::find(
    const mado::query::Ast_Node *filter, bool load_body) const {

    return find(filter, load_body, DEFAULT_WORKER_COUNT);
}

std::vector<mado::entry::Entry> Repository::find(
    const mado::query::Ast_Node *filter, bool load_body, size_t worker_count) const {

    if (worker_count == 0)
        throw Repository_Error("Worker count must be at least " + std::to_string(DEFAULT_WORKER_COUNT));

    if (worker_count == DEFAULT_WORKER_COUNT) {
        std::vector<mado::entry::Entry> result;
        for_each_matching(filter, [&](mado::entry::Entry entry) {
            result.push_back(std::move(entry));
            return true;
        }, load_body);
        return result;
    }

    std::vector<std::filesystem::path> paths;
    for (const auto &dir_entry : std::filesystem::directory_iterator(root_))
        paths.push_back(dir_entry.path());

    const bool read_body = load_body ||
        mado::query::ast_uses_field(filter, mado::query::Ast_Comparison_Field::Body);
    std::vector<std::optional<mado::entry::Entry>> matches(paths.size());
    std::atomic<size_t> next_index{0};
    std::atomic<bool> stopped{false};
    const auto load_entries = [&] {
        mado::interpreter::Interpreter interp;
        try {
            while (!stopped.load(std::memory_order_relaxed)) {
                const auto index = next_index.fetch_add(1, std::memory_order_relaxed);
                if (index >= paths.size())
                    return;

                if (!std::filesystem::is_directory(paths[index]))
                    continue;

                try {
                    auto entry = load_one(paths[index], read_body);
                    if (interp.evaluate(filter, entry)) {
                        if (!load_body && read_body)
                            entry.set_body({});
                        matches[index] = std::move(entry);
                    }
                } catch (const Repository_Error &) {
                    // MAIN.md is missing or is not a regular file.
                } catch (const mado::entry::Entry_Error &) {
                    // The directory name is not a valid timestamp.
                }
            }
        } catch (...) {
            stopped.store(true, std::memory_order_relaxed);
            throw;
        }
    };

    std::latch start(1);
    std::mutex error_mutex;
    std::exception_ptr worker_error;

    // The group joins started workers before their captured state is
    // destroyed, also when loading or thread creation throws.
    mado::common::Thread_Group workers;
    try {
        for (size_t worker = 1; worker < worker_count; ++worker) {
            workers.start([&] {
                start.wait();
                try {
                    load_entries();
                } catch (...) {
                    std::lock_guard lock(error_mutex);
                    if (!worker_error)
                        worker_error = std::current_exception();
                }
            });
        }
    } catch (const std::system_error &error) {
        stopped.store(true, std::memory_order_relaxed);
        start.count_down();
        throw std::system_error(error.code(), "Cannot start entry loader for " + root_.string());
    } catch (...) {
        stopped.store(true, std::memory_order_relaxed);
        start.count_down();
        throw;
    }

    start.count_down();
    load_entries();
    workers.join();

    if (worker_error)
        std::rethrow_exception(worker_error);

    std::vector<mado::entry::Entry> result;
    for (auto &entry : matches) {
        if (entry)
            result.push_back(std::move(*entry));
    }
    return result;
}

Remove_Result Repository::remove(const mado::query::Ast_Node *filter) const {
    return remove(filter, DEFAULT_WORKER_COUNT);
}

Remove_Result Repository::remove(const mado::query::Ast_Node *filter, size_t worker_count) const {
    return remove(filter, [](const mado::entry::Entry &) { return true; }, worker_count);
}

Remove_Result Repository::remove(
    const mado::query::Ast_Node *filter,
    const std::function<bool(const mado::entry::Entry &)> &should_remove) const {
    return remove(filter, should_remove, DEFAULT_WORKER_COUNT);
}

Remove_Result Repository::remove(
    const mado::query::Ast_Node *filter,
    const std::function<bool(const mado::entry::Entry &)> &should_remove,
    size_t worker_count) const {

    auto entries = find(filter, false, worker_count);
    Remove_Result result;
    result.removed.reserve(entries.size());
    result.failed.reserve(entries.size());

    for (auto &entry : entries) {
        if (!should_remove(entry))
            continue;

        std::error_code error;
        std::filesystem::remove_all(entry.path().parent_path(), error);

        if (error)
            result.failed.push_back({std::move(entry), error});
        else
            result.removed.push_back(std::move(entry));
    }

    return result;
}

void Repository::for_each_matching(const mado::query::Ast_Node *filter,
                                   std::function<bool(mado::entry::Entry)> action,
                                   bool load_body) const {

    const bool read_body = load_body ||
        mado::query::ast_uses_field(filter, mado::query::Ast_Comparison_Field::Body);
    mado::interpreter::Interpreter interp;

    for (const auto &dir_entry : std::filesystem::directory_iterator(root_)) {
        if (!dir_entry.is_directory())
            continue;

        try {
            mado::entry::Entry e = load_one(dir_entry.path(), read_body);
            if (interp.evaluate(filter, e)) {
                if (!load_body && read_body)
                    e.set_body({});
                if (!action(std::move(e)))
                    return;
            }
        } catch (const Repository_Error &) {
            // MAIN.md is missing or is not a regular file.
        } catch (const mado::entry::Entry_Error &) {
            // The directory name is not a valid timestamp
        }
    }
}

mado::entry::Entry Repository::create(
    const std::string &suffix, const std::optional<std::string> &template_name) const {
    if (suffix.find_first_of(INVALID_SUFFIX_CHARS) != std::string::npos)
        throw Repository_Error("Invalid suffix '" + suffix + "': must not contain " +
                               describe_invalid_chars(INVALID_SUFFIX_CHARS));

    std::string content = TASK_TEMPLATE;
    if (template_name) {
        if (template_name->empty() || template_name->find_first_of(INVALID_PATH_CHARS) != std::string::npos ||
            template_name->find('\0') != std::string::npos)
            throw Repository_Error("Invalid template name: " + *template_name);

        const auto templates = find_templates(root_);
        if (!templates)
            throw Repository_Error("No templates directory found. Run 'mado init' to create it.");

        const auto template_path = find_markdown_file(*templates, *template_name);
        if (!template_path)
            throw Repository_Error("Template '" + *template_name +
                                   "' not found. Run 'mado init' to restore default templates.");
        const auto &path = *template_path;
        Regular_File file(path);
        std::istream in(&file);
        in.exceptions(std::ios::badbit);
        std::ostringstream buffer;
        buffer << in.rdbuf();
        if (buffer.bad() || in.bad())
            throw std::runtime_error("Cannot read template " + path.string());
        content = std::move(buffer).str();
    }

    std::string dir_name = mado::common::current_timestamp_utc();
    if (!suffix.empty())
        dir_name += suffix;

    const auto entry_dir = root_ / dir_name;
    const auto main_md = entry_dir / ENTRY_FILE;

    std::error_code ec;

    // Refuse if the directory already exists. This can happen if two
    // entries are created within the same second.
    const bool exists = std::filesystem::exists(entry_dir, ec);
    if (ec)
        throw std::runtime_error("Cannot check " + entry_dir.string() + ": " + ec.message());
    if (exists)
        throw Repository_Error("Entry " + dir_name + " already exists; try again in a second");

    // Create MADO/<timestamp>/.
    const bool created = std::filesystem::create_directory(entry_dir, ec);
    if (ec)
        throw std::runtime_error("Cannot create " + entry_dir.string() + ": " + ec.message());
    if (!created)
        throw Repository_Error("Entry " + dir_name + " already exists; try again in a second");

    std::ofstream out(main_md, std::ios::binary);
    out << content;
    out.close();
    if (!out) {
        std::filesystem::remove(main_md, ec);
        std::filesystem::remove(entry_dir, ec);
        throw std::runtime_error("Cannot write " + main_md.string());
    }

    try {
        return load_one(entry_dir, false);
    } catch (const Metadata_Error &) {
        std::filesystem::remove(main_md, ec);
        std::filesystem::remove(entry_dir, ec);
        throw;
    }
}

// Loads one entry from MADO/<timestamp>/.
//
// The entry directory name must be a valid timestamp; otherwise
// set_time throws Entry_Error. The directory must contain a regular
// file named MAIN.md, otherwise Repository_Error is thrown.
//
// The entry's TIME is taken from the directory name and MTIME from
// the modification time of MAIN.md.
//
// MAIN.md is parsed as a header of "- KEY: value" lines, at most
// MAX_HEADER_LINES of them. Only the first occurrence of each known
// field (NAME, TAGS, STATUS, PRIORITY, DEADLINE) is used; later
// duplicates are ignored. Unknown keys and lines that do not start
// with "- " are skipped. Invalid values (e.g. non-numeric PRIORITY,
// malformed DEADLINE) are ignored, and the field keeps its default.
//
// Errors:
//   - Repository_Error: MAIN.md is missing or is not a regular file.
//   - Metadata_Error: a metadata header line exceeds MAX_HEADER_LINE_BYTES.
//   - std::runtime_error: an I/O operation on MAIN.md failed.
//   - Entry_Error: the directory name is not a valid timestamp.
mado::entry::Entry Repository::load_one(const std::filesystem::path &entry_dir,
                                               bool load_body) const {
    mado::entry::Entry e;

    auto main_md = find_markdown_file(entry_dir, ENTRY_FILE_STEM, true);
    if (!main_md)
        throw Repository_Error("Missing regular file " + (entry_dir / ENTRY_FILE).string());

    // Selection already checked the path; inspect the opened object again below.
    Regular_File file(*main_md, true, true);

    // Time comes from the directory name.
    std::string dir_name = entry_dir.filename().string();

    // Allow suffixes in dir names after timestamp part.
    if (dir_name.size() > 15)
        dir_name.resize(15);

    // Old format uses 'T' as the date/time separator - accept it too.
    if (dir_name.size() > 8 && dir_name[8] == 'T')
        dir_name[8] = '-';

    e.set_time(dir_name); // exception if not valid timestamp

    // Type, modification time and contents all refer to the same opened object.
    e.set_mtime(mado::common::format_timestamp_utc(file.mtime()));

    e.set_path(std::move(*main_md));

    std::string body;
    std::string line_storage;
    std::string_view line;
    int line_number = 0;

    bool has_name = false;
    bool has_tags = false;
    bool has_status = false;
    bool has_priority = false;
    bool has_deadline = false;

    while (line_number < MAX_HEADER_LINES) {
        if (!file.read_header_line(line, line_storage, line_number + 1, load_body ? &body : nullptr))
            break;

        ++line_number;

        const auto header = trim_view(line);
        if (header.empty())
            continue;

        if (!has_name && header.starts_with(NAME_PREFIX)) {
            e.set_name(std::string(trim_view(header.substr(NAME_PREFIX.size()))));
            has_name = true;
        } else if (!has_tags && header.starts_with(TAGS_PREFIX)) {
            e.set_tags(split_tags(trim_view(header.substr(TAGS_PREFIX.size()))));
            has_tags = true;
        } else if (!has_status && header.starts_with(STATUS_PREFIX)) {
            e.set_status(std::string(trim_view(header.substr(STATUS_PREFIX.size()))));
            has_status = true;
        } else if (!has_priority && header.starts_with(PRIORITY_PREFIX)) {
            if (auto priority = parse_priority(trim_view(header.substr(PRIORITY_PREFIX.size()))))
                e.set_priority(*priority);
            has_priority = true;
        } else if (!has_deadline && header.starts_with(DEADLINE_PREFIX)) {
            std::string deadline(trim_view(header.substr(DEADLINE_PREFIX.size())));
            if (mado::common::is_timestamp(deadline))
                e.set_deadline(std::move(deadline));
            has_deadline = true;
        }
    }

    if (load_body) {
        for (auto block = file.read_block(); !block.empty(); block = file.read_block())
            body.append(block);

        e.set_body(std::move(body));
    }

    return e;
}

std::filesystem::path Repository::dump_mtimes(const std::filesystem::path &file) const {
    const auto destination = std::filesystem::absolute(
        file.empty() ? root_ / MTIMES_FILE_NAMES[0] : file);
    const auto destination_status = std::filesystem::symlink_status(destination);
    if (destination_status.type() != std::filesystem::file_type::not_found &&
        !std::filesystem::is_regular_file(destination))
        throw Repository_Error("Missing regular file " + destination.string());

    std::vector<std::pair<std::string, int64_t>> records;

    for (const auto &dir : std::filesystem::directory_iterator(root_)) {
        if (dir.is_symlink() || !dir.is_directory())
            continue;

        const auto main = find_markdown_file(dir.path(), ENTRY_FILE_STEM, true)
                              .value_or(dir.path() / ENTRY_FILE);

        if (std::filesystem::is_symlink(main) || !std::filesystem::is_regular_file(main) ||
            !has_exact_filename(main))
            continue;

        // Check that the dump destination does not refer to any entry's MAIN.md.
        if (std::filesystem::exists(destination) && std::filesystem::equivalent(destination, main))
            throw Repository_Error("Mtime index cannot overwrite entry " + main.string());

        // Check whether mtime fits the index format. The index stores time as
        // a signed 64-bit count of nanoseconds since the Unix epoch (int64_t).
        const auto file_time = std::filesystem::last_write_time(main);
        const auto wide_time = file_time_to_sys(
            std::chrono::time_point<std::filesystem::file_time_type::clock,
                                    std::chrono::duration<long double>>{file_time});
        const auto unix_ticks = std::chrono::duration<long double, std::nano>(
                                    wide_time.time_since_epoch())
                                    .count();
        if (unix_ticks <= static_cast<long double>(std::numeric_limits<int64_t>::lowest()) ||
            unix_ticks >= static_cast<long double>(std::numeric_limits<int64_t>::max()))
            throw Repository_Error("Mtime outside index range for " + main.string());

        const auto time = file_time_to_sys(file_time);

        const auto id = dir.path().filename().string();
        if (id.find_first_of(INVALID_PATH_CHARS) != std::string::npos)
            throw Repository_Error("Invalid entry identifier " + dir.path().string());

        records.emplace_back(id,
                             std::chrono::duration_cast<std::chrono::nanoseconds>(time.time_since_epoch()).count());
    }

    std::sort(records.begin(), records.end());

    // Reserve a unique sibling directory so concurrent writers never share a
    // temporary file. Keeping it beside the destination permits atomic rename.
    constexpr std::string_view temp_prefix = ".mado-mtimes-";
    constexpr const char *temp_file = "index";
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    std::filesystem::path temporary_dir;
    for (uint64_t attempt = 0;; ++attempt) {
        temporary_dir = destination.parent_path() /
            (std::string(temp_prefix) + std::to_string(stamp) + "-" + std::to_string(attempt));
        std::error_code error;
        const bool created = std::filesystem::create_directory(temporary_dir, error);
        if (error)
            throw std::filesystem::filesystem_error("Cannot write mtime index: create temporary directory",
                                                    destination, temporary_dir, error);
        if (created)
            break;
    }

    try {
        const auto temporary = temporary_dir / temp_file;
        std::ofstream out(temporary, std::ios::binary);
        out << MTIMES_HEADER << '\n';

        for (const auto &[id, time] : records)
            out << std::quoted(id) << '\t' << time << '\n';

        out.close();
        if (!out) {
            const auto error = std::error_code(errno, std::generic_category());
            throw std::runtime_error("Cannot write mtime index " + temporary.string() +
                                     ": " + error.message());
        }

#ifdef _WIN32
        // std::filesystem::rename does not replace existing files on Windows.
        if (!MoveFileExW(temporary.c_str(), destination.c_str(), MOVEFILE_REPLACE_EXISTING))
            throw std::filesystem::filesystem_error("Cannot replace mtime index", temporary,
                destination, std::error_code(GetLastError(), std::system_category()));
#else
        std::filesystem::rename(temporary, destination);
#endif
    } catch (...) {
        std::error_code error;
        std::filesystem::remove_all(temporary_dir, error);
        throw;
    }

    std::error_code error;
    std::filesystem::remove(temporary_dir, error);

    return destination;
}

std::filesystem::path Repository::restore_mtimes(const std::filesystem::path &file, bool strict, bool keep_newer) const {
    auto source = std::filesystem::absolute(
        file.empty() ? root_ / MTIMES_FILE_NAMES[0] : file);

    if (file.empty()) {
        for (const auto *name : MTIMES_FILE_NAMES) {
            const auto candidate = root_ / name;
            if (std::filesystem::is_regular_file(candidate)) {
                source = candidate;
                break;
            }
        }
    }

    if (!std::filesystem::is_regular_file(source))
        throw Repository_Error("Cannot read mtime index " + source.string() + ": missing regular file");

    Regular_File index_file(source);
    std::istream in(&index_file);
    in.exceptions(std::ios::badbit);

    std::string line;
    if (!std::getline(in, line) || line != MTIMES_HEADER)
        throw Repository_Error("Invalid mtime index header in " + source.string());

    std::vector<std::pair<std::filesystem::path, std::filesystem::file_time_type>> records;
    std::unordered_set<std::string> seen;

    while (std::getline(in, line)) {
        std::istringstream row(line);
        std::string id;
        int64_t ticks;
        if (
            // Read the entry ID into id and its modification time into ticks.
            !(row >> std::quoted(id) >> ticks) || !(row >> std::ws).eof() ||
            // Validate the entry ID.
            id.empty() || id == "." || id == ".." ||
            id.find_first_of(INVALID_PATH_CHARS) != std::string::npos ||
            // Has this ID already appeared?
            !seen.insert(id).second)
            throw Repository_Error("Invalid mtime index record in " + source.string());

        const auto dir = root_ / id;
        const auto main = find_markdown_file(dir, ENTRY_FILE_STEM, true).value_or(dir / ENTRY_FILE);

        // last_write_time follows symlinks and would modify the target file.
        // Skip symlinks by default and report them in strict mode.
        if (std::filesystem::is_symlink(dir) || std::filesystem::is_symlink(main)) {
            if (strict)
                throw Repository_Error("Invalid symbolic link entry " + main.string());
            continue;
        }

        if (!std::filesystem::exists(main) && !strict)
            continue;
        if (!std::filesystem::is_regular_file(main) || !has_exact_filename(main))
            throw Repository_Error("Missing regular entry file " + main.string());

        // Check whether the entry's modification time fits the current system's
        // file clock.
        using File_Duration = std::filesystem::file_time_type::duration;
        const auto wide_time = file_time_from_sys(
            std::chrono::sys_time<std::chrono::duration<long double>>{
                std::chrono::duration<long double>{std::chrono::nanoseconds{ticks}}});
        const auto native_ticks = std::chrono::duration<long double, File_Duration::period>(
                                      wide_time.time_since_epoch())
                                      .count();
        if (native_ticks <= static_cast<long double>(std::numeric_limits<File_Duration::rep>::lowest()) ||
            native_ticks >= static_cast<long double>(std::numeric_limits<File_Duration::rep>::max()))
            throw Repository_Error("Mtime outside filesystem clock range in " + source.string());

        const auto time = file_time_from_sys(
            std::chrono::time_point_cast<File_Duration>(
                std::chrono::sys_time<std::chrono::nanoseconds>{std::chrono::nanoseconds{ticks}}));

        // Save the entry's file path and its new modification time.
        records.emplace_back(main, time);
    }

    if (in.bad())
        throw std::runtime_error("Cannot read mtime index " + source.string());

    // Update modification times.
    for (const auto &[main, time] : records) {
        if (keep_newer && std::filesystem::last_write_time(main) > time)
            continue;

        std::filesystem::last_write_time(main, time);
    }

    return source;
}

} // namespace mado::repository
