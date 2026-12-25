#include <elfpatcher/linux/LinuxDesktopEntryWriter.hpp>
#include <domain/Types.hpp>
#include <io/FileWriter.hpp>
#include <io/NativePath.hpp>
#include <io/PngValidation.hpp>
#include "prx/libkernel/AppMetadata/include/ParamJsonParser.hpp"
#include "prx/libkernel/AppMetadata/include/ParamSfoParser.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

namespace Elfpatcher::Linux {

namespace {

bool fileExists(const std::filesystem::path& path) {
    std::error_code error;
    const bool result = std::filesystem::exists(path, error);
    if (error) throw Domain::RelinkerException("Cannot inspect '" + Io::Utf8Path(path) + "': " + error.message());
    return result;
}

std::vector<std::uint8_t> readPng(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) throw Domain::RelinkerException("Cannot open icon '" + Io::Utf8Path(path) + "'");
    std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
    try {
        Io::Png::Validate(bytes);
    } catch (const std::invalid_argument& error) {
        throw Domain::RelinkerException("Invalid icon PNG '" + Io::Utf8Path(path) + "': " + error.what());
    }
    return bytes;
}

std::string cleanTitle(const std::string& title) {
    std::string withoutMarks;
    for (std::size_t i = 0; i < title.size(); ++i) {
        const std::string_view rest(title.data() + i, title.size() - i);
        if (rest.starts_with("\xe2\x84\xa2")) { i += 2; continue; }
        if (rest.starts_with("\xc2\xae") || rest.starts_with("\xc2\xa9")) { i += 1; continue; }
        const auto c = static_cast<unsigned char>(title[i]);
        withoutMarks += c < 0x20 || c == 0x7f ? ' ' : title[i];
    }
    std::string result;
    for (const char c : withoutMarks) {
        if (c == ' ' && (result.empty() || result.back() == ' ')) continue;
        result += c;
    }
    if (!result.empty() && result.back() == ' ') result.pop_back();
    return result;
}

std::string title(const std::filesystem::path& sceSysDirectory, const std::filesystem::path& executablePath) {
    const bool json = fileExists(sceSysDirectory / "param.json");
    const auto paramPath = sceSysDirectory / (json ? "param.json" : "param.sfo");
    if (!json && !fileExists(paramPath)) return Io::Utf8Path(executablePath.stem());
    std::string parsed;
    try {
        parsed = cleanTitle((json ? parseParamJson(paramPath) : parseParamSfo(paramPath)).title);
    } catch (const std::exception& e) {
        throw Domain::RelinkerException("Invalid '" + Io::Utf8Path(paramPath) + "': " + e.what());
    }
    return parsed.empty() ? Io::Utf8Path(executablePath.stem()) : parsed;
}

std::string escapeValue(const std::string& value) {
    std::string result;
    bool leading = true;
    for (const char c : value) {
        if (c == '\\') result += "\\\\";
        else if (c == ' ' && leading) result += "\\s";
        else result += c;
        leading = leading && c == ' ';
    }
    return result;
}

void requirePrintable(const std::filesystem::path& path) {
    const auto text = Io::Utf8Path(path);
    const bool control = std::any_of(text.begin(), text.end(), [](const char c) {
        const auto byte = static_cast<unsigned char>(c);
        return byte < 0x20 || byte == 0x7f;
    });
    if (control) throw Domain::RelinkerException("Cannot write a desktop entry for '" + text + "': the path contains a control character");
}

std::string quoteExec(const std::string& path) {
    std::string result = "\"";
    for (const char c : path) {
        if (c == '"' || c == '`' || c == '$' || c == '\\') result += '\\';
        if (c == '%') result += '%';
        result += c;
    }
    return escapeValue(result + "\"");
}

}

std::optional<LinuxDesktopEntry> LinuxDesktopEntryWriter::Prepare(const std::filesystem::path& sceSysDirectory, const std::filesystem::path& executablePath) const {
    const auto iconSource = sceSysDirectory / "icon0.png";
    if (!fileExists(iconSource)) return std::nullopt;
    requirePrintable(executablePath);
    LinuxDesktopEntry entry;
    entry.Icon = readPng(iconSource);
    const auto name = title(sceSysDirectory, executablePath);
    entry.IconPath = executablePath;
    entry.IconPath += ".png";
    entry.EntryPath = executablePath;
    entry.EntryPath += ".desktop";
    const auto executable = Io::Utf8Path(executablePath);
    const auto command = (executable.find_first_of("%=") == std::string::npos ? "" : "sh -c " + quoteExec("exec \"$1\"") + " sh ") + quoteExec(executable);
    entry.Text = "[Desktop Entry]\n"
                 "Type=Application\n"
                 "Name=" + escapeValue(name) + "\n"
                 "Exec=" + command + "\n"
                 "Path=" + escapeValue(Io::Utf8Path(executablePath.parent_path())) + "\n"
                 "Icon=" + escapeValue(Io::Utf8Path(entry.IconPath)) + "\n"
                 "Terminal=false\n"
                 "Categories=Game;\n";
    return entry;
}

std::filesystem::path LinuxDesktopEntryWriter::Write(const LinuxDesktopEntry& entry) const {
    Io::FileWriter writer;
    writer.Write(Io::Utf8Path(entry.IconPath), entry.Icon);
    writer.Write(Io::Utf8Path(entry.EntryPath), std::vector<std::uint8_t>(entry.Text.begin(), entry.Text.end()));

    std::error_code error;
    std::filesystem::permissions(entry.EntryPath, std::filesystem::perms::owner_exec | std::filesystem::perms::group_exec | std::filesystem::perms::others_exec, std::filesystem::perm_options::add, error);
    if (error) throw Domain::RelinkerException("Cannot mark desktop entry '" + Io::Utf8Path(entry.EntryPath) + "' executable: " + error.message());
    return entry.EntryPath;
}

}
