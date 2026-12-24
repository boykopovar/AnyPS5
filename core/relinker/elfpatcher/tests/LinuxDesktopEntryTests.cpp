#include <elfpatcher/linux/LinuxDesktopEntryWriter.hpp>
#include <domain/Types.hpp>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

const std::vector<std::uint8_t> Png{
    0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x01,
    0x00, 0x00, 0x00, 0x01, 0x08, 0x06, 0x00, 0x00, 0x00, 0x1f, 0x15, 0xc4, 0x89, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x44, 0x41,
    0x54, 0x78, 0x9c, 0x63, 0xf8, 0xcf, 0xc0, 0xf0, 0x1f, 0x00, 0x05, 0x00, 0x01, 0xff, 0x89, 0x99, 0x3d, 0x1d, 0x00, 0x00,
    0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82};

std::vector<std::uint8_t> withIhdrCrc(std::vector<std::uint8_t> bytes) {
    std::uint32_t crc = 0xffffffffu;
    for (std::size_t index = 12; index < 29; ++index) {
        crc ^= bytes[index];
        for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0u);
    }
    crc ^= 0xffffffffu;
    for (std::size_t index = 0; index < 4; ++index) bytes[29 + index] = static_cast<std::uint8_t>(crc >> (24 - 8 * index));
    return bytes;
}

