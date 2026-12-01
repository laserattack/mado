#include "test_utils.hpp"

#include <mado/common/text_utils.hpp>
#include <mado/query/ast.hpp>
#include <mado/query/lexer.hpp>
#include <mado/query/parser.hpp>
#include <mado/repository/repository.hpp>

#include <algorithm>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>
#include <thread>

#ifndef _WIN32
#include <csignal>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <cstring>
#endif

using namespace mado::query;
using namespace mado::repository;

namespace {

class Temp_Dir {
  public:
    Temp_Dir() {
        const std::filesystem::path root(MADO_TEST_ROOT);
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        const auto prefix = ".mado-test-" + std::to_string(stamp) + "-";
        for (unsigned attempt = 0;; ++attempt) {
            path_ = root / (prefix + std::to_string(attempt));
            if (std::filesystem::create_directory(path_))
                break;
        }
    }

    Temp_Dir(const Temp_Dir &) = delete;
    Temp_Dir &operator=(const Temp_Dir &) = delete;

    ~Temp_Dir() {
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
    }

    const std::filesystem::path &path() const { return path_; }

  private:
    std::filesystem::path path_;
};

class Read_Only_Path {
  public:
    explicit Read_Only_Path(std::filesystem::path path)
        : path_(std::move(path)), permissions_(std::filesystem::status(path_).permissions()) {
        std::filesystem::permissions(path_, std::filesystem::perms::owner_write |
            std::filesystem::perms::group_write | std::filesystem::perms::others_write,
            std::filesystem::perm_options::remove);
    }

    ~Read_Only_Path() {
        std::error_code error;
        std::filesystem::permissions(path_, permissions_, error);
    }

    Read_Only_Path(const Read_Only_Path &) = delete;
    Read_Only_Path &operator=(const Read_Only_Path &) = delete;

  private:
    std::filesystem::path path_;
    std::filesystem::perms permissions_;
};

std::filesystem::path make_entry(const std::filesystem::path &repo_root,
                                 const std::string &timestamp,
                                 const std::string &content) {

    auto entry_dir = repo_root / "MADO" / timestamp;
    std::filesystem::create_directories(entry_dir);
    std::ofstream out(entry_dir / "MAIN.md");
    out << content;
    return entry_dir;
}

std::unique_ptr<Ast_Node> parse(const std::string &query) {
    Lexer lexer(query);
    auto tokens = lexer.tokenize();
    Parser parser(std::move(tokens));
    return parser.parse();
}

} // namespace

static void test_find_worker_counts() {
    Temp_Dir tmp;
    const auto repo = Repository::init(tmp.path(), true);
    constexpr size_t entry_count = 24;
    for (size_t index = 0; index < entry_count; ++index) {
        make_entry(tmp.path(), "20260101-000000 entry-" + std::to_string(index),
            index % 2 == 0 ? "- NAME: Selected\n\nneedle\n" : "- NAME: Other\n\nhaystack\n");
    }
    make_entry(tmp.path(), "invalid", "- NAME: Selected\n\nneedle\n");
    std::filesystem::create_directory(repo.root() / "20260102-000000");
    std::ofstream(repo.root() / "20260103-000000") << "regular file";

    bool correct = true;
    for (const char *query : {"all", "name = Selected", "body ~ needle", "name = Missing"}) {
        const auto ast = parse(query);
        for (bool load_body : {false, true}) {
            const auto sequential = repo.find(ast.get(), load_body);
            for (size_t workers : {size_t{1}, size_t{4}, entry_count * 2}) {
                const auto entries = repo.find(ast.get(), load_body, workers);
                correct &= entries.size() == sequential.size();
                for (size_t index = 0; index < std::min(entries.size(), sequential.size()); ++index) {
                    correct &= entries[index].path() == sequential[index].path() &&
                               entries[index].name() == sequential[index].name() &&
                               entries[index].body() == sequential[index].body() &&
                               entries[index].mtime() == sequential[index].mtime();
                }
            }
        }
    }

    test(correct && repo.find(nullptr, false, 4).size() == entry_count);
}

static void test_find_parallel_empty_or_missing_repository() {
    Temp_Dir tmp;
    const auto repo = Repository::init(tmp.path(), true);
    const auto empty = repo.find(nullptr, false, 4);
    std::filesystem::remove_all(repo.root());

    bool rejected = false;
    try {
        repo.find(nullptr, false, 4);
    } catch (const std::filesystem::filesystem_error &error) {
        rejected = error.path1() == repo.root() &&
                   error.code() == std::errc::no_such_file_or_directory;
    }

    test(empty.empty() && rejected);
}

static void test_find_parallel_propagates_errors() {
    Temp_Dir tmp;
    const auto repo = Repository::init(tmp.path(), true);
    constexpr size_t entry_count = 24;
    for (size_t index = 0; index < entry_count; ++index)
        make_entry(tmp.path(), "20260101-000000 entry-" + std::to_string(index), "- NAME: Example\n");

    const Ast_Comparison_Operator_Node ast(Ast_Comparison_Field::Any,
        Ast_Comparison_Operator::Eq, std::monostate{});
    bool rejected = false;
    try {
        repo.find(&ast, false, 4);
    } catch (const std::bad_variant_access &) {
        rejected = true;
    }

    test(rejected && repo.find(nullptr, false, 4).size() == entry_count);
}

static void test_zero_worker_count() {
    Temp_Dir tmp;
    const auto repo = Repository::init(tmp.path(), true);
    make_entry(tmp.path(), "20260101-000000", "- NAME: Example\n");
    bool find_rejected = false;
    bool remove_rejected = false;
    try {
        repo.find(nullptr, false, 0);
    } catch (const Repository_Error &) {
        find_rejected = true;
    }
    try {
        repo.remove(nullptr, size_t{0});
    } catch (const Repository_Error &) {
        remove_rejected = true;
    }

    test(find_rejected && remove_rejected && repo.find(nullptr).size() == 1);
}

static void test_remove_parallel_loading() {
    Temp_Dir tmp;
    const auto repo = Repository::init(tmp.path(), true);
    constexpr size_t entry_count = 12;
    for (size_t index = 0; index < entry_count; ++index)
        make_entry(tmp.path(), "20260101-000000 entry-" + std::to_string(index), "- NAME: Example\n");

    const auto sequential = repo.find(nullptr);
    const auto caller = std::this_thread::get_id();
    bool correct = true;
    size_t visited = 0;
    const auto result = repo.remove(nullptr, [&](const mado::entry::Entry &entry) {
        correct &= std::this_thread::get_id() == caller &&
                   visited < sequential.size() && entry.path() == sequential[visited].path();
        return visited++ % 2 == 0;
    }, 4);
    const auto remaining = repo.remove(nullptr, size_t{4});

    test(correct && visited == entry_count && result.removed.size() == entry_count / 2 &&
         result.failed.empty() && remaining.removed.size() == entry_count / 2 &&
         remaining.failed.empty() && repo.find(nullptr).empty());
}

#ifndef _WIN32
static void test_opened_file_mtime_preserves_clock_precision() {
    Temp_Dir tmp;
    const auto directory = make_entry(tmp.path(), "20260101-000000", "- NAME: Original\n");
    const auto repo = Repository::open(tmp.path());
    const bool preserves_nanoseconds = std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::system_clock::duration(1)) <= std::chrono::nanoseconds(1);
    bool correct = true;
    for (int64_t offset : {int64_t{-1}, int64_t{-1000000001}}) {
        const auto time = std::chrono::sys_time<std::chrono::nanoseconds>(std::chrono::nanoseconds(offset));
        std::filesystem::last_write_time(directory / ENTRY_FILE,
                                        std::filesystem::file_time_type::clock::from_sys(time));
        const std::string expected = offset == -1
            ? (preserves_nanoseconds ? "19691231-235959" : "19700101-000000")
            : (preserves_nanoseconds ? "19691231-235958" : "19691231-235959");
        const auto entries = repo->find(nullptr);
        correct &= entries.size() == 1 && entries[0].mtime() == expected;
    }

    test(correct);
}
#endif

static void test_header_line_limit_boundary() {
    Temp_Dir tmp;
    const auto repo = Repository::init(tmp.path(), true);
    const auto directory = make_entry(tmp.path(), "20260101-000000", "");
    const std::string prefix = "- NAME: ";
    const std::string name(MAX_HEADER_LINE_BYTES - prefix.size(), 'n');
    bool correct = true;
    for (const std::string ending : {"", "\n", "\r\n"}) {
        const std::string content = prefix + name + ending;
#ifdef _WIN32
        const std::string expected_body = prefix + name + (ending.empty() ? "" : "\n");
#else
        const std::string &expected_body = content;
#endif
        std::ofstream(directory / ENTRY_FILE, std::ios::binary) << content;
        for (bool load_body : {false, true}) {
            for (size_t workers : {size_t{1}, size_t{4}}) {
                const auto entries = repo.find(nullptr, load_body, workers);
                correct &= entries.size() == 1 && entries[0].name() == name &&
                           entries[0].body() == (load_body ? expected_body : "");
            }
        }
    }

    test(correct);
}

static void test_header_block_boundaries() {
    Temp_Dir tmp;
    const auto repo = Repository::init(tmp.path(), true);
    const auto directory = make_entry(tmp.path(), "20260101-000000", "");
    const std::string prefix = "- NAME: ";
    constexpr size_t block_boundary = 8192;
    bool correct = true;

    for (size_t length : {size_t{0}, block_boundary - 1, block_boundary, block_boundary + 1,
                          block_boundary * 2 - 1, MAX_HEADER_LINE_BYTES}) {
        const std::string name(length >= prefix.size() ? length - prefix.size() : 0, 'n');
        for (const std::string ending : {"", "\n", "\r\n"}) {
            const std::string content = prefix + name + ending;
#ifdef _WIN32
            const std::string expected_body = prefix + name + (ending.empty() ? "" : "\n");
#else
            const std::string &expected_body = content;
#endif
            std::ofstream(directory / ENTRY_FILE, std::ios::binary) << content;
            for (bool load_body : {false, true}) {
                const auto entries = repo.find(nullptr, load_body);
                correct &= entries.size() == 1 && entries[0].name() == name &&
                           entries[0].body() == (load_body ? expected_body : "");
            }
        }
    }

    test(correct);
}

static void test_body_blocks_preserve_bytes() {
    Temp_Dir tmp;
    const auto repo = Repository::init(tmp.path(), true);
    const std::string name = "Имя🙂";
    const std::string content = "- NAME: " + name + "\n" +
        std::string(MAX_HEADER_LINES - 1, '\n') + std::string("a\0b\r", 4) +
        std::string(MAX_HEADER_LINE_BYTES * 2, 'x') + "\nlast line";
    make_entry(tmp.path(), "20260101-000000", content);
    bool correct = true;

    for (size_t workers : {size_t{1}, size_t{4}}) {
        const auto entries = repo.find(nullptr, true, workers);
        correct &= entries.size() == 1 && entries[0].name() == name && entries[0].body() == content;
    }

    test(correct);
}

static void test_header_line_limit_errors() {
    Temp_Dir tmp;
    const auto repo = Repository::init(tmp.path(), true);
    const auto directory = make_entry(tmp.path(), "20260101-000000", "");
    const auto main = directory / ENTRY_FILE;
    const std::string complete_header = "- NAME: Example\n- TAGS: x\n- STATUS: open\n"
                                        "- PRIORITY: 3\n- DEADLINE: 20260101\n";
    bool correct = true;
    for (const std::string &prefix : {std::string{}, std::string(MAX_HEADER_LINES - 1, '\n'),
                                     complete_header}) {
        const size_t line_number = std::count(prefix.begin(), prefix.end(), '\n') + 1;
        for (const std::string &oversized : {std::string(MAX_HEADER_LINE_BYTES + 1, 'x'),
                                            std::string(MAX_HEADER_LINE_BYTES, 'x') + "\rx"}) {
            std::ofstream(main, std::ios::binary) << prefix << oversized << '\n';
            const std::string message = "Metadata line " + std::to_string(line_number) + " exceeds " +
                std::to_string(MAX_HEADER_LINE_BYTES) + " bytes in " + main.string();
            for (bool load_body : {false, true}) {
                for (size_t workers : {size_t{1}, size_t{4}}) {
                    bool rejected = false;
                    try {
                        repo.find(nullptr, load_body, workers);
                    } catch (const Metadata_Error &error) {
                        rejected = error.what() == message;
                    }
                    correct &= rejected;
                }
            }
        }
    }

    bool callback_called = false;
    bool iteration_rejected = false;
    try {
        repo.for_each_matching(nullptr, [&](mado::entry::Entry) {
            callback_called = true;
            return true;
        });
    } catch (const Metadata_Error &) {
        iteration_rejected = true;
    }

    bool removal_rejected = false;
    try {
        repo.remove(nullptr);
    } catch (const Metadata_Error &) {
        removal_rejected = true;
    }

    test(correct && iteration_rejected && !callback_called && removal_rejected &&
         std::filesystem::is_regular_file(main));
}

