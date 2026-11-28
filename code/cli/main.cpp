#include "command.hpp"
#include "flag_context.hpp"

#include <cstdio>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <system_error>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

int main(int argc, char **argv) {
#ifdef _WIN32
    DWORD console_mode = 0;
    if (GetConsoleMode(GetStdHandle(STD_INPUT_HANDLE), &console_mode) && !SetConsoleCP(CP_UTF8)) {
        const auto error = std::error_code(GetLastError(), std::system_category());
        fprintf(stderr, "Cannot set console input encoding: %s\n", error.message().c_str());
        return 1;
    }

    if ((GetConsoleMode(GetStdHandle(STD_OUTPUT_HANDLE), &console_mode) ||
         GetConsoleMode(GetStdHandle(STD_ERROR_HANDLE), &console_mode)) && !SetConsoleOutputCP(CP_UTF8)) {
        const auto error = std::error_code(GetLastError(), std::system_category());
        fprintf(stderr, "Cannot set console output encoding: %s\n", error.message().c_str());
        return 1;
    }
#endif

    std::string program_name = (argc > 0) ? argv[0] : "mado";

    // Parse global flags (before the command name).
    cli::Flag_Context c(program_name.c_str());

    char *directory = nullptr;
    c.add_string(&directory, {"C", "-working-dir"}, "", "Change to this directory before running");

    if (!flag_c_parse(c, argc - 1, argv + 1)) {
        flag_c_print_error(c, stderr);
        return 1;
    }

    argc = flag_c_rest_argc(c);
    argv = flag_c_rest_argv(c);

    // Change directory if -C was given.
    if (directory[0] != '\0') {
        std::error_code ec;
        std::filesystem::current_path(directory, ec);
        if (ec) {
            fprintf(stderr, "Cannot change to %s: %s\n", directory, ec.message().c_str());
            return 1;
        }
    }

    if (argc <= 0) {
        cli::print_available_commands();
        fprintf(stderr, "\n");
        fprintf(stderr, "No command is provided\n");
        return 1;
    }

    std::string command_name = argv[0];

    const cli::Command *cmd = cli::find_command(command_name);
    if (!cmd) {
        cli::print_available_commands();
        fprintf(stderr, "\n");
        fprintf(stderr, "Unknown command: %s\n", command_name.c_str());
        return 1;
    }

    try {
        const bool success = cmd->run(program_name, argc - 1, argv + 1);

        std::cout.flush();
        const int flush_result = std::fflush(stdout);
        if (!std::cout || flush_result == EOF || std::ferror(stdout)) {
            fprintf(stderr, "Cannot write standard output\n");
            return 1;
        }

        return success ? 0 : 1;
    } catch (const std::runtime_error &e) {
        fprintf(stderr, "%s\n", e.what());
        return 1;
    }
}
