#include <algorithm>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "check.h"
#include "config.h"
#include "console.h"
#include "converter.h"
#include "encodings.h"
#include "i18n.h"
#include "office.h"
#include "options.h"
#include "paths.h"
#include "str.h"

namespace {

using namespace dornix;

struct Option {
    const char* name;
    const char* about;
};
constexpr Option kOptions[] = {
    {"-c, --convert NEW-FILE", N_("convert the file without opening a window: dornix table.xlsx -c table.csv")},
    {"-e, --encoding NAME", N_("file encoding (utf-8, cp1251, koi8-r, cp866 ...)")},
    {"-r, --read", N_("open the files in reading mode (FB2, EPUB, DOCX, ODT, TXT, HTML, Markdown)")},
    {"-d, --diff", N_("compare two texts side by side")},
    {"--check", N_("check encrypted files: ask for the password, read everything, change nothing")},
    {"-V, --version", N_("show the version")},
    {"-h, --help", N_("show this help")},
};

void print_help() {
    std::string text = _s("usage: dornix [program] [options] [files]") + "\n\n" +
                       _s("Dornix Office - text, sheets, database, slides, calendar and contacts in the terminal.") +
                       "\n\n" + _s("name of a program, files to open, or both; nothing - the home screen") + "\n\n" +
                       _s("Programs:") + "\n";
    for (const ProgramInfo& info : all_programs()) {
        text += "  " + str::pad(info.name, 12) + _s(info.about) + "\n";
    }
    text += "\n";
    for (const Option& option : kOptions) {
        text += "  " + str::pad(option.name, 24) + _s(option.about) + "\n";
    }
    console::print_line(str::trim_end(text));
}

int usage_error(const std::string& text) {
    console::print_error("dornix: " + text + "\n" + _s("See dornix --help."));
    return 2;
}

int run(const std::vector<std::filesystem::path>& arguments) {
    const std::string first = first_language();
    set_language(first.empty() ? Config::load().language : first);
    OfficeArguments asked;
    std::optional<std::filesystem::path> convert;
    bool check = false;
    bool only_files = false;
    for (size_t i = 0; i < arguments.size(); ++i) {
        const std::string text = to_display(arguments[i]);
        std::optional<std::string> encoding;
        const bool has_next = i + 1 < arguments.size();
        if (only_files || text.size() < 2 || text[0] != '-') {
            asked.files.push_back(arguments[i]);
        } else if (text == "--") {
            only_files = true;
        } else if (text == "-h" || text == "--help") {
            print_help();
            return 0;
        } else if (text == "-V" || text == "--version") {
            console::print_line("Dornix Office " DNX_VERSION);
            return 0;
        } else if (text == "-r" || text == "--read") {
            asked.read = true;
        } else if (text == "-d" || text == "--diff") {
            asked.compare = true;
        } else if (text == "--check") {
            check = true;
        } else if (text == "-c" || text == "--convert" || text == "-e" || text == "--encoding") {
            if (!has_next) {
                return usage_error(str::say("%s needs a value", text));
            }
            ++i;
            if (text == "-c" || text == "--convert") {
                convert = arguments[i];
            } else {
                encoding = to_display(arguments[i]);
            }
        } else if (text.starts_with("--encoding=")) {
            encoding = text.substr(text.find('=') + 1);
        } else if (text.starts_with("--convert=")) {
            convert = paths::from_text(wide(text.substr(text.find('=') + 1)));
        } else {
            return usage_error(str::say("unknown option: %s", text));
        }
        if (encoding) {
            asked.encoding = encodings::from_name(*encoding);
            if (!asked.encoding) {
                return usage_error(str::say("unknown encoding: %s", *encoding));
            }
        }
    }
    if (check) {
        return asked.files.empty() ? usage_error(_s("--check needs a file")) : check_files(asked.files);
    }
    if (convert) {
        return asked.files.size() != 1 ? usage_error(_s("--convert needs one file"))
                                       : convert_file(asked.files[0], *convert);
    }
    if (asked.compare && asked.files.size() != 2) {
        return usage_error(_s("--diff needs two files"));
    }
    if (!asked.files.empty() && !paths::find(asked.files[0])) {
        if (const ProgramInfo* info = program_info(to_display(asked.files[0]))) {
            asked.program = info->name;
            asked.files.erase(asked.files.begin());
        }
    }
    return run_office(asked);
}

int run_safely(const std::vector<std::filesystem::path>& arguments) {
    try {
        return run(arguments);
    } catch (const std::exception& error) {
        console::print_error(std::string("dornix: ") + error.what());
        return 1;
    }
}

}  // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
    return run_safely({argv + 1, argv + argc});
}
#else
int main(int argc, char** argv) {
    return run_safely({argv + 1, argv + argc});
}
#endif