static void test_header_limit_unterminated_cr() {
    Temp_Dir tmp;
    const auto repo = Repository::init(tmp.path(), true);
    const auto directory = make_entry(tmp.path(), "20260101-000000", "");
    const auto main = directory / ENTRY_FILE;
    const std::string content = std::string(MAX_HEADER_LINE_BYTES, 'x') + "\r";
    std::ofstream(main, std::ios::binary) << content;
    const std::string message = "Metadata line 1 exceeds " +
        std::to_string(MAX_HEADER_LINE_BYTES) + " bytes in " + main.string();
    bool correct = true;

    for (bool load_body : {false, true}) {
        for (size_t workers : {size_t{1}, size_t{4}}) {
            bool rejected = false;
            try {
                repo.find(nullptr, load_body, workers);
            } catch (const Metadata_Error &error) {
                rejected = error.what() == message;
            }
            correct &= rejected;
        }
    }

    test(correct);
}

static void test_body_lines_have_no_length_limit() {
    Temp_Dir tmp;
    const auto repo = Repository::init(tmp.path(), true);
    const std::string content = "- NAME: Example\n" + std::string(MAX_HEADER_LINES - 1, '\n') +
        std::string(MAX_HEADER_LINE_BYTES * 2, 'x') + "needle";
    make_entry(tmp.path(), "20260101-000000", content);
    bool correct = true;
    for (size_t workers : {size_t{1}, size_t{4}}) {
        const auto metadata = repo.find(nullptr, false, workers);
        const auto entries = repo.find(parse("body ~ needle").get(), false, workers);
        correct &= metadata.size() == 1 && metadata[0].name() == "Example" &&
                   metadata[0].body().empty() && entries.size() == 1 && entries[0].body().empty();
    }

    test(correct);
}

static void test_create_reports_oversized_metadata() {
    Temp_Dir tmp;
    const auto repo = Repository::init(tmp.path(), true);
    const auto templates = repo.root() / TEMPLATE_DIR_NAMES[0];
    std::ofstream(templates / "large.md", std::ios::binary) << std::string(MAX_HEADER_LINE_BYTES + 1, 'x');
    bool rejected = false;
    try {
        repo.create("-large", "large");
    } catch (const Metadata_Error &error) {
        rejected = std::string(error.what()).starts_with("Metadata line 1 exceeds ");
    }

    size_t remaining = 0;
    for (const auto &directory : std::filesystem::directory_iterator(repo.root())) {
        if (directory.path().filename().string().ends_with("-large"))
            ++remaining;
    }

    test(rejected && remaining == 0 && std::filesystem::is_regular_file(templates / "large.md"));
}

static void test_header_views_keep_owned_values() {
    Temp_Dir tmp;
    const auto repo = Repository::init(tmp.path(), true);
    const std::string long_tag = std::string(300, 'x') + "тег🙂";
    const std::string name = std::string(200, 'n') + " имя";
    const std::string content = " \t- NAME: \t" + name + " \t\r\n" +
        "- TAGS: \t" + long_tag + " , , " + long_tag + ", short, \t,\r\n" +
        "- STATUS: \tОТКРЫТО \t\r\n- PRIORITY: 007 \r\n" +
        "- DEADLINE: 20261231-235959 \r\n\nbody preserved\n";
    make_entry(tmp.path(), "20260101-000000", content);
    make_entry(tmp.path(), "20260102-000000", "- NAME: Other\n- TAGS: different\n");

    const auto entries = repo.find(parse("name ~ имя").get(), true);
    test(entries.size() == 1 && entries[0].name() == name &&
         entries[0].tags() == std::vector<std::string>({long_tag, "", "short"}) &&
         entries[0].status() == "ОТКРЫТО" && entries[0].priority() == 7 &&
         entries[0].deadline() == "20261231-235959" &&
         entries[0].body() == content);
}

static void test_header_views_preserve_null_bytes() {
    Temp_Dir tmp;
    const auto repo = Repository::init(tmp.path(), true);
    const std::string tag("a\0b", 3);
    const std::string content = "- NAME: Example\n- TAGS: " + tag + ", " + tag +
        ", tail,\n- PRIORITY: " + std::string("1\0x", 3) + "\n";
    make_entry(tmp.path(), "20260101-000000", content);

    const auto entries = repo.find(nullptr);
    test(entries.size() == 1 && entries[0].tags() ==
         std::vector<std::string>({tag, "tail", ""}) && entries[0].priority() == 0);
}

static void test_find_body() {
    Temp_Dir tmp;
    const auto repo = Repository::init(tmp.path(), true);
    const std::string content = "- NAME: Example\n- TAGS: bodytag\n\n" +
        std::string(100, '\n') + "Скрытый текст\nlast line";
    make_entry(tmp.path(), "20260101-000000", content);
    const auto empty_dir = make_entry(tmp.path(), "20260102-000000", "");
    std::ofstream(empty_dir / "attachment.txt") << "attachment-only";

    const auto found = repo.find(parse("body ~ 'скрытый текст'").get());
    const auto empty = repo.find(parse("body = ''").get());
    test(found.size() == 1 && found[0].body().empty() &&
         found[0].name() == "Example" && empty.size() == 1 &&
         empty[0].body().empty() &&
         repo.find(parse("body ~ bodytag").get()).size() == 1 &&
         repo.find(parse("body ~ 'attachment-only'").get()).empty() &&
         repo.find(parse("any ~ 'скрытый текст'").get()).empty());
}

static void test_body_loading_follows_query() {
    Temp_Dir tmp;
    const auto repo = Repository::init(tmp.path(), true);
    const std::string content = "- NAME: Example\n- PRIORITY: 3\n- TAGS: test\n"
                                "- STATUS: open\n- DEADLINE: 20260101\n\nneedle\n";
    make_entry(tmp.path(), "20260101-000000", content);

    bool correct = true;
    for (const char *query : {"body ~ needle and name = Example",
                             "name = Example and body ~ needle",
                             "body ~ missing or name = Example",
                             "name = Example or body ~ missing",
                             "name = Other xor body ~ needle",
                             "not (body ~ missing)",
                             "body ~ allof(needle,Example)"}) {
        const auto ast = parse(query);
        for (size_t workers : {size_t{1}, size_t{4}}) {
            const auto entries = repo.find(ast.get(), false, workers);
            correct &= entries.size() == 1 && entries[0].body().empty() &&
                       entries[0].name() == "Example";

            size_t reviewed = 0;
            const auto removal = repo.remove(ast.get(), [&](const mado::entry::Entry &entry) {
                ++reviewed;
                correct &= entry.body().empty() && entry.name() == "Example";
                return false;
            }, workers);
            correct &= reviewed == 1 && removal.removed.empty() && removal.failed.empty();
        }
        size_t visited = 0;
        repo.for_each_matching(ast.get(), [&](mado::entry::Entry entry) {
            ++visited;
            correct &= entry.body().empty() && entry.name() == "Example";
            return true;
        });
        correct &= visited == 1;
    }

    test(correct);
}

static void test_explicit_body_loading() {
    Temp_Dir tmp;
    const auto repo = Repository::init(tmp.path(), true);
    const std::string content = "- NAME: Example\n\nneedle\n";
    make_entry(tmp.path(), "20260101-000000", content);

    bool correct = true;
    for (const char *query : {"all", "name = Example", "body ~ needle"}) {
        for (size_t workers : {size_t{1}, size_t{4}}) {
            const auto entries = repo.find(parse(query).get(), true, workers);
            correct &= entries.size() == 1 && entries[0].body() == content;
        }
    }
    const auto all = repo.find(nullptr, true);
    size_t visited = 0;
    repo.for_each_matching(nullptr, [&](mado::entry::Entry entry) {
        ++visited;
        correct &= entry.body() == content;
        return true;
    }, true);

    test(correct && all.size() == 1 && all[0].body() == content && visited == 1 &&
         repo.find(parse("name = Other").get(), true).empty());
}

static void test_metadata_queries_do_not_load_body() {
    Temp_Dir tmp;
    const auto repo = Repository::init(tmp.path(), true);
    make_entry(tmp.path(), "20260101-000000", "- NAME: Example\n\nneedle\n");

    bool correct = true;
    const auto all = repo.find(nullptr);
    correct &= all.size() == 1 && all[0].body().empty();
    for (const char *query : {"all", "name = Example", "any ~ Example",
                             "not (name = Other) or status = open"}) {
        const auto entries = repo.find(parse(query).get());
        correct &= entries.size() == 1 && entries[0].body().empty();
    }

    size_t visited = 0;
    repo.for_each_matching(nullptr, [&](mado::entry::Entry entry) {
        ++visited;
        correct &= entry.body().empty();
        return true;
    });
    const auto created = repo.create("metadata-only");

    test(correct && visited == 1 && created.body().empty());
}

static bool create_test_link(const std::filesystem::path &target,
                             const std::filesystem::path &link, bool directory) {
    std::error_code error;
    if (directory)
        std::filesystem::create_directory_symlink(target, link, error);
    else
        std::filesystem::create_symlink(target, link, error);
    if (!error)
        return true;

    bool unavailable = error == std::errc::permission_denied ||
                       error == std::errc::operation_not_permitted ||
                       error == std::errc::operation_not_supported;
#ifdef _WIN32
    constexpr int symlink_privilege_not_held = 1314;
    unavailable |= error.category() == std::system_category() &&
                   error.value() == symlink_privilege_not_held;
#endif
    if (!unavailable)
        throw std::filesystem::filesystem_error("Cannot create test symlink", link, error);
    std::printf("SKIP: cannot create symlink: %s\n", error.message().c_str());
    return false;
}

#ifndef _WIN32
static void create_test_socket(const std::filesystem::path &path) {
    const int descriptor = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (descriptor < 0)
        throw std::runtime_error("Cannot create test socket");
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    const auto name = path.string();
    if (name.size() >= sizeof(address.sun_path)) {
        ::close(descriptor);
        throw std::runtime_error("Test socket path too long");
    }
    std::memcpy(address.sun_path, name.c_str(), name.size() + 1);
    const int result = ::bind(descriptor, reinterpret_cast<sockaddr *>(&address), sizeof(address));
    ::close(descriptor);
    if (result != 0)
        throw std::runtime_error("Cannot bind test socket " + name);
}
#endif

static void test_service_file_types() {
    bool correct = true;
    for (int kind = 0; kind < 10; ++kind) {
#ifdef _WIN32
        if (kind >= 5)
            continue;
#endif
        Temp_Dir tmp;
        Temp_Dir external;
        const auto repo = Repository::init(tmp.path(), true);
        const auto target = external.path() / "target";
        std::ofstream(target) << "- NAME: Template\n";
        const auto directory = external.path() / "directory";
        std::filesystem::create_directory(directory);
        const auto path = repo.root() / "templates" / "custom.md";
        bool available = true;
        if (kind == 0)
            std::ofstream(path) << "- NAME: Template\n";
        else if (kind == 1)
            available = create_test_link(target, path, false);
        else if (kind == 2)
            std::filesystem::create_directory(path);
        else if (kind == 3)
            available = create_test_link(external.path() / "missing", path, false);
        else if (kind == 4)
            available = create_test_link(directory, path, true);
#ifndef _WIN32
        else if (kind == 5) {
            if (::mkfifo(path.c_str(), 0600) != 0)
                throw std::runtime_error("Cannot create test FIFO " + path.string());
        } else if (kind == 6)
            available = create_test_link("/dev/null", path, false);
        else if (kind == 7)
            create_test_socket(path);
        else {
            const auto special = external.path() / "special";
            if (kind == 8) {
                if (::mkfifo(special.c_str(), 0600) != 0)
                    throw std::runtime_error("Cannot create test FIFO " + special.string());
            } else
                create_test_socket(special);
            available = create_test_link(special, path, false);
        }
#endif
        if (!available)
            continue;

        const bool valid = kind <= 1;
        bool created = false;
        try {
            created = repo.create("", "custom").name() == "Template";
        } catch (const Repository_Error &) {
            correct &= !valid;
        }
        correct &= created == valid;

        // Reuse the same object as an explicitly selected index.
        if (valid)
            std::ofstream(path) << "mado-mtimes-v1 unix-nanoseconds\n";
        bool restored = false;
        try {
            restored = repo.restore_mtimes(path) == path;
        } catch (const Repository_Error &) {
            correct &= !valid;
        }
        correct &= restored == valid;

        bool dumped = false;
        try {
            dumped = repo.dump_mtimes(path) == path;
        } catch (const Repository_Error &) {
            correct &= !valid;
        }
        correct &= dumped == valid;

        const auto standard = repo.root() / "templates" / "note.md";
        std::filesystem::remove(standard);
        std::filesystem::rename(path, standard);
        bool initialized = false;
        try {
            initialized = Repository::init(tmp.path(), true).root() == repo.root();
        } catch (const Repository_Error &) {
            correct &= !valid;
        }
        correct &= initialized == valid;
    }
    test(correct);
}

static void test_service_directory_links() {
    Temp_Dir tmp;
    Temp_Dir external;
    const auto repo = Repository::init(tmp.path(), true);
    const auto templates = repo.root() / TEMPLATE_DIR_NAMES[0];
    const auto target = external.path() / "templates";
    std::filesystem::rename(templates, target);
    bool correct = true;
    if (create_test_link(target, templates, true)) {
        correct &= repo.create("", "note").name().empty();
        correct &= Repository::init(tmp.path(), true).root() == repo.root();
        std::filesystem::remove(templates);
    }
    // Invalid first candidate must not hide the next valid directory.
    std::ofstream(templates) << "not a directory";
    std::filesystem::rename(target, repo.root() / TEMPLATE_DIR_NAMES[1]);
    correct &= Repository::init(tmp.path(), true).root() == repo.root();
    test(correct);
}

