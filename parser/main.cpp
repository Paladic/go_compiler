// Read a UTF-8 Go source file and report syntax errors.
#include "Parser.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <vector>
#include <set>
#include <sstream>
#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#endif

extern int yydebug;

namespace {
    std::string ReadFile(const std::filesystem::path& path) {
        std::ifstream input(path, std::ios::binary);
        if (!input) throw std::runtime_error("cannot open input: " + path.u8string());
        std::string text(std::istreambuf_iterator<char>(input), {});
        if (input.bad()) throw std::runtime_error("cannot read input: " + path.u8string());
        return text;
    }

    std::vector<SourceFile> ReadProject(const std::filesystem::path& manifest) {
        std::string text = ReadFile(manifest);
        if (text.compare(0, 3, "\xEF\xBB\xBF") == 0) text.erase(0, 3);
        std::istringstream lines(text);
        std::vector<SourceFile> files;
        std::set<std::filesystem::path> seen;
        std::string line;
        while (std::getline(lines, line)) {
            const auto first = line.find_first_not_of(" \t\r");
            if (first == std::string::npos || line[first] == '#') continue;
            const auto name = line.substr(first, line.find_last_not_of(" \t\r") - first + 1);
            const auto path = manifest.parent_path() / std::filesystem::u8path(name);
            if (path.extension() != ".go" || !std::filesystem::is_regular_file(path))
                throw std::runtime_error("expected a Go source file: " + path.u8string());
            if (!seen.insert(std::filesystem::canonical(path)).second)
                throw std::runtime_error("duplicate source: " + path.u8string());
            files.push_back({path.u8string(), ReadFile(path)});
        }
        if (files.empty()) throw std::runtime_error("empty project: " + manifest.u8string());
        return files;
    }

    int Run(const std::vector<std::string>& arguments) {
        std::string filename;
        bool quiet = false;
        bool project = false;
        for (std::size_t index = 1; index < arguments.size(); ++index) {
            const std::string& argument = arguments[index];
            if (argument == "--help" || argument == "-h") {
                std::cout << "Usage: parser.exe [file.go|-|--project list.goproj] [--check] [--trace]\n";
                return 0;
            }
            if (argument == "--check") quiet = true;
            else if (argument == "--project") project = true;
            else if (argument == "--trace") yydebug = 1;
            else if (argument == "-" || (!argument.empty() && argument.front() != '-')) {
                if (!filename.empty()) throw std::runtime_error("only one input file is supported");
                filename = argument;
            } else throw std::runtime_error("unknown option: " + argument);
        }
        if (project) {
            if (filename.empty() || filename == "-") throw std::runtime_error("--project requires a manifest");
            if (!ParseFiles(ReadProject(std::filesystem::u8path(filename)))) return 1;
        } else if (filename.empty() || filename == "-") {
            std::string source(std::istreambuf_iterator<char>(std::cin), {});
            if (!ParseSource(source)) return 1;
        } else if (!ParseSource(ReadFile(std::filesystem::u8path(filename)), filename)) {
            return 1;
        }
        if (!quiet) std::cout << "Syntax OK\n";
        return 0;
    }

    std::vector<std::string> ReadArguments(int count, char* values[]) {
        std::vector<std::string> arguments;
#ifdef _WIN32
        (void)count;
        (void)values;
        int wideCount = 0;
        LPWSTR* wide = CommandLineToArgvW(GetCommandLineW(), &wideCount);
        if (!wide) throw std::runtime_error("cannot read command line");
        for (int index = 0; index < wideCount; ++index) {
            int length = WideCharToMultiByte(CP_UTF8, 0, wide[index], -1, nullptr, 0, nullptr, nullptr);
            std::string argument(length, '\0');
            WideCharToMultiByte(CP_UTF8, 0, wide[index], -1, argument.data(), length, nullptr, nullptr);
            argument.pop_back();
            arguments.push_back(std::move(argument));
        }
        LocalFree(wide);
#else
        for (int index = 0; index < count; ++index) arguments.emplace_back(values[index]);
#endif
        return arguments;
    }
}

int main(int count, char* values[]) {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
#endif
    try { return Run(ReadArguments(count, values)); }
    catch (const std::exception& error) {
        std::cerr << "parser: " << error.what() << '\n';
        return 2;
    }
}
