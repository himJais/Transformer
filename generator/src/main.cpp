#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <string>

#include "generator.h"

namespace {

constexpr const char* kUsage =
    "usage: mt_generate --name NAME --input INPUT.json --output OUTPUT.json --rules RULES.csv --out-dir DIR\n"
    "                   [--lookup TABLE_NAME=FILE]...\n";

bool read_file(const std::string& path, mt::gen::SourceFile& file) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        std::cerr << path << ": cannot open the file\n";
        return false;
    }
    file.name = path;
    file.text.assign(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
    return true;
}

bool write_file(const std::string& path, const std::string& text) {
    std::ofstream stream(path, std::ios::binary);
    stream << text;
    stream.close();
    if (!stream) std::cerr << path << ": cannot write the file\n";
    return static_cast<bool>(stream);
}

}  // namespace

int main(int argc, char** argv) {
    std::map<std::string, std::string> options = {
        {"--name", ""}, {"--input", ""}, {"--output", ""}, {"--rules", ""}, {"--out-dir", ""}};
    mt::gen::Configuration configuration;
    for (int i = 1; i < argc; i += 2) {
        const std::string value = i + 1 < argc ? argv[i + 1] : "";
        const std::size_t separator = value.find('=');
        if (std::string(argv[i]) == "--lookup" && separator != std::string::npos) {
            mt::gen::LookupSource lookup;
            lookup.name = value.substr(0, separator);
            if (!read_file(value.substr(separator + 1), lookup.file)) return 1;
            configuration.lookups.push_back(lookup);
            continue;
        }
        const auto option = options.find(argv[i]);
        if (option == options.end() || i + 1 >= argc) {
            std::cerr << kUsage;
            return 2;
        }
        option->second = value;
    }
    for (const auto& option : options) {
        if (option.second.empty()) {
            std::cerr << option.first << " is missing\n" << kUsage;
            return 2;
        }
    }

    configuration.name = options["--name"];
    if (!read_file(options["--input"], configuration.input) || !read_file(options["--output"], configuration.output) ||
        !read_file(options["--rules"], configuration.rules)) {
        return 1;
    }

    const mt::gen::Generated generated = mt::gen::generate(configuration);
    if (!generated.errors.empty()) {
        for (const std::string& error : generated.errors) std::cerr << "error: " << error << "\n";
        return 1;
    }
    const std::string base = options["--out-dir"] + "/" + configuration.name;
    if (!write_file(base + ".h", generated.header) || !write_file(base + ".cpp", generated.source) ||
        !write_file(base + "_report.txt", generated.report)) {
        return 1;
    }
    std::cout << generated.report;
    return 0;
}