static void test_invalid_service_directories() {
    bool correct = true;
    for (int kind = 0; kind < 5; ++kind) {
#ifdef _WIN32
        if (kind >= 2)
            continue;
#endif
        Temp_Dir tmp;
        Temp_Dir external;
        std::filesystem::create_directory(tmp.path() / ENTRY_DIR);
        const auto repo = Repository::open(tmp.path());
        const auto target = external.path() / "object";
        if (kind == 0)
            std::ofstream(target) << "file";
#ifndef _WIN32
        else if (kind == 2) {
            if (::mkfifo(target.c_str(), 0600) != 0)
                throw std::runtime_error("Cannot create test FIFO " + target.string());
        } else if (kind == 3)
            create_test_socket(target);
        else if (kind == 4)
            std::filesystem::create_symlink("/dev/null", target);
#endif
        for (const auto *name : TEMPLATE_DIR_NAMES)
            create_test_link(target, repo->root() / name, false);

        bool rejected = false;
        try {
            repo->create("", "custom");
        } catch (const Repository_Error &) {
            rejected = true;
        }
        correct &= rejected;
    }
    test(correct);
}

static void test_repository_object_types() {
    Temp_Dir tmp;
    Temp_Dir external;
    const auto root = tmp.path() / ENTRY_DIR;
    const auto nested = tmp.path() / "nested";
    const auto candidate = nested / ENTRY_DIR;
    std::filesystem::create_directory(root);
    std::filesystem::create_directory(nested);
    std::filesystem::create_directory(external.path() / "directory");
    std::ofstream(external.path() / "file") << "file";
    bool correct = true;

    const auto check = [&](bool accepted) {
        const auto direct = Repository::open_at(nested);
        const auto found = Repository::open(nested);
        return bool(direct) == accepted && found &&
               found->root() == (accepted ? candidate : root);
    };
    if (create_test_link(external.path() / "directory", candidate, true)) {
        correct &= check(true);
        std::filesystem::remove(candidate);
    }
    std::ofstream(candidate) << "file";
    correct &= check(false);
    std::filesystem::remove(candidate);
    for (const auto *name : {"file", "missing"}) {
        if (create_test_link(external.path() / name, candidate, false)) {
            correct &= check(false);
            std::filesystem::remove(candidate);
        }
    }
    test(correct);
}

static void test_entry_object_types() {
    Temp_Dir tmp;
    Temp_Dir external;
    make_entry(tmp.path(), "20260101-000000", "- NAME: Keep\n");
    const auto target = make_entry(external.path(), "20260102-000000", "- NAME: Linked\nbody\n");
    const auto repo = Repository::open(tmp.path());
    const auto linked = repo->root() / "20260102-000000";
    bool correct = true;
    const auto check = [&](size_t expected) {
        bool matches = true;
        for (size_t workers : {size_t{1}, size_t{4}}) {
            const auto entries = repo->find(nullptr, true, workers);
            matches &= entries.size() == expected;
            for (const auto &entry : entries) {
                if (entry.name() == "Linked")
                    matches &= entry.body() == "- NAME: Linked\nbody\n" &&
                               entry.mtime() == Repository::open(external.path())->find(nullptr)[0].mtime();
            }
        }
        size_t visited = 0;
        repo->for_each_matching(nullptr, [&](mado::entry::Entry) { ++visited; return true; });
        return matches && visited == expected;
    };
    if (create_test_link(target, linked, true)) {
        correct &= check(2);
        std::filesystem::remove(linked);
    }
    std::filesystem::create_directory(linked);
    if (create_test_link(target / ENTRY_FILE, linked / ENTRY_FILE, false)) {
        correct &= check(2);
        std::filesystem::remove(linked / ENTRY_FILE);
    }
    std::filesystem::create_directory(linked / ENTRY_FILE);
    correct &= check(1);
    std::filesystem::remove(linked / ENTRY_FILE);
    std::filesystem::create_directory(external.path() / "empty");
    std::ofstream(external.path() / "file") << "file";
    for (const auto &object : {external.path() / "missing", external.path() / "empty",
                               external.path() / "file"}) {
        for (const auto &path : {linked / ENTRY_FILE, repo->root() / "20260103-000000"}) {
            if (create_test_link(object, path, false)) {
                correct &= check(path == linked / ENTRY_FILE &&
                                 object == external.path() / "file" ? 2 : 1);
                std::filesystem::remove(path);
            }
        }
    }
    for (const auto *name : {"main.md", "MAIN.MD", "Main.md"}) {
        std::ofstream(linked / name) << "- NAME: Wrong case\n";
        correct &= check(1);
        const auto index = repo->dump_mtimes();
        std::ifstream in(index);
        const std::string contents(std::istreambuf_iterator<char>(in), {});
        correct &= contents.find(linked.filename().string()) == std::string::npos;
        std::filesystem::remove(linked / name);
    }
    test(correct);
}

#ifndef _WIN32
static void test_special_repository_objects() {
    Temp_Dir tmp;
    const auto root = tmp.path() / ENTRY_DIR;
    const auto nested = tmp.path() / "nested";
    std::filesystem::create_directory(root);
    std::filesystem::create_directory(nested);
    const auto repo = Repository::open(tmp.path());
    const auto entry = root / "20260101-000000";
    std::filesystem::create_directory(entry);
    bool correct = true;

    for (const auto &path : {nested / ENTRY_DIR, root / "20260102-000000", entry / ENTRY_FILE}) {
        for (bool fifo : {true, false}) {
            if (fifo) {
                if (::mkfifo(path.c_str(), 0600) != 0)
                    throw std::runtime_error("Cannot create test FIFO " + path.string());
            } else {
                create_test_socket(path);
            }
            correct &= !Repository::open_at(nested) && Repository::open(nested)->root() == root;
            for (size_t workers : {size_t{1}, size_t{4}})
                correct &= repo->find(nullptr, true, workers).empty();
            const auto target = tmp.path() / "special";
            std::filesystem::rename(path, target);
            if (create_test_link(target, path, false)) {
                correct &= !Repository::open_at(nested) && Repository::open(nested)->root() == root;
                correct &= repo->find(nullptr).empty() && repo->find(nullptr, true, 4).empty();
                std::filesystem::remove(path);
            }
            std::filesystem::remove(target);
        }
        if (create_test_link("/dev/null", path, false)) {
            correct &= !Repository::open_at(nested) && Repository::open(nested)->root() == root;
            correct &= repo->find(nullptr).empty() && repo->find(nullptr, true, 4).empty();
            std::filesystem::remove(path);
        }
    }
    test(correct);
}
#endif

static void test_open_finds_mado() {
    Temp_Dir tmp;
    const auto root = tmp.path() / ENTRY_DIR;
    std::filesystem::create_directory(root);

    const auto repo = Repository::open(tmp.path());
    const auto local_repo = Repository::open_at(tmp.path());
    test(repo && local_repo && repo->root() == root && local_repo->root() == root);
}

static void test_open_finds_mado_above() {
    Temp_Dir tmp;
    std::filesystem::create_directories(tmp.path() / "MADO");
    auto nested = tmp.path() / "a" / "b" / "c";
    std::filesystem::create_directories(nested);

    auto repo = Repository::open(nested);
    test(repo.has_value());
}

static void test_open_returns_nullopt_when_missing() {
    // Start at the filesystem root so the project repository cannot
    // affect the result and no test directory needs to be created.
    const auto root = std::filesystem::path(MADO_TEST_ROOT).root_path();
    const auto mado_dir = root / "MADO";
    const auto repo = Repository::open(root);
    test(std::filesystem::is_directory(mado_dir)
             ? repo && repo->root() == mado_dir
             : !repo);
}

static void test_open_skips_lowercase_directory() {
    Temp_Dir tmp;
    const auto root = tmp.path() / ENTRY_DIR;
    const auto nested = tmp.path() / "nested";
    std::filesystem::create_directory(root);
    std::filesystem::create_directories(nested / mado::common::utf8_tolower(ENTRY_DIR));

    const auto repo = Repository::open(nested);
    test(repo && repo->root() == root && !Repository::open_at(nested));
}

static void test_repository_directory_case_variants() {
    Temp_Dir tmp;
    const auto parent_root = tmp.path() / ENTRY_DIR;
    const auto nested = tmp.path() / "nested";
    std::filesystem::create_directory(parent_root);
    std::filesystem::create_directory(nested);
    const std::string repository_name = ENTRY_DIR;
    const size_t variant_count = size_t{1} << repository_name.size();
    bool correct = true;

    for (size_t variant = 0; variant < variant_count; ++variant) {
        std::string name = repository_name;
        for (size_t position = 0; position < name.size(); ++position) {
            if (variant & (size_t{1} << position))
                name[position] += 'a' - 'A';
        }

        const auto directory = nested / name;
        std::filesystem::create_directory(directory);
        const auto direct = Repository::open_at(nested);
        const auto found = Repository::open(nested);
        const bool exact = name == repository_name;
        correct &= bool(direct) == exact && found &&
                   found->root() == (exact ? directory : parent_root);
        std::filesystem::remove(directory);
    }

    test(correct);
}

static void test_markdown_filename_case_variants() {
    Temp_Dir tmp;
    const auto repo = Repository::init(tmp.path(), true);
    const auto directory = make_entry(tmp.path(), "20260101-000000", "");
    std::filesystem::remove(directory / ENTRY_FILE);
    bool correct = true;

    for (size_t extension_index = 0; extension_index < std::size(MARKDOWN_EXTENSIONS); ++extension_index) {
        const std::string extension = MARKDOWN_EXTENSIONS[extension_index];
        std::string upper_extension = extension;
        for (char &character : upper_extension) {
            if (character >= 'a' && character <= 'z')
                character -= 'a' - 'A';
        }

        for (const std::string &filename : {"main" + extension, "Main" + extension,
                                          "MAIN" + upper_extension, "main" + upper_extension}) {
            const auto wrong = directory / filename;
            std::ofstream(wrong) << "- NAME: Wrong case\n";
            for (size_t workers : {size_t{1}, size_t{4}})
                correct &= repo.find(nullptr, true, workers).empty();

            const auto empty_index = repo.dump_mtimes();
            std::ifstream empty_input(empty_index);
            const std::string empty_contents(std::istreambuf_iterator<char>(empty_input), {});
            correct &= empty_contents.find(directory.filename().string()) == std::string::npos;
            empty_input.close();

            // A wrong-case candidate must not hide a different supported suffix.
            const std::string fallback_extension =
                MARKDOWN_EXTENSIONS[(extension_index + 1) % std::size(MARKDOWN_EXTENSIONS)];
            const auto fallback = directory / (std::string(ENTRY_FILE_STEM) + fallback_extension);
            std::ofstream(fallback) << "- NAME: Exact case\n";
            for (size_t workers : {size_t{1}, size_t{4}}) {
                const auto entries = repo.find(nullptr, true, workers);
                correct &= entries.size() == 1 && entries[0].name() == "Exact case" &&
                           entries[0].path() == fallback;
            }

            const auto original = std::filesystem::last_write_time(fallback);
            const auto wrong_time = std::filesystem::last_write_time(wrong);
            const auto index = repo.dump_mtimes();
            std::filesystem::last_write_time(fallback, original + std::chrono::hours(24));
            repo.restore_mtimes(index, true);
            correct &= std::filesystem::last_write_time(fallback) == original &&
                       std::filesystem::last_write_time(wrong) == wrong_time;
            std::filesystem::remove(fallback);
            bool rejected = false;
            try {
                repo.restore_mtimes(index, true);
            } catch (const Repository_Error &error) {
                rejected = std::string_view(error.what()).starts_with("Missing regular entry file ");
            }
            correct &= rejected && std::filesystem::last_write_time(wrong) == wrong_time;
            std::filesystem::remove(wrong);
        }
    }

    test(correct);
}

static void test_for_each_matching_filters_entries() {
    Temp_Dir tmp;
    make_entry(tmp.path(), "20260101-000000", "- STATUS: open\n");
    make_entry(tmp.path(), "20260102-000000", "- STATUS: closed\n");
    make_entry(tmp.path(), "20260103-000000", "- STATUS: open\n");
    const auto repo = Repository::open(tmp.path());
    const auto filter = parse("status = open");
    std::vector<mado::entry::Entry> matches;

    repo->for_each_matching(filter.get(), [&](mado::entry::Entry entry) {
        matches.push_back(std::move(entry));
        return true;
    });

    test(matches.size() == 2 && matches[0].status() == "open" &&
         matches[1].status() == "open");
}

static void test_for_each_matching_stops_on_false() {
    Temp_Dir tmp;
    make_entry(tmp.path(), "20260101-000000", "- NAME: first\n");
    make_entry(tmp.path(), "20260102-000000", "- NAME: second\n");
    const auto repo = Repository::open(tmp.path());
    int visits = 0;

    repo->for_each_matching(nullptr, [&](mado::entry::Entry) {
        ++visits;
        return false;
    });

    test(visits == 1);
}

static void test_find_empty_repo() {
    Temp_Dir tmp;
    std::filesystem::create_directories(tmp.path() / "MADO");

    auto repo = Repository::open(tmp.path());
    test(repo.has_value() && repo->find(nullptr).empty());
}

static void test_find_one_entry() {
    Temp_Dir tmp;
    make_entry(tmp.path(), "20260101-120000",
               "- NAME: fix bug\n"
               "- STATUS: opened\n"
               "- TAGS: bug\n");

    auto repo = Repository::open(tmp.path());
    auto entries = repo->find(nullptr);

    test(entries.size() == 1 &&
         entries[0].name() == "fix bug" &&
         entries[0].status() == "opened" &&
         entries[0].tags().size() == 1 &&
         entries[0].tags()[0] == "bug" &&
         entries[0].time() == "20260101-120000");
}

