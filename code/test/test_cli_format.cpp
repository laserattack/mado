#include "test_utils.hpp"

#include "../cli/entry_info_format.hpp"

#include <sstream>
#include <string>

static void test_json_string_rejects_invalid_utf8() {
    std::ostringstream output;
    output << "previous";
    bool rejected = false;
    try {
        cli::print_json_string("invalid\xff", output);
    } catch (const mado::entry::Entry_Error &error) {
        rejected = std::string(error.what()) == "Invalid UTF-8 in JSON output";
    }

    test(rejected && output.str() == "previous");
}

#ifndef _WIN32
static void test_jsonl_rejects_invalid_path() {
    mado::entry::Entry entry;
    entry.set_path(std::string("invalid\xff"));
    entry.set_name("Valid");
    const auto formatter = cli::make_entry_info_formatter(cli::Entry_Info_Format::Jsonl);
    std::ostringstream output;
    output << "previous\n";
    bool rejected = false;
    try {
        formatter->write(entry, output);
    } catch (const mado::entry::Entry_Error &error) {
        rejected = std::string(error.what()) == "Invalid UTF-8 in JSON output";
    }

    const bool preserved = output.str() == "previous\n";
    cli::Hidden_Entry_Fields hidden;
    hidden.path = true;
    formatter->write(entry, output, hidden);

    test(rejected && preserved && output.str().find("\"name\":\"Valid\"") != std::string::npos &&
         output.str().find("\"path\"") == std::string::npos);
}
#endif

int main() {
    const std::vector<Test_Case> tests = {
        {"Invalid JSON string", "reject before writing the opening quote", test_json_string_rejects_invalid_utf8},
#ifndef _WIN32
        {"Invalid JSONL path", "preserve previous output and allow hidden invalid paths", test_jsonl_rejects_invalid_path},
#endif
    };
    return run_tests(tests, "cli format: ");
}