void require(const bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

void writeBytes(const std::filesystem::path& path, const std::vector<std::uint8_t>& bytes) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream stream(path, std::ios::binary);
    stream.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

void writeText(const std::filesystem::path& path, const std::string& text) {
    writeBytes(path, std::vector<std::uint8_t>(text.begin(), text.end()));
}

std::vector<std::uint8_t> readBytes(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
}

std::string param(const std::string& title) {
    return R"({"titleId": "PPSA00000", "defaultLanguage": "en-US", "localizedParameters": {"en-US": {"titleName": ")" + title + R"("}}})";
}

std::vector<std::uint8_t> sfo(const std::string& title) {
    const std::string keys("TITLE\0TITLE_ID\0\0", 16);
    std::string data = title + '\0';
    const auto titleBytes = static_cast<std::uint32_t>(data.size());
    data += std::string("CUSA00000\0", 10);
    std::vector<std::uint8_t> bytes{0, 'P', 'S', 'F'};
    const auto word = [&](const std::uint32_t value) {
        for (int shift = 0; shift < 32; shift += 8) bytes.push_back(static_cast<std::uint8_t>(value >> shift));
    };
    for (const std::uint32_t value : {0x101u, 52u, 68u, 2u, 0x02040000u, titleBytes, titleBytes, 0u, 0x02040006u, 10u, 10u, titleBytes}) word(value);
    bytes.insert(bytes.end(), keys.begin(), keys.end());
    bytes.insert(bytes.end(), data.begin(), data.end());
    return bytes;
}

std::map<std::string, std::string> readEntry(const std::filesystem::path& path) {
    std::ifstream stream(path);
    std::string line;
    std::getline(stream, line);
    require(line == "[Desktop Entry]", "Missing [Desktop Entry] group in " + path.string());
    std::map<std::string, std::string> fields;
    while (std::getline(stream, line)) {
        const auto separator = line.find('=');
        require(separator != std::string::npos, "Malformed desktop entry line: " + line);
        fields[line.substr(0, separator)] = line.substr(separator + 1);
    }
    return fields;
}

void requireField(const std::map<std::string, std::string>& fields, const std::string& key, const std::string& expected) {
    const auto found = fields.find(key);
    require(found != fields.end() && found->second == expected, key + " is '" + (found == fields.end() ? "<missing>" : found->second) + "', expected '" + expected + "'");
}

std::filesystem::path write(const std::filesystem::path& sceSys, const std::filesystem::path& executable) {
    const Elfpatcher::Linux::LinuxDesktopEntryWriter writer;
    const auto entry = writer.Prepare(sceSys, executable);
    return entry ? writer.Write(*entry) : std::filesystem::path{};
}

void requireFailure(const std::filesystem::path& sceSys, const std::filesystem::path& executable, const std::string& reason) {
    try {
        Elfpatcher::Linux::LinuxDesktopEntryWriter().Prepare(sceSys, executable);
    } catch (const Domain::RelinkerException& e) {
        require(std::string(e.what()).find(reason) != std::string::npos, "Failure does not name " + reason + ": " + e.what());
        require(!std::filesystem::exists(executable.string() + ".desktop") && !std::filesystem::exists(executable.string() + ".png"), "Files written despite the failure");
        return;
    }
    throw std::runtime_error("Prepare succeeded despite " + reason);
}

void run(const std::filesystem::path& root) {
    require(write(root / "none" / "sce_sys", root / "none" / "out" / "game").empty(), "Desktop entry written without icon0.png");
    require(!std::filesystem::exists(root / "none" / "out"), "Files written without icon0.png");

    const auto titledSceSys = root / "titled" / "game" / "sce_sys";
    const auto titled = root / "titled" / "out dir" / "game";
    writeBytes(titledSceSys / "icon0.png", Png);
    writeText(titledSceSys / "param.json", param("Some™ Game®:\\n  Edition© "));
    std::filesystem::create_directories(titled.parent_path());
    require(write(titledSceSys, titled) == titled.string() + ".desktop", "Unexpected desktop entry path");
    const auto fields = readEntry(titled.string() + ".desktop");
    requireField(fields, "Type", "Application");
    requireField(fields, "Name", "Some Game: Edition");
    requireField(fields, "Exec", "\"" + titled.string() + "\"");
    requireField(fields, "Path", titled.parent_path().string());
    requireField(fields, "Icon", titled.string() + ".png");
    requireField(fields, "Terminal", "false");
    require(readBytes(titled.string() + ".png") == Png, "Icon bytes changed");
    const auto permissions = std::filesystem::status(titled.string() + ".desktop").permissions();
    require((permissions & std::filesystem::perms::owner_exec) != std::filesystem::perms::none, "Desktop entry is not executable");

    const auto untitledSceSys = root / "untitled" / "game" / "sce_sys";
    const auto untitled = root / "untitled" / "out" / "100% $HOME";
    writeBytes(untitledSceSys / "icon0.png", Png);
    std::filesystem::create_directories(untitled.parent_path());
    write(untitledSceSys, untitled);
    const auto untitledFields = readEntry(untitled.string() + ".desktop");
    requireField(untitledFields, "Name", "100% $HOME");
    requireField(untitledFields, "Exec", R"xxx(sh -c "exec \\"\\$1\\"" sh ")xxx" + (root / "untitled" / "out").string() + "/100%% \\\\$HOME\"");

    const auto equals = root / "untitled" / "out" / "game=edition";
    write(untitledSceSys, equals);
    requireField(readEntry(equals.string() + ".desktop"), "Exec", R"xxx(sh -c "exec \\"\\$1\\"" sh ")xxx" + equals.string() + "\"");

    const auto leadingSpace = root / "untitled" / "out" / "  game";
    for (const bool emptyTitle : {false, true}) {
        if (emptyTitle) writeText(untitledSceSys / "param.json", param("™®©"));
        write(untitledSceSys, leadingSpace);
        const auto leadingSpaceFields = readEntry(leadingSpace.string() + ".desktop");
        requireField(leadingSpaceFields, "Name", "\\s\\sgame");
        requireField(leadingSpaceFields, "Exec", "\"" + leadingSpace.string() + "\"");
    }

    const auto sfoSceSys = root / "sfo" / "app0" / "sce_sys";
    const auto sfoTitled = root / "sfo" / "out" / "app";
    writeBytes(sfoSceSys / "icon0.png", Png);
    writeBytes(sfoSceSys / "param.sfo", sfo("Some™ PS4 Game"));
    std::filesystem::create_directories(sfoTitled.parent_path());
    write(sfoSceSys, sfoTitled);
    requireField(readEntry(sfoTitled.string() + ".desktop"), "Name", "Some PS4 Game");
    writeText(sfoSceSys / "param.json", param("Preferred"));
    write(sfoSceSys, sfoTitled);
    requireField(readEntry(sfoTitled.string() + ".desktop"), "Name", "Preferred");

    const auto badPngSceSys = root / "badpng" / "game" / "sce_sys";
    writeText(badPngSceSys / "icon0.png", "GIF89a" + std::string(40, '\0'));
    std::filesystem::create_directories(root / "badpng" / "out");
    requireFailure(badPngSceSys, root / "badpng" / "out" / "game", "icon0.png");

    const auto structurallyBad = root / "invalid-structure" / "sce_sys";
    const auto untouched = root / "invalid-structure" / "out" / "game";
    std::vector<std::vector<std::uint8_t>> invalid;
    auto zeroWidth = Png;
    zeroWidth[19] = 0;
    invalid.push_back(withIhdrCrc(zeroWidth));
    auto badCrc = Png;
    badCrc[32] ^= 1;
    invalid.push_back(badCrc);
    auto noData = Png;
    noData.erase(noData.begin() + 33, noData.end() - 12);
    invalid.push_back(noData);
    auto truncated = Png;
    truncated.pop_back();
    invalid.push_back(truncated);
    auto noEnd = Png;
    noEnd.resize(noEnd.size() - 12);
    invalid.push_back(noEnd);
    auto trailing = Png;
    trailing.push_back(0);
    invalid.push_back(trailing);
    for (const auto& bytes : invalid) {
        writeBytes(structurallyBad / "icon0.png", bytes);
        requireFailure(structurallyBad, untouched, "icon0.png");
    }
    writeBytes(structurallyBad / "icon0.png", Png);
    require(Elfpatcher::Linux::LinuxDesktopEntryWriter().Prepare(structurallyBad, untouched).has_value(), "Valid PNG retry failed");

    const auto badParamSceSys = root / "badparam" / "game" / "sce_sys";
    writeBytes(badParamSceSys / "icon0.png", Png);
    writeText(badParamSceSys / "param.json", "{");
    std::filesystem::create_directories(root / "badparam" / "out");
    requireFailure(badParamSceSys, root / "badparam" / "out" / "game", "param.json");
    std::filesystem::remove(badParamSceSys / "param.json");
    writeText(badParamSceSys / "param.sfo", "{");
    requireFailure(badParamSceSys, root / "badparam" / "out" / "game", "param.sfo");

    const auto controlSceSys = root / "control" / "game" / "sce_sys";
    writeBytes(controlSceSys / "icon0.png", Png);
    for (const char control : {'\n', '\t', '\r', '\x7f'}) {
        const auto directory = root / "control" / (std::string("out") + control + "dir");
        std::filesystem::create_directories(directory);
        requireFailure(controlSceSys, directory / "game", "control character");
    }
}

}

int main() {
    const auto root = std::filesystem::temp_directory_path() /
                      ("anyps5-desktop-entry-tests-" + std::to_string(std::random_device{}()));
    std::filesystem::remove_all(root);
    try {
        run(root);
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        std::filesystem::remove_all(root);
        return 1;
    }
    std::filesystem::remove_all(root);
    return 0;
}