static void test_find_skips_non_timestamp_dirs() {
    Temp_Dir tmp;
    make_entry(tmp.path(), "20260101-120000", "- NAME: x\n");

    auto bad = tmp.path() / "MADO" / "not-a-timestamp";
    std::filesystem::create_directories(bad);
    std::ofstream(bad / "MAIN.md") << "- NAME: y\n";

    auto repo = Repository::open(tmp.path());
    auto entries = repo->find(nullptr);

    test(entries.size() == 1 && entries[0].name() == "x");
}

static void test_find_skips_entry_without_main_md() {
    Temp_Dir tmp;
    make_entry(tmp.path(), "20260101-120000", "- NAME: x\n");

    auto empty = tmp.path() / "MADO" / "20260202-130000";
    std::filesystem::create_directories(empty);

    auto repo = Repository::open(tmp.path());
    auto entries = repo->find(nullptr);

    test(entries.size() == 1);
}

static void test_find_skips_non_regular_main_file() {
    Temp_Dir tmp;
    make_entry(tmp.path(), "20260101-120000", "- NAME: Keep\n");
    const auto repo = Repository::open(tmp.path());
    std::filesystem::create_directories(repo->root() / "20260102-120000" / ENTRY_FILE);

    bool correct = true;
    for (size_t workers : {size_t{1}, size_t{4}}) {
        const auto entries = repo->find(nullptr, false, workers);
        correct &= entries.size() == 1 && entries[0].name() == "Keep";
    }

    size_t visited = 0;
    repo->for_each_matching(nullptr, [&](mado::entry::Entry entry) {
        ++visited;
        correct &= entry.name() == "Keep";
        return true;
    });

    test(correct && visited == 1);
}

static void test_find_multiple_entries() {
    Temp_Dir tmp;
    make_entry(tmp.path(), "20260101-120000", "- NAME: first\n");
    make_entry(tmp.path(), "20260202-130000", "- NAME: second\n");
    make_entry(tmp.path(), "20260303-140000", "- NAME: third\n");

    auto repo = Repository::open(tmp.path());
    auto entries = repo->find(nullptr);

    test(entries.size() == 3);
}

static void test_find_filter_name() {
    Temp_Dir tmp;
    make_entry(tmp.path(), "20260101-120000", "- NAME: fix bug\n");
    make_entry(tmp.path(), "20260202-130000", "- NAME: feature\n");

    auto repo = Repository::open(tmp.path());
    auto ast = parse("name = 'fix bug'");
    auto entries = repo->find(ast.get());

    test(entries.size() == 1 && entries[0].name() == "fix bug");
}

static void test_find_filter_status() {
    Temp_Dir tmp;
    make_entry(tmp.path(), "20260101-120000", "- NAME: a\n- STATUS: opened\n");
    make_entry(tmp.path(), "20260202-130000", "- NAME: b\n- STATUS: closed\n");

    auto repo = Repository::open(tmp.path());
    auto ast = parse("status = opened");
    auto entries = repo->find(ast.get());

    test(entries.size() == 1 && entries[0].name() == "a");
}

static void test_find_filter_tags() {
    Temp_Dir tmp;
    make_entry(tmp.path(), "20260101-120000", "- NAME: a\n- TAGS: bug, crit\n");
    make_entry(tmp.path(), "20260202-130000", "- NAME: b\n- TAGS: feature\n");

    auto repo = Repository::open(tmp.path());
    auto ast = parse("tag = crit");
    auto entries = repo->find(ast.get());

    test(entries.size() == 1 && entries[0].name() == "a");
}

static void test_find_filter_no_match() {
    Temp_Dir tmp;
    make_entry(tmp.path(), "20260101-120000", "- NAME: fix\n");

    auto repo = Repository::open(tmp.path());
    auto ast = parse("name = 'nonexistent'");
    auto entries = repo->find(ast.get());

    test(entries.empty());
}

static void test_load_all_fields() {
    Temp_Dir tmp;
    make_entry(tmp.path(), "20260101-120000",
               "- NAME: full\n"
               "- PRIORITY: 5\n"
               "- TAGS: a, b, c\n"
               "- STATUS: opened\n"
               "- DEADLINE: 20260202-000000\n");

    auto repo = Repository::open(tmp.path());
    auto entries = repo->find(nullptr);

    test(entries.size() == 1 &&
         entries[0].name() == "full" &&
         entries[0].priority() == 5 &&
         entries[0].tags().size() == 3 &&
         entries[0].tags()[0] == "a" &&
         entries[0].tags()[1] == "b" &&
         entries[0].tags()[2] == "c" &&
         entries[0].status() == "opened" &&
         entries[0].deadline() == "20260202-000000" &&
         entries[0].time() == "20260101-120000");
}

static void test_load_defaults() {
    Temp_Dir tmp;
    make_entry(tmp.path(), "20260101-120000", "- NAME: minimal\n");

    auto repo = Repository::open(tmp.path());
    auto entries = repo->find(nullptr);

    test(entries.size() == 1 &&
         entries[0].name() == "minimal" &&
         entries[0].priority() == 0 &&
         entries[0].tags().size() == 1 &&
         entries[0].tags()[0].empty() &&
         entries[0].status().empty() &&
         entries[0].deadline() == "99990101-000000");
}

static void test_load_invalid_priority_ignored() {
    Temp_Dir tmp;
    make_entry(tmp.path(), "20260101-120000",
               "- NAME: x\n"
               "- PRIORITY: abc\n");

    auto repo = Repository::open(tmp.path());
    auto entries = repo->find(nullptr);

    test(entries.size() == 1 && entries[0].priority() == 0);
}

static void test_load_priority_too_large_ignored() {
    Temp_Dir tmp;
    make_entry(tmp.path(), "20260101-120000",
               "- NAME: x\n"
               "- PRIORITY: 1000\n");

    auto repo = Repository::open(tmp.path());
    auto entries = repo->find(nullptr);

    test(entries.size() == 1 && entries[0].priority() == 0);
}

static void test_load_invalid_deadline_ignored() {
    Temp_Dir tmp;
    make_entry(tmp.path(), "20260101-120000",
               "- NAME: x\n"
               "- DEADLINE: not-a-date\n");

    auto repo = Repository::open(tmp.path());
    auto entries = repo->find(nullptr);

    test(entries.size() == 1 &&
         entries[0].deadline() == "99990101-000000");
}

static void test_load_empty_tags() {
    Temp_Dir tmp;
    make_entry(tmp.path(), "20260101-120000",
               "- NAME: x\n"
               "- TAGS:\n");

    auto repo = Repository::open(tmp.path());
    auto entries = repo->find(nullptr);

    test(entries.size() == 1 &&
         entries[0].tags().size() == 1 &&
         entries[0].tags()[0].empty());
}

static void test_load_tags_with_spaces() {
    Temp_Dir tmp;
    make_entry(tmp.path(), "20260101-120000",
               "- NAME: x\n"
               "- TAGS:  bug ,  crit , feature \n");

    auto repo = Repository::open(tmp.path());
    auto entries = repo->find(nullptr);

    test(entries.size() == 1 &&
         entries[0].tags().size() == 3 &&
         entries[0].tags()[0] == "bug" &&
         entries[0].tags()[1] == "crit" &&
         entries[0].tags()[2] == "feature");
}

static void test_load_unicode_name() {
    Temp_Dir tmp;
    make_entry(tmp.path(), "20260101-120000", "- NAME: ЛАЛАЛА\n");

    auto repo = Repository::open(tmp.path());
    auto ast = parse("name = 'лалала'");
    auto entries = repo->find(ast.get());

    test(entries.size() == 1);
}

static void test_find_unicode_metadata() {
    Temp_Dir tmp;
    make_entry(tmp.path(), "20260101-120000",
               "- NAME: Что такое Unicode 🙂\n"
               "- TAGS: 漢字, é\n"
               "- STATUS: открыто\n");
    make_entry(tmp.path(), "20260102-120000", "- NAME: Other\n");

    auto repo = Repository::open(tmp.path());
    auto ast = parse("name ~~ что and tag has (漢字,é) and status = открыто");
    const auto entries = repo->find(ast.get());

    test(entries.size() == 1 && entries[0].name() == "Что такое Unicode 🙂" &&
         entries[0].tags() == std::vector<std::string>({"漢字", "é"}) &&
         entries[0].status() == "открыто");
}

static void test_load_duplicate_tags_ignored() {
    Temp_Dir tmp;
    make_entry(tmp.path(), "20260101-120000",
               "- NAME: x\n"
               "- TAGS: bug, bug, crit, bug\n");

    auto repo = Repository::open(tmp.path());
    auto entries = repo->find(nullptr);

    test(entries.size() == 1 &&
         entries[0].tags().size() == 2 &&
         entries[0].tags()[0] == "bug" &&
         entries[0].tags()[1] == "crit");
}

static void test_load_tags_with_empty_token() {
    Temp_Dir tmp;
    make_entry(tmp.path(), "20260101-120000",
               "- NAME: x\n"
               "- TAGS: tag1,,tag2\n");

    auto repo = Repository::open(tmp.path());
    auto entries = repo->find(nullptr);

    test(entries.size() == 1 &&
         entries[0].tags().size() == 3 &&
         entries[0].tags()[0] == "tag1" &&
         entries[0].tags()[1].empty() &&
         entries[0].tags()[2] == "tag2");
}

static void test_load_tags_with_empty_token_at_end() {
    Temp_Dir tmp;
    make_entry(tmp.path(), "20260101-120000",
               "- NAME: x\n"
               "- TAGS: tag1,\n");

    auto repo = Repository::open(tmp.path());
    auto entries = repo->find(nullptr);

    test(entries.size() == 1 &&
         entries[0].tags().size() == 2 &&
         entries[0].tags()[0] == "tag1" &&
         entries[0].tags()[1].empty());
}

static void test_load_tags_with_empty_token_at_start() {
    Temp_Dir tmp;
    make_entry(tmp.path(), "20260101-120000",
               "- NAME: x\n"
               "- TAGS: ,tag1\n");

    auto repo = Repository::open(tmp.path());
    auto entries = repo->find(nullptr);

    test(entries.size() == 1 &&
         entries[0].tags().size() == 2 &&
         entries[0].tags()[0].empty() &&
         entries[0].tags()[1] == "tag1");
}

static void test_load_repeated_field_ignored() {
    Temp_Dir tmp;
    make_entry(tmp.path(), "20260101-120000",
               "- NAME: first\n"
               "- NAME: second\n"
               "- STATUS: opened\n"
               "- STATUS: closed\n");

    auto repo = Repository::open(tmp.path());
    auto entries = repo->find(nullptr);

    test(entries.size() == 1 &&
         entries[0].name() == "first" &&
         entries[0].status() == "opened");
}

static void test_load_entry_suffix_dir() {
    Temp_Dir tmp;
    auto entry_dir = make_entry(tmp.path(), "20260920-215549-serr", "- NAME: x\n");

    auto repo = Repository::open(tmp.path());
    auto entries = repo->find(nullptr);

    test(entries.size() == 1 &&
         entries[0].name() == "x" &&
         entries[0].time() == "20260920-215549" &&
         entries[0].path() == entry_dir / "MAIN.md");
}

static void test_load_entry_old_t_separator() {
    Temp_Dir tmp;
    auto entry_dir = make_entry(tmp.path(), "20260920T215549", "- NAME: x\n");

    auto repo = Repository::open(tmp.path());
    auto entries = repo->find(nullptr);

    test(entries.size() == 1 &&
         entries[0].name() == "x" &&
         entries[0].time() == "20260920-215549" &&
         entries[0].path() == entry_dir / "MAIN.md");
}

static void test_remove_with_predicate() {
    Temp_Dir tmp;
    const auto keep = make_entry(tmp.path(), "20260101-000000", "- NAME: keep\n- STATUS: open\n");
    const auto remove = make_entry(tmp.path(), "20260102-000000", "- NAME: remove\n- STATUS: open\n");
    const auto unrelated = make_entry(tmp.path(), "20260103-000000", "- NAME: unrelated\n- STATUS: closed\n");
    const auto repo = Repository::open(tmp.path());
    const auto filter = parse("status = open");
    size_t visited = 0;
    bool correct = true;

    const auto result = repo->remove(filter.get(), [&](const mado::entry::Entry &entry) {
        ++visited;
        correct &= entry.status() == "open";
        return entry.name() == "remove";
    });

    test(correct && visited == 2 && result.failed.empty() && result.removed.size() == 1 &&
         result.removed[0].path() == remove / "MAIN.md" && !std::filesystem::exists(remove) &&
         std::filesystem::is_regular_file(keep / "MAIN.md") &&
         std::filesystem::is_regular_file(unrelated / "MAIN.md"));
}

static void test_remove() {
    Temp_Dir tmp;
    make_entry(tmp.path(), "20260101-120000", "- NAME: a\n");
    make_entry(tmp.path(), "20260202-130000", "- NAME: b\n");
    make_entry(tmp.path(), "20260303-140000", "- NAME: c\n");

    auto repo = Repository::open(tmp.path());
    auto ast = parse("name = b");
    auto removed = repo->remove(ast.get());

    test(removed.removed.size() == 1 && removed.failed.empty() &&
         removed.removed[0].name() == "b" &&
         !std::filesystem::exists(tmp.path() / "MADO" / "20260202-130000") &&
         std::filesystem::exists(tmp.path() / "MADO" / "20260101-120000") &&
         std::filesystem::exists(tmp.path() / "MADO" / "20260303-140000"));
}

