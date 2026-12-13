#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libkernel/AppMetadata/include/AppMetadata.hpp"
#include "tests/CommandLineArgument.hpp"
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace {

void Require(bool value) {
    if (!value) std::abort();
}

int CheckNoIcon(const std::filesystem::path& root) {
    std::filesystem::current_path(root);
    Require(!HasAppIcon_nid_postfix());
    bool threw = false;
    try {
        GetAppIconData_nid_postfix();
    } catch (const std::runtime_error& error) {
        threw = std::string_view(error.what()).find("icon not available") != std::string_view::npos;
    }
    Require(threw);
    return 0;
}

int CheckValidIcon(const std::filesystem::path& root) {
    std::filesystem::current_path(root);
    Require(HasAppIcon_nid_postfix());
    const auto icon = GetAppIconData_nid_postfix();
    Require(icon.bytes != nullptr);
    Require(icon.size == 16);
    constexpr std::uint8_t expectedSig[8] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};
    Require(std::memcmp(icon.bytes, expectedSig, sizeof(expectedSig)) == 0);
    const auto icon2 = GetAppIconData_nid_postfix();
    Require(icon.bytes == icon2.bytes && icon.size == icon2.size);
    Require(HasAppIcon_nid_postfix());
    return 0;
}

void RequireIconThrow(std::string_view expectedMessage) {
    for (int attempt = 0; attempt < 2; ++attempt) {
        bool threw = false;
        try {
            HasAppIcon_nid_postfix();
        } catch (const std::runtime_error& error) {
            threw = std::string_view(error.what()).find(expectedMessage) != std::string_view::npos;
        }
        Require(threw);
    }
}

int CheckEmptyIcon(const std::filesystem::path& root) {
    std::filesystem::current_path(root);
    RequireIconThrow("icon0.png is empty or unreadable");
    return 0;
}

int CheckCorruptPng(const std::filesystem::path& root) {
    std::filesystem::current_path(root);
    RequireIconThrow("icon0.png is not a valid PNG file");
    return 0;
}

std::string BuildParamSfoWithAttribute(std::uint32_t attribute) {
    const char title[] = "Example";
    const char titleId[] = "CUSA00000";
    const char keys[28] = "ATTRIBUTE\0TITLE\0TITLE_ID\0\0";
    unsigned char bytes[118] = {
        0, 'P', 'S', 'F', 1, 1, 0, 0, 68, 0, 0, 0, 96, 0, 0, 0, 3, 0, 0, 0,
        0, 0, 4, 4, 4, 0, 0, 0, 4, 0, 0, 0, 0, 0, 0, 0,
        10, 0, 4, 2, 8, 0, 0, 0, 8, 0, 0, 0, 4, 0, 0, 0,
        16, 0, 4, 2, 10, 0, 0, 0, 10, 0, 0, 0, 12, 0, 0, 0
    };
    std::memcpy(bytes + 68, keys, sizeof(keys));
    std::memcpy(bytes + 96, &attribute, sizeof(attribute));
    std::memcpy(bytes + 100, title, sizeof(title));
    std::memcpy(bytes + 108, titleId, sizeof(titleId));
    return std::string(reinterpret_cast<const char*>(bytes), sizeof(bytes));
}

int CheckNullAttributeNoMetadata(const std::filesystem::path& root) {
    std::filesystem::current_path(root);
    try {
        Require(!GetAppParamSfoAttribute_nid_no_patch(nullptr));
    } catch (const std::exception&) {
        return 1;
    }
    return 0;
}

int CheckNullAttributeWithParamSfo(const std::filesystem::path& root) {
    std::filesystem::current_path(root);
    Require(!GetAppParamSfoAttribute_nid_no_patch(nullptr));
    std::uint32_t attribute = 0;
    Require(GetAppParamSfoAttribute_nid_no_patch(&attribute));
    Require(attribute == 0x12345678u);
    Require(!GetAppParamSfoAttribute_nid_no_patch(nullptr));
    return 0;
}

int CheckConcurrentAccess(const std::filesystem::path& root) {
    std::filesystem::current_path(root);
    std::vector<std::thread> threads;
    for (int i = 0; i < 8; ++i) {
        threads.emplace_back([] {
            Require(HasAppIcon_nid_postfix());
            const auto icon = GetAppIconData_nid_postfix();
            Require(icon.size == 16);
        });
    }
    for (auto& t : threads) t.join();
    return 0;
}

void RunCase(const std::filesystem::path& self, const char* mode, std::initializer_list<std::pair<const char*, std::string>> files) {
    auto root = std::filesystem::temp_directory_path() / ("guest_app_icon_" + std::to_string(std::random_device{}()));
    root += u8"_\u00e9\u6e2c";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root / "app0" / "sce_sys");
    for (const auto& [name, content] : files) {
        std::ofstream stream(root / "app0" / "sce_sys" / name, std::ios::binary);
        stream.write(content.data(), static_cast<std::streamsize>(content.size()));
    }
#ifdef _WIN32
    const std::wstring arguments = L"\"" + self.native() + L"\" " + std::filesystem::path(mode).native() + L" \"" + root.native() + L"\"";
    const int status = _wsystem((L"\"" + arguments + L"\"").c_str());
#else
    const int status = std::system(("\"" + self.string() + "\" " + mode + " \"" + root.string() + "\"").c_str());
#endif
    std::filesystem::remove_all(root);
    Require(status == 0);
}

}

int main(int argc, char** argv) {
    if (argc == 3) {
        const std::string_view mode = argv[1];
        if (mode == "--no-icon") return CheckNoIcon(ArgumentPath(argv, 2));
        if (mode == "--valid-icon") return CheckValidIcon(ArgumentPath(argv, 2));
        if (mode == "--empty-icon") return CheckEmptyIcon(ArgumentPath(argv, 2));
        if (mode == "--corrupt-png") return CheckCorruptPng(ArgumentPath(argv, 2));
        if (mode == "--concurrent") return CheckConcurrentAccess(ArgumentPath(argv, 2));
        if (mode == "--null-attribute-no-metadata") return CheckNullAttributeNoMetadata(ArgumentPath(argv, 2));
        if (mode == "--null-attribute-with-sfo") return CheckNullAttributeWithParamSfo(ArgumentPath(argv, 2));
        return 1;
    }

    const std::string validPng("\x89PNG\r\n\x1a\n\x00\x00\x00\rIHDR\x00\x00", 16);
    const std::string corruptPng("\x00\x01\x02\x03\x04\x05\x06\x07\x08\x09\x0a\x0b\x0c\x0d\x0e\x0f", 16);
    const std::string shortPng("\x89PNG\r\n\x1a", 7);
    const std::string emptyPng("");

    RunCase(ArgumentPath(argv, 0), "--no-icon", {});
    RunCase(ArgumentPath(argv, 0), "--valid-icon", {{"icon0.png", validPng}});
    RunCase(ArgumentPath(argv, 0), "--empty-icon", {{"icon0.png", emptyPng}});
    RunCase(ArgumentPath(argv, 0), "--corrupt-png", {{"icon0.png", corruptPng}});
    RunCase(ArgumentPath(argv, 0), "--corrupt-png", {{"icon0.png", shortPng}});
    RunCase(ArgumentPath(argv, 0), "--concurrent", {{"icon0.png", validPng}});
    RunCase(ArgumentPath(argv, 0), "--null-attribute-no-metadata", {});
    RunCase(ArgumentPath(argv, 0), "--null-attribute-with-sfo", {{"param.sfo", BuildParamSfoWithAttribute(0x12345678u)}});

    return 0;
}