static bool check_remove_failures(bool mixed) {
    Temp_Dir tmp;
    const auto blocked = make_entry(tmp.path(), "20260101-000000", "- NAME: blocked\n");
    const auto main = blocked / "MAIN.md";
    const auto repo = Repository::open(tmp.path());

#if defined(_WIN32)
    // MSVC remove_all clears read-only attributes, but cannot remove a file
    // held open without delete sharing.
    std::ifstream locked(main);
#else
    Read_Only_Path permissions(blocked);
#endif

    std::error_code probe_error;
    std::filesystem::remove(main, probe_error);
    if (!probe_error) {
        std::printf("SKIP: filesystem does not enforce deletion permissions\n");
        return true;
    }

    std::filesystem::path removable;
    if (mixed)
        removable = make_entry(tmp.path(), "20260102-000000", "- NAME: removable\n");

    const auto result = repo->remove(nullptr);
    return result.failed.size() == 1 && result.failed[0].entry.path() == main &&
           result.failed[0].entry.name() == "blocked" && bool(result.failed[0].error) &&
           std::filesystem::is_regular_file(main) &&
           (mixed ? result.removed.size() == 1 && result.removed[0].name() == "removable" &&
                        !std::filesystem::exists(removable)
                  : result.removed.empty());
}

static void test_remove_partial_failure() {
    test(check_remove_failures(true));
}

static void test_remove_all_failed() {
    test(check_remove_failures(false));
}

static void test_remove_no_match() {
    Temp_Dir tmp;
    make_entry(tmp.path(), "20260101-120000", "- NAME: a\n");

    auto repo = Repository::open(tmp.path());
    auto ast = parse("name = nonexistent");
    auto removed = repo->remove(ast.get());

    test(removed.removed.empty() && removed.failed.empty() &&
         std::filesystem::exists(tmp.path() / "MADO" / "20260101-120000"));
}

static void test_init_creates_mado() {
    Temp_Dir tmp;

    auto repo = Repository::init(tmp.path(), true);
    test(std::filesystem::is_directory(tmp.path() / "MADO") &&
         repo.root() == tmp.path() / "MADO" &&
         std::filesystem::is_regular_file(repo.root() / "templates" / "note.md") &&
         std::filesystem::is_regular_file(repo.root() / "templates" / "task.md"));
}

static void test_init_distinguishes_directory_case() {
    Temp_Dir tmp;
    const auto root = tmp.path() / ENTRY_DIR;
    const auto lowercase = tmp.path() / mado::common::utf8_tolower(ENTRY_DIR);
    std::filesystem::create_directory(lowercase);

    const bool names_alias = std::filesystem::exists(root);
    bool handled_case = false;
    try {
        const auto repo = Repository::init(tmp.path(), true);
        handled_case = !names_alias && repo.root() == root && Repository::open_at(tmp.path()).has_value();
    } catch (const Repository_Error &error) {
        handled_case = names_alias && std::string_view(error.what()).find(ENTRY_DIR) != std::string_view::npos
            && !Repository::open_at(tmp.path());
    }

    test(handled_case && std::filesystem::is_empty(lowercase));
}

static void test_init_restores_templates_here() {
    Temp_Dir tmp;
    const auto templates = tmp.path() / "MADO" / ".templates";
    std::filesystem::create_directories(templates);
    std::ofstream(templates / "note.md") << "changed";

    auto repo = Repository::init(tmp.path());
    std::ifstream note(templates / "note.md");
    std::string first_line;
    std::getline(note, first_line);
    test(repo.root() == tmp.path() / "MADO" &&
         first_line == "- NAME:" &&
         std::filesystem::is_regular_file(templates / "task.md"));
}

static void test_init_restores_templates_above() {
    Temp_Dir tmp;
    std::filesystem::create_directories(tmp.path() / "MADO");
    auto nested = tmp.path() / "a" / "b";
    std::filesystem::create_directories(nested);

    auto repo = Repository::init(nested);
    test(repo.root() == tmp.path() / "MADO" &&
         std::filesystem::is_regular_file(repo.root() / "templates" / "note.md") &&
         !std::filesystem::exists(nested / "MADO"));
}

static void test_init_force_allows_nested() {
    Temp_Dir tmp;
    std::filesystem::create_directories(tmp.path() / "MADO");
    auto nested = tmp.path() / "a" / "b";
    std::filesystem::create_directories(nested);

    auto repo = Repository::init(nested, true);
    test(std::filesystem::is_directory(nested / "MADO") &&
         repo.root() == nested / "MADO");
}

static void test_init_then_open() {
    Temp_Dir tmp;

    Repository::init(tmp.path(), true);
    auto repo = Repository::open(tmp.path());
    test(repo.has_value() &&
         repo->root() == tmp.path() / "MADO");
}

static void test_create() {
    Temp_Dir tmp;
    std::filesystem::create_directories(tmp.path() / "MADO");

    auto repo = Repository::open(tmp.path());
    auto e = repo->create();

    test(std::filesystem::exists(e.path()) &&
         std::filesystem::is_regular_file(e.path()) &&
         e.path().filename() == "MAIN.md" &&
         e.path().parent_path().parent_path() == tmp.path() / "MADO");
}

static void test_create_then_find() {
    Temp_Dir tmp;
    std::filesystem::create_directories(tmp.path() / "MADO");

    auto repo = Repository::open(tmp.path());
    repo->create();

    auto entries = repo->find(nullptr);
    test(entries.size() == 1 &&
         entries[0].name().empty() &&
         entries[0].priority() == 0 &&
         entries[0].status().empty() &&
         entries[0].tags().size() == 1 &&
         entries[0].tags()[0].empty() &&
         entries[0].deadline() == "99990101-000000");
}

static void test_load_all_fields_empty() {
    Temp_Dir tmp;
    make_entry(tmp.path(), "20260101-120000",
               "- NAME:\n"
               "- PRIORITY:\n"
               "- TAGS:\n"
               "- STATUS:\n"
               "- DEADLINE:\n");

    auto repo = Repository::open(tmp.path());
    auto entries = repo->find(nullptr);

    test(entries.size() == 1 &&
         entries[0].name().empty() &&
         entries[0].priority() == 0 &&
         entries[0].tags().size() == 1 &&
         entries[0].tags()[0].empty() &&
         entries[0].status().empty() &&
         entries[0].deadline() == "99990101-000000" &&
         entries[0].time() == "20260101-120000");
}

static void test_load_all_fields_whitespace() {
    Temp_Dir tmp;
    make_entry(tmp.path(), "20260101-120000",
               "- NAME:   \n"
               "- PRIORITY:   \n"
               "- TAGS:   \n"
               "- STATUS:   \n"
               "- DEADLINE:   \n");

    auto repo = Repository::open(tmp.path());
    auto entries = repo->find(nullptr);

    test(entries.size() == 1 &&
         entries[0].name().empty() &&
         entries[0].priority() == 0 &&
         entries[0].tags().size() == 1 &&
         entries[0].tags()[0].empty() &&
         entries[0].status().empty() &&
         entries[0].deadline() == "99990101-000000");
}

static void test_create_rejects_dotdot_slash_in_suffix() {
    Temp_Dir tmp;
    std::filesystem::create_directories(tmp.path() / "MADO");
    auto repo = Repository::open(tmp.path());

    bool rejected = false;
    try {
        repo->create("../");
    } catch (const Repository_Error &) {
        rejected = true;
    }

    auto it = std::filesystem::directory_iterator(tmp.path() / "MADO");
    test(rejected && it == std::filesystem::directory_iterator{});
}

static void test_create_rejects_missing_or_non_file_template() {
    bool rejected = true;
    for (bool directory_instead_of_file : {false, true}) {
        Temp_Dir tmp;
        const auto templates = tmp.path() / "MADO" / "templates";
        std::filesystem::create_directories(templates);
        if (directory_instead_of_file)
            std::filesystem::create_directory(templates / "missing.md");

        auto repo = Repository::open(tmp.path());
        try {
            repo->create("", "missing");
            rejected = false;
        } catch (const Repository_Error &error) {
            rejected &= std::string(error.what()).find("not found") != std::string::npos;
        }
        const auto first = std::filesystem::directory_iterator(repo->root());
        rejected &= first != std::filesystem::directory_iterator{} &&
                    first->path() == templates &&
                    std::distance(first, std::filesystem::directory_iterator{}) == 1;
    }
    test(rejected);
}

static void test_suffix_error_characters() {
    Temp_Dir tmp;
    const auto repo = Repository::init(tmp.path(), true);
    std::string message;

    try {
        repo.create("bad.");
    } catch (const std::runtime_error &error) {
        message = error.what();
    }

    test(message == R"(Invalid suffix 'bad.': must not contain '/', '\\', ':', '\r', '\n', '.')");
}

static void test_create_rejects_line_breaks() {
    Temp_Dir tmp;
    const auto repo = Repository::init(tmp.path(), true);
    bool rejected = true;

    for (const auto *name : {"bad\rname", "bad\nname"}) {
        try {
            repo.create(name);
            rejected = false;
        } catch (const std::runtime_error &error) {
            rejected &= std::string(error.what()).starts_with("Invalid suffix");
        }

        try {
            repo.create("", std::string(name));
            rejected = false;
        } catch (const std::runtime_error &error) {
            rejected &= std::string(error.what()).starts_with("Invalid template name");
        }
    }

    test(rejected && std::distance(std::filesystem::directory_iterator(repo.root()),
                                  std::filesystem::directory_iterator{}) == 1);
}

static void test_markdown_extensions() {
    bool correct = true;
    for (const auto *extension : MARKDOWN_EXTENSIONS) {
        Temp_Dir tmp;
        const auto repo = Repository::init(tmp.path(), true);
        const auto template_path = repo.root() / TEMPLATE_DIR_NAMES[0] /
                                   (std::string("custom") + extension);
        std::ofstream(template_path) << "- NAME: custom extension\n";
        const auto created = repo.create("", std::string("custom"));
        correct &= created.path().filename() == ENTRY_FILE;
        const auto renamed = created.path().parent_path() /
                             (std::string(ENTRY_FILE_STEM) + extension);
        std::filesystem::rename(created.path(), renamed);
        const auto entries = repo.find(nullptr, true);
        const auto parallel = repo.find(nullptr, true, 2);
        correct &= entries.size() == 1 && parallel.size() == 1 &&
                   entries[0].path() == renamed && entries[0].name() == "custom extension";
        const auto original_time = std::filesystem::last_write_time(renamed);
        const auto index = repo.dump_mtimes();
        std::filesystem::last_write_time(renamed, original_time - std::chrono::hours(1));
        repo.restore_mtimes(index, true);
        correct &= std::filesystem::last_write_time(renamed) == original_time;
        if (renamed != created.path()) {
            std::ofstream(created.path()) << "- NAME: preferred\n";
            const auto preferred = repo.find(nullptr);
            correct &= preferred.size() == 1 && preferred[0].name() == "preferred";
        }
    }
    test(correct);
}

static void test_create_dotted_template_name() {
    Temp_Dir tmp;
    const auto repo = Repository::init(tmp.path(), true);
    std::ofstream(repo.root() / "templates" / "note.work.md") << "- NAME: dotted template\n";

    const auto entry = repo.create("", std::string("note.work"));

    test(entry.name() == "dotted template" && std::filesystem::is_regular_file(entry.path()));
}

static void test_mtimes_round_trip() {
    Temp_Dir tmp;
    const auto second = make_entry(tmp.path(), "20260102-000000 suffix.v1", "second");
    const auto first = make_entry(tmp.path(), "20260101-000000", "first");
    const auto repo = Repository::open(tmp.path());
    const auto from_sys = [](auto time) {
#ifdef _MSC_VER
        return std::chrono::clock_cast<std::filesystem::file_time_type::clock>(
            std::chrono::time_point_cast<std::filesystem::file_time_type::duration>(time));
#else
        return std::filesystem::file_time_type::clock::from_sys(time);
#endif
    };
    const auto time = from_sys(
        std::chrono::sys_time<std::chrono::nanoseconds>{std::chrono::nanoseconds{1700000000123456789LL}});
    std::filesystem::last_write_time(first / "MAIN.md", time);
    std::filesystem::last_write_time(second / "MAIN.md",
        from_sys(
            std::chrono::sys_time<std::chrono::nanoseconds>{std::chrono::nanoseconds{-123456789012345600LL}}));
    const auto original_first = std::filesystem::last_write_time(first / "MAIN.md");
    const auto original_second = std::filesystem::last_write_time(second / "MAIN.md");
    repo->dump_mtimes();
    std::ifstream in(repo->root() / "mtimes", std::ios::binary);
    const std::string contents(std::istreambuf_iterator<char>(in), {});
    std::filesystem::last_write_time(first / "MAIN.md", time + std::chrono::hours(24));
    std::filesystem::last_write_time(second / "MAIN.md", time + std::chrono::hours(48));
    repo->restore_mtimes();
    std::ifstream entry(first / "MAIN.md");
    std::string text;
    entry >> text;
    test(std::filesystem::last_write_time(first / "MAIN.md") == original_first &&
         std::filesystem::last_write_time(second / "MAIN.md") == original_second &&
         contents.starts_with("mado-mtimes-v1 unix-nanoseconds\n") &&
         contents.find("20260101-000000") < contents.find("20260102-000000 suffix.v1") &&
         text == "first");
}

static void test_mtimes_unix_timestamps() {
    Temp_Dir tmp;
    const auto main = make_entry(tmp.path(), "20260101-000000", "entry") / ENTRY_FILE;
    const auto repo = Repository::open(tmp.path());
    const auto index = repo->root() / "mtimes";
    bool correct = true;

    // Exact 100 ns values also fit the Windows filesystem clock. Exercise both
    // sides of the Unix epoch and MSVC's June 2018 file-clock conversion cutoff.
    for (int64_t ticks : {int64_t{-123456789012345600LL}, int64_t{-100}, int64_t{0},
                          int64_t{100}, int64_t{1527811199999999900LL},
                          int64_t{1527811200000000000LL}, int64_t{1700000000123456700LL}}) {
        const std::string contents = "mado-mtimes-v1 unix-nanoseconds\n"
                                     "\"20260101-000000\"\t" + std::to_string(ticks) + "\n";
        std::ofstream(index, std::ios::binary) << contents;
        repo->restore_mtimes();
        const auto restored = std::filesystem::last_write_time(main);
        repo->dump_mtimes();
        std::ifstream in(index, std::ios::binary);
        correct &= std::string(std::istreambuf_iterator<char>(in), {}) == contents;
        in.close();
        std::filesystem::last_write_time(main, restored + std::chrono::hours(24));
        repo->restore_mtimes();
        correct &= std::filesystem::last_write_time(main) == restored;
    }

    test(correct);
}

static void test_mtimes_keep_newer() {
    Temp_Dir tmp;
    const auto newer = make_entry(tmp.path(), "20260101-000000", "newer") / "MAIN.md";
    const auto older = make_entry(tmp.path(), "20260102-000000", "older") / "MAIN.md";
    const auto equal = make_entry(tmp.path(), "20260103-000000", "equal") / "MAIN.md";
    const auto repo = Repository::open(tmp.path());
    const auto time = std::filesystem::file_time_type::clock::now() - std::chrono::hours(48);

    for (const auto &main : {newer, older, equal})
        std::filesystem::last_write_time(main, time);
    const auto indexed = std::filesystem::last_write_time(equal);
    repo->dump_mtimes();

    std::filesystem::last_write_time(newer, indexed + std::chrono::hours(24));
    std::filesystem::last_write_time(older, indexed - std::chrono::hours(24));
    const auto newer_time = std::filesystem::last_write_time(newer);
    repo->restore_mtimes({}, false, true);

    test(std::filesystem::last_write_time(newer) == newer_time &&
         std::filesystem::last_write_time(older) == indexed &&
         std::filesystem::last_write_time(equal) == indexed);
}

static void test_mtimes_index_precedence() {
    Temp_Dir tmp;
    const auto main = make_entry(tmp.path(), "20260101-000000", "entry") / "MAIN.md";
    const auto repo = Repository::open(tmp.path());
    const auto base = std::filesystem::last_write_time(main) - std::chrono::hours(24);
    const char *names[] = {"mtimes", ".mtimes", "_mtimes"};
    std::vector<std::filesystem::file_time_type> saved;

    for (unsigned i = 0; i < 3; ++i) {
        std::filesystem::last_write_time(main, base + std::chrono::hours(i));
        saved.push_back(std::filesystem::last_write_time(main));
        repo->dump_mtimes(repo->root() / names[i]);
    }

    bool ordered = true;
    for (unsigned i = 0; i < 3; ++i) {
        std::filesystem::last_write_time(main, base + std::chrono::hours(10));
        repo->restore_mtimes();
        ordered &= std::filesystem::last_write_time(main) == saved[i];
        std::filesystem::remove(repo->root() / names[i]);
    }

    test(ordered);
}

static void test_mtimes_index_path_selection() {
    Temp_Dir tmp;
    const auto main = make_entry(tmp.path(), "20260101-000000", "entry") / "MAIN.md";
    const auto repo = Repository::open(tmp.path());
    const auto original = std::filesystem::last_write_time(main);
    repo->dump_mtimes(repo->root() / ".mtimes");
    std::filesystem::create_directory(repo->root() / "mtimes");
    std::filesystem::last_write_time(main, original + std::chrono::hours(24));
    repo->restore_mtimes();
    const bool restored = std::filesystem::last_write_time(main) == original;

    bool rejected = false;
    try {
        repo->restore_mtimes(tmp.path() / "missing-index");
    } catch (const std::runtime_error &error) {
        rejected = std::string(error.what()).starts_with("Cannot read mtime index");
    }

    test(restored && rejected);
}

static void test_mtimes_invalid_preferred_index() {
    Temp_Dir tmp;
    const auto main = make_entry(tmp.path(), "20260101-000000", "entry") / "MAIN.md";
    const auto repo = Repository::open(tmp.path());
    repo->dump_mtimes(repo->root() / ".mtimes");
    std::ofstream(repo->root() / "mtimes") << "invalid header\n";
    std::filesystem::last_write_time(main, std::filesystem::last_write_time(main) + std::chrono::hours(24));
    const auto changed = std::filesystem::last_write_time(main);

    bool rejected = false;
    try {
        repo->restore_mtimes();
    } catch (const Repository_Error &error) {
        rejected = std::string(error.what()).starts_with("Invalid mtime index header");
    }

    test(rejected && std::filesystem::last_write_time(main) == changed);
}

static void test_mtimes_empty_custom_index() {
    Temp_Dir tmp;
    const auto repo = Repository::init(tmp.path(), true);
    const auto file = tmp.path() / "backup times";
    const auto dumped = repo.dump_mtimes(file);
    const auto restored = repo.restore_mtimes(file);
    std::ifstream in(file);
    const std::string contents(std::istreambuf_iterator<char>(in), {});
    test(dumped == file && restored == file && contents == "mado-mtimes-v1 unix-nanoseconds\n" &&
         !std::filesystem::exists(repo.root() / "mtimes"));
}

static void test_mtimes_relocated_repository() {
    Temp_Dir tmp;
    const auto dir = make_entry(tmp.path(), "20260101-000000", "original");
    const auto repo = Repository::open(tmp.path());
    const auto original = std::filesystem::last_write_time(dir / "MAIN.md");
    repo->dump_mtimes();
    const auto extra = make_entry(tmp.path(), "20260102-000000", "not in index");
    const auto extra_time = std::filesystem::last_write_time(extra / "MAIN.md");
    const auto moved = tmp.path() / "moved";
    std::filesystem::create_directory(moved);
    std::filesystem::rename(repo->root(), moved / "MADO");
    const auto relocated = Repository::open(moved);
    const auto main = relocated->root() / dir.filename() / "MAIN.md";
    std::filesystem::last_write_time(main, original + std::chrono::hours(24));
    relocated->restore_mtimes();
    test(std::filesystem::last_write_time(main) == original &&
         std::filesystem::last_write_time(relocated->root() / extra.filename() / "MAIN.md") == extra_time);
}

static void test_mtimes_missing_main_file() {
    Temp_Dir tmp;
    const auto first = make_entry(tmp.path(), "20260101-000000", "first");
    const auto second = make_entry(tmp.path(), "20260102-000000", "second");
    const auto repo = Repository::open(tmp.path());
    repo->dump_mtimes();
    const auto changed = std::filesystem::last_write_time(first / "MAIN.md") + std::chrono::hours(24);
    std::filesystem::last_write_time(first / "MAIN.md", changed);
    const auto expected = std::filesystem::last_write_time(first / "MAIN.md");
    std::filesystem::remove(second / "MAIN.md");
    bool rejected = false;
    try {
        repo->restore_mtimes({}, true);
    } catch (const std::runtime_error &) {
        rejected = true;
    }
    test(rejected && std::filesystem::last_write_time(first / "MAIN.md") == expected);
}

static void test_mtimes_skips_missing_files() {
    Temp_Dir tmp;
    const auto first = make_entry(tmp.path(), "20260101-000000", "deleted directory");
    const auto middle = make_entry(tmp.path(), "20260102-000000", "existing");
    const auto last = make_entry(tmp.path(), "20260103-000000", "deleted file");
    const auto repo = Repository::open(tmp.path());
    const auto original = std::filesystem::last_write_time(middle / "MAIN.md");
    repo->dump_mtimes();
    std::filesystem::remove_all(first);
    std::filesystem::remove(last / "MAIN.md");
    std::filesystem::last_write_time(middle / "MAIN.md", original + std::chrono::hours(24));
    repo->restore_mtimes();
    test(std::filesystem::last_write_time(middle / "MAIN.md") == original &&
         !std::filesystem::exists(first) && !std::filesystem::exists(last / "MAIN.md"));
}

static bool check_mtimes_symlink(bool directory_link, bool strict) {
    Temp_Dir tmp;
    const auto regular = make_entry(tmp.path(), "20260101-000000", "regular") / "MAIN.md";
    const auto linked_dir = make_entry(tmp.path(), "20260102-000000", "linked");
    const auto linked_file = linked_dir / "MAIN.md";
    const auto repo = Repository::open(tmp.path());
    const auto original = std::filesystem::last_write_time(regular);
    const auto linked_original = std::filesystem::last_write_time(linked_file);
    repo->dump_mtimes();

    const auto target = tmp.path() / "target";
    std::error_code error;
    if (directory_link) {
        std::filesystem::rename(linked_dir, target);
        std::filesystem::create_directory_symlink(target, linked_dir, error);
    } else {
        std::filesystem::rename(linked_file, target);
        std::filesystem::create_symlink(target, linked_file, error);
    }
    if (error) {
        bool unavailable = error == std::errc::permission_denied ||
                           error == std::errc::operation_not_permitted ||
                           error == std::errc::operation_not_supported;
#if defined(_WIN32)
        constexpr int symlink_privilege_not_held = 1314;
        unavailable |= error.category() == std::system_category() &&
                       error.value() == symlink_privilege_not_held;
#endif
        if (!unavailable)
            throw std::filesystem::filesystem_error("Cannot create test symlink", linked_dir, error);
        std::printf("SKIP: cannot create symlink: %s\n", error.message().c_str());
        return true;
    }

    const auto target_file = directory_link ? target / "MAIN.md" : target;
    std::filesystem::last_write_time(regular, original + std::chrono::hours(24));
    std::filesystem::last_write_time(target_file, linked_original + std::chrono::hours(24));
    const auto changed = std::filesystem::last_write_time(regular);
    const auto target_time = std::filesystem::last_write_time(target_file);

    bool rejected = false;
    try {
        repo->restore_mtimes({}, strict);
    } catch (const std::runtime_error &failure) {
        if (!std::string(failure.what()).starts_with("Invalid symbolic link entry"))
            throw;
        rejected = true;
    }

    return rejected == strict && std::filesystem::last_write_time(target_file) == target_time &&
           std::filesystem::last_write_time(regular) == (strict ? changed : original);
}

static void test_mtimes_skips_symlinks() {
    test(check_mtimes_symlink(true, false) && check_mtimes_symlink(false, false));
}

static void test_mtimes_strict_rejects_symlinks() {
    test(check_mtimes_symlink(true, true) && check_mtimes_symlink(false, true));
}

static void test_mtimes_invalid_records() {
    Temp_Dir tmp;
    const auto dir = make_entry(tmp.path(), "20260101-000000", "original");
    const auto repo = Repository::open(tmp.path());
    const auto original = std::filesystem::last_write_time(dir / "MAIN.md");
    const auto index = repo->root() / "mtimes";
    const std::string valid = "\"20260101-000000\" 1700000000000000000\n";
    const std::string invalid[] = {
        "", "wrong header\n",
        "mado-mtimes-v1 unix-nanoseconds\n" + valid + valid,
        "mado-mtimes-v1 unix-nanoseconds\n" + valid + "\"../outside\" 1\n",
        "mado-mtimes-v1 unix-nanoseconds\n" + valid + "\"bad\\\\name\" 1\n",
        "mado-mtimes-v1 unix-nanoseconds\n" + valid + "\"bad:name\" 1\n",
        "mado-mtimes-v1 unix-nanoseconds\n" + valid + "\"\" 1\n",
        "mado-mtimes-v1 unix-nanoseconds\n" + valid + "\".\" 1\n",
        "mado-mtimes-v1 unix-nanoseconds\n" + valid + "\"broken\" nope\n",
        "mado-mtimes-v1 unix-nanoseconds\n" + valid + "\"broken\" 99999999999999999999999999999\n",
        "mado-mtimes-v1 unix-nanoseconds\n" + valid + "\"broken\" 1 trailing\n",
    };
    bool rejected = true;
    for (const auto &contents : invalid) {
        std::ofstream(index, std::ios::binary) << contents;
        try {
            repo->restore_mtimes();
            rejected = false;
        } catch (const std::runtime_error &) {
            rejected &= std::filesystem::last_write_time(dir / "MAIN.md") == original;
        }
    }
    test(rejected);
}

static void test_mtimes_atomic_replacement() {
    Temp_Dir tmp;
    const auto repo = Repository::init(tmp.path(), true);
    const auto destination = tmp.path() / "index";
    const auto previous = tmp.path() / "previous";
    std::ofstream(destination) << "previous index";
    std::filesystem::create_hard_link(destination, previous);

    const auto result = repo.dump_mtimes(destination);
    std::ifstream in(destination, std::ios::binary);
    const std::string contents(std::istreambuf_iterator<char>(in), {});
    std::ifstream old(previous, std::ios::binary);
    const std::string old_contents(std::istreambuf_iterator<char>(old), {});

    test(result == destination && contents == "mado-mtimes-v1 unix-nanoseconds\n" &&
         old_contents == "previous index" &&
         std::distance(std::filesystem::directory_iterator(tmp.path()),
                       std::filesystem::directory_iterator{}) == 3);
}

#ifndef _WIN32
static void test_mtimes_replaces_symlink() {
    Temp_Dir tmp;
    const auto repo = Repository::init(tmp.path(), true);
    const auto destination = tmp.path() / "index";
    const auto target = tmp.path() / "target";
    std::ofstream(target) << "previous index";
    std::filesystem::create_symlink(target, destination);

    repo.dump_mtimes(destination);
    std::ifstream in(target, std::ios::binary);
    const std::string contents(std::istreambuf_iterator<char>(in), {});
    std::ifstream index(destination, std::ios::binary);
    const std::string index_contents(std::istreambuf_iterator<char>(index), {});
    test(!std::filesystem::is_symlink(destination) && contents == "previous index" &&
         index_contents == "mado-mtimes-v1 unix-nanoseconds\n");
}

static void test_mtimes_failed_write() {
    Temp_Dir tmp;
    const auto repo = Repository::init(tmp.path(), true);
    const auto destination = tmp.path() / "index";
    std::ofstream(destination) << "previous index";

    struct File_Size_Limit {
        rlimit previous{};
        decltype(std::signal(SIGXFSZ, SIG_IGN)) handler;

        File_Size_Limit() {
            if (getrlimit(RLIMIT_FSIZE, &previous) != 0)
                throw std::runtime_error("Cannot read file size limit");

            handler = std::signal(SIGXFSZ, SIG_IGN);
        }

        ~File_Size_Limit() {
            setrlimit(RLIMIT_FSIZE, &previous);
            std::signal(SIGXFSZ, handler);
        }
    };

    bool rejected = false;
    {
        File_Size_Limit limit;
        auto restricted = limit.previous;
        restricted.rlim_cur = 0;
        if (setrlimit(RLIMIT_FSIZE, &restricted) != 0)
            throw std::runtime_error("Cannot restrict file size");

        try {
            repo.dump_mtimes(destination);
        } catch (const std::runtime_error &error) {
            rejected = std::string(error.what()).starts_with("Cannot write mtime index");
        }
    }

    std::ifstream in(destination, std::ios::binary);
    const std::string contents(std::istreambuf_iterator<char>(in), {});
    test(rejected && contents == "previous index" &&
         std::distance(std::filesystem::directory_iterator(tmp.path()),
                       std::filesystem::directory_iterator{}) == 2);
}

static bool check_init_template_write_failure(rlim_t maximum) {
    Temp_Dir tmp;
    const auto repo = Repository::init(tmp.path(), true);
    const auto destination = repo.root() / "templates" / "note.md";
    std::ofstream(destination) << "previous index";

    struct File_Size_Limit {
        rlimit previous{};
        decltype(std::signal(SIGXFSZ, SIG_IGN)) handler;

        File_Size_Limit() {
            if (getrlimit(RLIMIT_FSIZE, &previous) != 0)
                throw std::runtime_error("Cannot read file size limit");

            handler = std::signal(SIGXFSZ, SIG_IGN);
        }

        ~File_Size_Limit() {
            setrlimit(RLIMIT_FSIZE, &previous);
            std::signal(SIGXFSZ, handler);
        }
    };

    bool rejected = false;
    {
        File_Size_Limit limit;
        auto restricted = limit.previous;
        restricted.rlim_cur = maximum;
        if (setrlimit(RLIMIT_FSIZE, &restricted) != 0)
            throw std::runtime_error("Cannot restrict file size");

        try {
            Repository::init(tmp.path(), true);
        } catch (const std::runtime_error &error) {
            rejected = std::string(error.what()).starts_with("Cannot write template");
        }
    }

    std::ifstream in(destination, std::ios::binary);
    const std::string contents(std::istreambuf_iterator<char>(in), {});
    return rejected && contents == "previous index" &&
         std::distance(std::filesystem::directory_iterator(destination.parent_path()),
                       std::filesystem::directory_iterator{}) == 2;
}

static void test_init_failed_template_write() {
    test(check_init_template_write_failure(0));
}

static void test_init_partial_template_write() {
    constexpr rlim_t partial_file_size = 8;
    test(check_init_template_write_failure(partial_file_size));
}

#endif

static void test_mtimes_failed_replacement() {
    Temp_Dir tmp;
    const auto repo = Repository::init(tmp.path(), true);
    const auto destination = tmp.path() / "index";
    std::filesystem::create_directory(destination);
    std::ofstream(destination / "previous") << "previous index";

    bool rejected = false;
    try {
        repo.dump_mtimes(destination);
    } catch (const std::runtime_error &) {
        rejected = true;
    }

    std::ifstream in(destination / "previous", std::ios::binary);
    const std::string contents(std::istreambuf_iterator<char>(in), {});
    test(rejected && contents == "previous index" &&
         std::distance(std::filesystem::directory_iterator(tmp.path()),
                       std::filesystem::directory_iterator{}) == 2);
}

static void test_init_failed_template_replacement() {
    Temp_Dir tmp;
    const auto repo = Repository::init(tmp.path(), true);
    const auto destination = repo.root() / "templates" / "note.md";
    std::filesystem::remove(destination);
    std::filesystem::create_directory(destination);
    std::ofstream(destination / "previous") << "previous template";

    bool rejected = false;
    try {
        Repository::init(tmp.path(), true);
    } catch (const std::runtime_error &) {
        rejected = true;
    }

    std::ifstream in(destination / "previous", std::ios::binary);
    const std::string contents(std::istreambuf_iterator<char>(in), {});
    test(rejected && contents == "previous template" &&
         std::distance(std::filesystem::directory_iterator(destination.parent_path()),
                       std::filesystem::directory_iterator{}) == 2);
}

#ifndef _WIN32
static void test_init_replaces_template_symlink() {
    Temp_Dir tmp;
    const auto repo = Repository::init(tmp.path(), true);
    const auto destination = repo.root() / "templates" / "note.md";
    const auto target = tmp.path() / "original";
    std::ofstream(target) << "previous template";
    std::filesystem::remove(destination);
    std::filesystem::create_symlink(target, destination);

    Repository::init(tmp.path(), true);
    std::ifstream in(target, std::ios::binary);
    const std::string contents(std::istreambuf_iterator<char>(in), {});
    std::ifstream note(destination, std::ios::binary);
    const std::string note_contents(std::istreambuf_iterator<char>(note), {});
    test(!std::filesystem::is_symlink(destination) && contents == "previous template" &&
         note_contents == "- NAME:\n- TAGS:\n" &&
         std::distance(std::filesystem::directory_iterator(destination.parent_path()),
                       std::filesystem::directory_iterator{}) == 2);
}
#endif

static void test_mtimes_io_errors() {
    Temp_Dir tmp;
    const auto dir = make_entry(tmp.path(), "20260101-000000", "original");
    const auto repo = Repository::open(tmp.path());
    bool missing = false;
    bool unwritable = false;
    bool protected_entry = false;
    try {
        repo->restore_mtimes();
    } catch (const std::runtime_error &) {
        missing = true;
    }
    try {
        repo->dump_mtimes(tmp.path() / "missing" / "index");
    } catch (const std::runtime_error &) {
        unwritable = true;
    }
    try {
        repo->dump_mtimes(dir / "MAIN.md");
    } catch (const std::runtime_error &) {
        protected_entry = true;
    }
    std::ifstream in(dir / "MAIN.md");
    std::string contents;
    in >> contents;
    test(missing && unwritable && protected_entry && contents == "original");
}

#ifndef _WIN32
static bool check_create_io_failure(int resource, rlim_t maximum) {
    Temp_Dir tmp;
    const auto repo = Repository::init(tmp.path(), true);
    const auto existing = make_entry(tmp.path(), "20260102-000000", "original");
    const auto entries_before = std::distance(std::filesystem::directory_iterator(repo.root()),
                                            std::filesystem::directory_iterator{});

    struct Resource_Limit {
        int resource;
        rlimit previous{};
        decltype(std::signal(SIGXFSZ, SIG_IGN)) handler = SIG_DFL;

        explicit Resource_Limit(int selected) : resource(selected) {
            if (getrlimit(resource, &previous) != 0)
                throw std::runtime_error("Cannot read resource limit");

            if (resource == RLIMIT_FSIZE)
                handler = std::signal(SIGXFSZ, SIG_IGN);
        }

        ~Resource_Limit() {
            setrlimit(resource, &previous);
            if (resource == RLIMIT_FSIZE)
                std::signal(SIGXFSZ, handler);
        }
    };

    bool rejected = false;
    {
        Resource_Limit limit(resource);
        auto restricted = limit.previous;
        restricted.rlim_cur = maximum;
        if (setrlimit(resource, &restricted) != 0)
            throw std::runtime_error("Cannot restrict resource limit");

        try {
            repo.create("-io-failure");
        } catch (const Repository_Error &) {
            // The failure must come from writing MAIN.md, after mkdir succeeds.
        } catch (const std::runtime_error &error) {
            const std::string message = error.what();
            rejected = message.starts_with("Cannot write ") &&
                       message.find(repo.root().string()) != std::string::npos &&
                       message.ends_with("-io-failure/" + std::string(ENTRY_FILE));
        }
    }

    std::ifstream in(existing / ENTRY_FILE, std::ios::binary);
    const std::string content(std::istreambuf_iterator<char>(in), {});
    return rejected && content == "original" &&
           std::distance(std::filesystem::directory_iterator(repo.root()),
                         std::filesystem::directory_iterator{}) == entries_before;
}

static void test_create_failed_file_open() {
    test(check_create_io_failure(RLIMIT_NOFILE, 0));
}

static void test_create_failed_write() {
    test(check_create_io_failure(RLIMIT_FSIZE, 0));
}

static void test_create_partial_write() {
    constexpr rlim_t partial_file_size = 8;
    test(check_create_io_failure(RLIMIT_FSIZE, partial_file_size));
}
#endif

static void test_create_timestamp_collision() {
    Temp_Dir tmp;
    const auto repo = Repository::init(tmp.path(), true);

    // Reserve a bounded clock window so crossing a second cannot make the test flaky.
    constexpr std::time_t collision_window_seconds = 120;
    const auto now = std::time(nullptr);
    const std::string suffix = "-collision";
    for (std::time_t offset = -collision_window_seconds; offset <= collision_window_seconds; ++offset)
        make_entry(tmp.path(), mado::common::format_timestamp_utc(now + offset) + suffix, "original");

    bool rejected = false;
    try {
        repo.create(suffix);
    } catch (const Repository_Error &error) {
        rejected = std::string(error.what()).find("already exists") != std::string::npos;
    }

    bool preserved = true;
    size_t count = 0;
    for (const auto &dir : std::filesystem::directory_iterator(repo.root())) {
        if (!dir.path().filename().string().ends_with(suffix))
            continue;
        ++count;
        std::ifstream in(dir.path() / ENTRY_FILE);
        const std::string content(std::istreambuf_iterator<char>(in), {});
        preserved &= content == "original";
    }
    test(rejected && preserved && count == 2 * collision_window_seconds + 1);
}

static void test_create_after_repository_replaced_with_file() {
    Temp_Dir tmp;
    const auto repo = Repository::init(tmp.path(), true);
    std::filesystem::remove_all(repo.root());
    std::ofstream(repo.root()) << "replacement";

    bool rejected = false;
    try {
        repo.create();
    } catch (const Repository_Error &) {
        // An OS failure must not be reported as invalid repository input.
    } catch (const std::runtime_error &error) {
        rejected = std::string(error.what()).find(repo.root().string()) != std::string::npos;
    }
    std::ifstream in(repo.root());
    const std::string content(std::istreambuf_iterator<char>(in), {});
    test(rejected && content == "replacement");
}

static void test_create_after_repository_removed() {
    Temp_Dir tmp;
    const auto repo = Repository::init(tmp.path(), true);
    std::filesystem::remove_all(repo.root());

    bool rejected = false;
    try {
        repo.create();
    } catch (const Repository_Error &) {
    } catch (const std::runtime_error &error) {
        rejected = std::string(error.what()).find("Cannot create") != std::string::npos &&
                   std::string(error.what()).find(repo.root().string()) != std::string::npos;
    }
    test(rejected && !std::filesystem::exists(repo.root()));
}

static void test_find_after_repository_removed() {
    Temp_Dir tmp;
    const auto repo = Repository::init(tmp.path(), true);
    std::filesystem::remove_all(repo.root());

    bool rejected = false;
    try {
        repo.find(nullptr);
    } catch (const std::filesystem::filesystem_error &error) {
        rejected = error.path1() == repo.root() &&
                   error.code() == std::errc::no_such_file_or_directory;
    }

    test(rejected);
}

static void test_iteration_rejects_non_directory_repository() {
    Temp_Dir tmp;
    const auto repo = Repository::init(tmp.path(), true);
    std::filesystem::remove_all(repo.root());
    std::ofstream(repo.root()) << "not a directory";

    // Preserve the native directory-iteration error. MSVC maps Windows'
    // ERROR_DIRECTORY to invalid_argument rather than POSIX not_a_directory.
    std::error_code iteration_error;
    const std::filesystem::directory_iterator probe(repo.root(), iteration_error);
    bool correct = bool(iteration_error);
    for (size_t workers : {size_t{1}, size_t{4}}) {
        bool find_rejected = false;
        bool remove_rejected = false;
        try {
            repo.find(nullptr, false, workers);
        } catch (const std::filesystem::filesystem_error &error) {
            find_rejected = error.path1() == repo.root() &&
                            error.code() == iteration_error;
        }

        try {
            repo.remove(nullptr, workers);
        } catch (const std::filesystem::filesystem_error &error) {
            remove_rejected = error.path1() == repo.root() &&
                              error.code() == iteration_error;
        }
        correct &= find_rejected && remove_rejected;
    }

    bool callback_called = false;
    bool iteration_rejected = false;
    try {
        repo.for_each_matching(nullptr, [&](mado::entry::Entry) {
            callback_called = true;
            return true;
        });
    } catch (const std::filesystem::filesystem_error &error) {
        iteration_rejected = error.path1() == repo.root() &&
                             error.code() == iteration_error;
    }

    test(correct && iteration_rejected && !callback_called &&
         std::filesystem::is_regular_file(repo.root()));
}

static void test_find_skips_regular_files() {
    Temp_Dir tmp;
    const auto repo = Repository::init(tmp.path(), true);
    std::ofstream(repo.root() / "20260101-000000") << "not an entry directory";
    const auto dir = make_entry(tmp.path(), "20260102-000000", "- NAME: valid\n");
    const auto entries = repo.find(nullptr);

    test(entries.size() == 1 && entries[0].path() == dir / ENTRY_FILE && entries[0].name() == "valid");
}

static void test_create_rejects_nul_template_name() {
    Temp_Dir tmp;
    const auto repo = Repository::init(tmp.path(), true);
    bool rejected = false;
    try {
        const std::string template_name = std::string("note") + '\0' + "other";
        repo.create("", template_name);
    } catch (const Repository_Error &) {
        rejected = true;
    }

    test(rejected && repo.find(nullptr).empty());
}

// entry point

int main() {
    std::vector<Test_Case> tests = {
#ifndef _WIN32
        {"Opened file mtime", "preserve pre-epoch timestamp rounding to clock precision", test_opened_file_mtime_preserves_clock_precision},
#endif
        {"Header line limit boundary", "accept exact byte limits with LF, CRLF or EOF", test_header_line_limit_boundary},
        {"Header block boundaries", "preserve fields and body across read boundaries", test_header_block_boundaries},
        {"Body blocks", "preserve null bytes, Unicode and long body lines", test_body_blocks_preserve_bytes},
        {"Header line limit errors", "reject oversized lines in all loading modes without deletion", test_header_line_limit_errors},
        {"Header limit without LF", "count a final CR toward the header line limit", test_header_limit_unterminated_cr},
        {"Body line lengths", "preserve unlimited lines after the metadata header", test_body_lines_have_no_length_limit},
        {"Create oversized metadata", "report the header limit and clean up the new entry", test_create_reports_oversized_metadata},
        {"Header views", "retain owned metadata and original body after buffer reuse", test_header_views_keep_owned_values},
        {"Header null bytes", "keep byte-delimited tags and reject invalid priority", test_header_views_preserve_null_bytes},
        {"Find worker counts", "preserve filtering, order, and bodies across worker counts", test_find_worker_counts},
        {"Parallel find empty", "handle empty and removed repositories", test_find_parallel_empty_or_missing_repository},
        {"Parallel find errors", "propagate errors and join workers", test_find_parallel_propagates_errors},
        {"Zero workers", "reject zero without loading or deleting entries", test_zero_worker_count},
        {"Parallel remove loading", "keep confirmation and deletion sequential", test_remove_parallel_loading},
        {"Create collision", "preserve existing entries on timestamp collision", test_create_timestamp_collision},
        {"Create replaced repository", "report OS failure without changing the replacement file", test_create_after_repository_replaced_with_file},
        {"Create removed repository", "report missing parent without leaving artifacts", test_create_after_repository_removed},
        {"Find removed repository", "report directory iteration failure after removal", test_find_after_repository_removed},
        {"Iteration rejects non-directory", "report a replaced repository without callbacks or deletion", test_iteration_rejects_non_directory_repository},
        {"Find skips files", "ignore timestamp-named regular files", test_find_skips_regular_files},
        {"Create NUL template", "reject embedded NUL before creating an entry", test_create_rejects_nul_template_name},
        {"Explicit body loading", "load text with or without a body filter", test_explicit_body_loading},
        {"Conditional body loading", "detect body inside logical expressions and lists", test_body_loading_follows_query},
        {"Metadata-only loading", "leave body empty for metadata queries and create", test_metadata_queries_do_not_load_body},
        {"Body search", "full text without attachments or changes to any", test_find_body},
        {"Suffix error characters", "describe the validation set without hidden control characters", test_suffix_error_characters},
        {"Create rejects line breaks", "reject CR and LF before creating files", test_create_rejects_line_breaks},
        {"Markdown extensions", "load templates and entries and round-trip mtimes for every suffix", test_markdown_extensions},
        {"Create dotted template", "retain dots in template names", test_create_dotted_template_name},
        {"Mtimes round trip", "preserve exact times and contents", test_mtimes_round_trip},
        {"Mtimes Unix timestamps", "preserve Unix epochs and file-clock conversion boundaries", test_mtimes_unix_timestamps},
        {"Mtimes keep newer", "preserve newer times and restore older or equal ones", test_mtimes_keep_newer},
        {"Mtimes index precedence", "discover default, hidden, and underscored indexes in order", test_mtimes_index_precedence},
        {"Mtimes index path selection", "skip directories and respect explicit paths", test_mtimes_index_path_selection},
        {"Mtimes invalid preferred index", "do not fall back from corrupt indexes", test_mtimes_invalid_preferred_index},
        {"Mtimes empty custom index", "explicit destination and empty repository", test_mtimes_empty_custom_index},
        {"Mtimes relocated repository", "restore after moving without absolute paths", test_mtimes_relocated_repository},
        {"Mtimes missing MAIN.md", "strict validation finishes before restoring", test_mtimes_missing_main_file},
        {"Mtimes skips missing files", "restore existing entries despite missing targets", test_mtimes_skips_missing_files},
        {"Mtimes skips symlinks", "restore ordinary entries without changing symlink targets", test_mtimes_skips_symlinks},
        {"Mtimes strict rejects symlinks", "report symlinks before restoring any times", test_mtimes_strict_rejects_symlinks},
        {"Mtimes invalid records", "reject the entire invalid index before writes", test_mtimes_invalid_records},
        {"Mtimes atomic replacement", "replace without truncating the previous file", test_mtimes_atomic_replacement},
#ifndef _WIN32
        {"Mtimes replaces symlink", "preserve the symlink target", test_mtimes_replaces_symlink},
        {"Init partial template write", "preserve template after partial write", test_init_partial_template_write},
        {"Init failed template write", "preserve template and clean temporary storage", test_init_failed_template_write},
        {"Init replaces template symlink", "preserve the symlink target", test_init_replaces_template_symlink},
        {"Mtimes failed write", "preserve previous index after a write failure", test_mtimes_failed_write},
        {"Create failed file open", "remove new directory when MAIN.md cannot be opened", test_create_failed_file_open},
        {"Create failed write", "remove empty MAIN.md and new directory after a write failure", test_create_failed_write},
        {"Create partial write", "remove partially written MAIN.md and preserve existing entries", test_create_partial_write},
#endif
        {"Init failed template replacement", "preserve destination and clean temporary storage", test_init_failed_template_replacement},
        {"Mtimes failed replacement", "preserve destination and clean temporary storage", test_mtimes_failed_replacement},
        {"Mtimes I/O errors", "missing input and protected destinations", test_mtimes_io_errors},
        {"Open finds MADO", "Repository::open finds MADO in cwd", test_open_finds_mado},
        {"Open finds MADO above", "Repository::open walks up the tree", test_open_finds_mado_above},
        {"Open returns nullopt", "no MADO anywhere", test_open_returns_nullopt_when_missing},
        {"Service file types", "validate templates, indexes and write destinations", test_service_file_types},
        {"Invalid service directories", "skip wrong types and broken links for all template directory names", test_invalid_service_directories},
        {"Service directory links", "follow external template directory links and skip files", test_service_directory_links},
        {"Repository object types", "follow directory links and skip invalid candidates", test_repository_object_types},
        {"Entry object types", "follow valid links and require exact MAIN.md spelling", test_entry_object_types},
#ifndef _WIN32
        {"Special repository objects", "skip FIFOs, sockets and device links", test_special_repository_objects},
#endif
        {"Repository directory case variants", "require exact MADO spelling for every case variant", test_repository_directory_case_variants},
        {"Markdown filename case variants", "require exact stem and suffix case in find and mtime operations", test_markdown_filename_case_variants},
        {"Open skips lowercase directory", "only the exact repository directory name matches", test_open_skips_lowercase_directory},
        {"For each matching", "visit matching entries through the public API", test_for_each_matching_filters_entries},
        {"Stop matching iteration", "stop after the callback returns false", test_for_each_matching_stops_on_false},
        {"Find empty repo", "no entries", test_find_empty_repo},
        {"Find one entry", "single entry with fields", test_find_one_entry},
        {"Find skips non-timestamp dirs", "non-timestamp dirs ignored", test_find_skips_non_timestamp_dirs},
        {"Find skips entries without MAIN.md", "missing MAIN.md", test_find_skips_entry_without_main_md},
        {"Find skips non-regular MAIN.md", "skip entry files that are directories", test_find_skips_non_regular_main_file},
        {"Find multiple entries", "3 entries", test_find_multiple_entries},
        {"Find filter name", "name = 'fix bug'", test_find_filter_name},
        {"Find filter status", "status = opened", test_find_filter_status},
        {"Find filter tags", "tag = crit", test_find_filter_tags},
        {"Find filter no match", "no entries match", test_find_filter_no_match},
        {"Load all fields", "NAME, PRIORITY, TAGS, STATUS, DEADLINE", test_load_all_fields},
        {"Load defaults", "only NAME, rest are defaults", test_load_defaults},
        {"Load all fields empty", "all 5 fields present but empty -> defaults", test_load_all_fields_empty},
        {"Load all fields whitespace", "all 5 fields present but whitespace -> defaults", test_load_all_fields_whitespace},
        {"Load invalid priority ignored", "PRIORITY: abc -> 0", test_load_invalid_priority_ignored},
        {"Load priority too large ignored", "PRIORITY: 1000 -> 0", test_load_priority_too_large_ignored},
        {"Load invalid deadline ignored", "DEADLINE: not-a-date -> default", test_load_invalid_deadline_ignored},
        {"Load empty tags", "TAGS: -> ['']", test_load_empty_tags},
        {"Load tags with spaces", "TAGS:  bug ,  crit , feature", test_load_tags_with_spaces},
        {"Load unicode name", "name = лалала matches ЛАЛАЛА", test_load_unicode_name},
        {"Find Unicode metadata", "filter loaded Unicode names, tags, and statuses", test_find_unicode_metadata},
        {"Load duplicate tags", "TAGS: bug, bug, crit, bug -> [bug, crit]", test_load_duplicate_tags_ignored},
        {"Load tags empty token", "TAGS: tag1,,tag2 -> [tag1, '', tag2]", test_load_tags_with_empty_token},
        {"Load tags empty token at end", "TAGS: tag1, -> [tag1, '']", test_load_tags_with_empty_token_at_end},
        {"Load tags empty token at start", "TAGS: ,tag1 -> ['', tag1]", test_load_tags_with_empty_token_at_start},
        {"Load repeated field ignored", "NAME/STATUS taken from first occurrence", test_load_repeated_field_ignored},
        {"Load entry dir suffix", "20260920-215549-serr", test_load_entry_suffix_dir},
        {"Load entry old T separator", "20260920T215549 -> 20260920-215549", test_load_entry_old_t_separator},
        {"Remove", "name = b removes only b", test_remove},
        {"Remove with predicate", "confirm only matching entries and preserve rejected ones", test_remove_with_predicate},
        {"Remove partial failure", "continue after an OS deletion error", test_remove_partial_failure},
        {"Remove all failed", "return failed entries and OS errors", test_remove_all_failed},
        {"Remove no match", "nothing removed", test_remove_no_match},
        {"Init creates MADO", "init creates MADO/ and returns repo", test_init_creates_mado},
        {"Init distinguishes directory case", "init leaves a lowercase directory untouched", test_init_distinguishes_directory_case},
        {"Init restores templates here", "init restores templates in existing MADO/", test_init_restores_templates_here},
        {"Init restores templates above", "init restores templates in ancestor MADO/", test_init_restores_templates_above},
        {"Init force allows nested", "init -force creates nested MADO/", test_init_force_allows_nested},
        {"Init then open", "open finds MADO/ created by init", test_init_then_open},
        {"Create", "create makes MAIN.md", test_create},
        {"Create then find", "created entry is found by find", test_create_then_find},
        {"Create rejects ../ suffix", "../ rejected, no leftover dir", test_create_rejects_dotdot_slash_in_suffix},
        {"Create rejects unusable templates", "missing or non-file template leaves no entry", test_create_rejects_missing_or_non_file_template},
    };
    return run_tests(tests, "repository: ");
}
