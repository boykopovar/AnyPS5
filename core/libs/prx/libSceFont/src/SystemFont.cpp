#include <algorithm>
#include <array>
#include <cstdlib>
#include <stdexcept>
#include <string_view>
#include <system_error>
#ifdef _WIN32
#include "prx/libc/include/HostExecutable.hpp"
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

#include "prx/libSceFont/include/FontInternal.hpp"
#include "prx/libc/include/WindowsVerbatimPath.hpp"

namespace {

constexpr std::array<std::uint32_t, 120> SYSTEM_FONT_SET_TYPES = {
    0x18070043u, 0x18070044u, 0x18070045u, 0x18070047u, 0x18070053u, 0x18070054u,
    0x18070055u, 0x18070057u, 0x180700C3u, 0x180700C4u, 0x180700C5u, 0x180700C7u,
    0x18070444u, 0x18070447u, 0x18070454u, 0x18070457u, 0x180704C4u, 0x180704C7u,
    0x18071053u, 0x18071054u, 0x18071055u, 0x18071057u, 0x18071454u, 0x18071457u,
    0x18072444u, 0x18072447u, 0x180724C4u, 0x180724C7u, 0x18073454u, 0x18073457u,
    0x180734D4u, 0x180734D7u, 0x18078044u, 0x180780C4u, 0x18079054u, 0x1807A044u,
    0x1807A0C4u, 0x1807A444u, 0x1807A4C4u, 0x1807AC44u, 0x1807ACC4u, 0x1807B054u,
    0x1807B0D4u, 0x1807B454u, 0x1807B4D4u, 0x1807BC54u, 0x1807BCD4u, 0x18080444u,
    0x18080447u, 0x18080454u, 0x18080457u, 0x180804C4u, 0x180804C7u, 0x18081454u,
    0x18081457u, 0x18082444u, 0x18082447u, 0x180824C4u, 0x180824C7u, 0x18083454u,
    0x18083457u, 0x180834D4u, 0x180834D7u, 0x1808A444u, 0x1808A4C4u, 0x1808B454u,
    0x1808B4D4u, 0x180C8044u, 0x180C80C4u, 0x180C9054u, 0x180CA044u, 0x180CA0C4u,
    0x180CAC44u, 0x180CACC4u, 0x180CB054u, 0x180CB0D4u, 0x180CBC54u, 0x180CBCD4u,
    0x18170043u, 0x18170044u, 0x18170045u, 0x18170047u, 0x18170444u, 0x18170447u,
    0x18370044u, 0x18370047u, 0x18370444u, 0x18370447u, 0x1A070543u, 0x1A070547u,
    0x1A070553u, 0x1A070557u, 0x1A0705C3u, 0x1A0705C7u, 0x1A071553u, 0x1A071557u,
    0x1A072543u, 0x1A072547u, 0x1A0725C3u, 0x1A0725C7u, 0x1A073553u, 0x1A073557u,
    0x1A0735D3u, 0x1A0735D7u, 0x1A080543u, 0x1A080547u, 0x1A080553u, 0x1A080557u,
    0x1A0805C3u, 0x1A0805C7u, 0x1A081553u, 0x1A081557u, 0x1A082543u, 0x1A082547u,
    0x1A0825C3u, 0x1A0825C7u, 0x1A083553u, 0x1A083557u, 0x1A0835D3u, 0x1A0835D7u,
};

enum class Family { Latin, LatinItalic, Typewriter, Vietnamese, Thai, Japanese, ChineseGb, Hangul, Arabic };

struct FamilyFiles {
    std::array<std::string_view, 4> system;
    std::array<std::string_view, 4> substitute;
    std::uint32_t substituteSubFont;
};

constexpr std::array<FamilyFiles, 9> FAMILY_FILES = {{
    {{"SST-Light.otf", "SST-Roman.otf", "SST-Medium.otf", "SST-Bold.otf"},
     {"NotoSans-Light.ttf", "NotoSans-Regular.ttf", "NotoSans-Medium.ttf", "NotoSans-Bold.ttf"}, 0},
    {{"SST-LightItalic.otf", "SST-Italic.otf", "SST-MediumItalic.otf", "SST-BoldItalic.otf"},
     {"NotoSans-LightItalic.ttf", "NotoSans-Italic.ttf", "NotoSans-MediumItalic.ttf", "NotoSans-BoldItalic.ttf"}, 0},
    {{"SSTTypewriter-Roman.otf", "SSTTypewriter-Roman.otf", "SSTTypewriter-Roman.otf", "SSTTypewriter-Bd.otf"},
     {"NotoSansMono-Light.ttf", "NotoSansMono-Regular.ttf", "NotoSansMono-Medium.ttf", "NotoSansMono-Bold.ttf"}, 0},
    {{"SSTVietnamese-Light.otf", "SSTVietnamese-Roman.otf", "SSTVietnamese-Medium.otf", "SSTVietnamese-Bold.otf"},
     {"NotoSans-Light.ttf", "NotoSans-Regular.ttf", "NotoSans-Medium.ttf", "NotoSans-Bold.ttf"}, 0},
    {{"SSTThai-Light.otf", "SSTThai-Roman.otf", "SSTThai-Medium.otf", "SSTThai-Bold.otf"},
     {"NotoSansThai-Light.ttf", "NotoSansThai-Regular.ttf", "NotoSansThai-Medium.ttf", "NotoSansThai-Bold.ttf"}, 0},
    {{"SSTJpPro-Regular.otf", "SSTJpPro-Regular.otf", "SSTJpPro-Regular.otf", "SSTJpPro-Bold.otf"},
     {"NotoSansCJK-Light.ttc", "NotoSansCJK-Regular.ttc", "NotoSansCJK-Medium.ttc", "NotoSansCJK-Bold.ttc"}, 0},
    {{"DFHEI5-SONY.ttf", "DFHEI5-SONY.ttf", "DFHEI5-SONY.ttf", "DFHEI5-SONY.ttf"},
     {"NotoSansCJK-Light.ttc", "NotoSansCJK-Regular.ttc", "NotoSansCJK-Medium.ttc", "NotoSansCJK-Bold.ttc"}, 2},
    {{"SCEPS4Yoongd-Light.otf", "SCEPS4Yoongd-Medium.otf", "SCEPS4Yoongd-Medium.otf", "SCEPS4Yoongd-Bold.otf"},
     {"NotoSansCJK-Light.ttc", "NotoSansCJK-Regular.ttc", "NotoSansCJK-Medium.ttc", "NotoSansCJK-Bold.ttc"}, 1},
    {{"SSTArabic-Light.otf", "SSTArabic-Roman.otf", "SSTArabic-Medium.otf", "SSTArabic-Bold.otf"},
     {"NotoSansArabic-Light.ttf", "NotoSansArabic-Regular.ttf", "NotoSansArabic-Medium.ttf", "NotoSansArabic-Bold.ttf"}, 0},
}};

Family FamilyOf(std::uint32_t fontSetType) {
    const std::uint32_t region = (fontSetType >> 16) & 0xFFu;
    const std::uint32_t scripts = (fontSetType >> 8) & 0xFEu;
    const bool vietnamese = (fontSetType & 0x10u) != 0;
    switch (region) {
        case 0x17: return Family::LatinItalic;
        case 0x37: return Family::Typewriter;
        case 0x08: return scripts == 0x04 && vietnamese ? Family::Vietnamese : Family::Japanese;
        case 0x0C: return Family::ChineseGb;
        default:
            if (scripts == 0x10) return Family::Thai;
            if (scripts == 0 && vietnamese) return Family::Vietnamese;
            return Family::Latin;
    }
}

std::size_t WeightOf(std::uint32_t fontSetType) {
    switch (fontSetType & 0x0Fu) {
        case 0x3: return 0;
        case 0x5: return 2;
        case 0x7: return 3;
        default: return 1;
    }
}

std::vector<Family> FallbackFamilies(std::uint32_t fontSetType) {
    const std::uint32_t scripts = (fontSetType >> 8) & 0xFFu;
    const Family primary = FamilyOf(fontSetType);
    std::vector<Family> families;
    const auto add = [&](bool wanted, Family family) {
        if (wanted && family != primary && std::find(families.begin(), families.end(), family) == families.end()) families.push_back(family);
    };
    add((fontSetType & 0x10u) != 0, Family::Vietnamese);
    add((scripts & 0x10u) != 0, Family::Thai);
    add((scripts & 0x88u) == 0x88u, Family::ChineseGb);
    add((scripts & 0x04u) != 0, Family::Japanese);
    add((scripts & 0x80u) != 0, Family::ChineseGb);
    add((scripts & 0x20u) != 0, Family::Hangul);
    add((fontSetType & 0x80u) != 0, Family::Arabic);
    return families;
}

std::vector<Font::SystemFontFile> FamilyCandidates(Family family, std::size_t weight) {
    const FamilyFiles& files = FAMILY_FILES[static_cast<std::size_t>(family)];
    return {{std::filesystem::path(files.system[weight]), 0}, {std::filesystem::path(files.substitute[weight]), files.substituteSubFont}};
}

std::optional<Font::SystemFontFile> FirstExisting(const std::filesystem::path& directory, const std::vector<Font::SystemFontFile>& candidates) {
    for (const Font::SystemFontFile& candidate : candidates) {
        std::error_code error;
        const std::filesystem::path path = directory / candidate.path;
        const auto nativePath = NativeVerbatimPath_nid_no_patch(path, error);
        if (!error && std::filesystem::is_regular_file(nativePath, error)) return Font::SystemFontFile{path, candidate.subFontIndex};
    }
    return std::nullopt;
}

std::optional<Font::SystemFontFile> FindFamilyFile(const std::filesystem::path& directory, Family family, std::size_t weight) {
    if (auto file = FirstExisting(directory, FamilyCandidates(family, weight))) return file;
#ifdef _WIN32
    if (const wchar_t* configured = _wgetenv(L"ANYPS5_SYSTEM_FONTS"); configured && *configured) return std::nullopt;
    constexpr std::array<std::array<std::wstring_view, 4>, FAMILY_FILES.size()> HostFonts{{
        {L"arial.ttf", L"arial.ttf", L"arial.ttf", L"arialbd.ttf"},
        {L"ariali.ttf", L"ariali.ttf", L"ariali.ttf", L"arialbi.ttf"},
        {L"cour.ttf", L"cour.ttf", L"cour.ttf", L"courbd.ttf"},
        {L"arial.ttf", L"arial.ttf", L"arial.ttf", L"arialbd.ttf"},
        {L"LeelUIsl.ttf", L"LeelawUI.ttf", L"LeelawUI.ttf", L"LeelaUIb.ttf"},
        {L"YuGothL.ttc", L"YuGothR.ttc", L"YuGothM.ttc", L"YuGothB.ttc"},
        {L"msyhl.ttc", L"msyh.ttc", L"msyh.ttc", L"msyhbd.ttc"},
        {L"malgunsl.ttf", L"malgun.ttf", L"malgun.ttf", L"malgunbd.ttf"},
        {L"tahoma.ttf", L"tahoma.ttf", L"tahoma.ttf", L"tahomabd.ttf"},
    }};
    std::array<wchar_t, MAX_PATH> systemDirectory{};
    const auto length = GetSystemWindowsDirectoryW(systemDirectory.data(), static_cast<UINT>(systemDirectory.size()));
    if (length == 0 || length >= systemDirectory.size()) return std::nullopt;
    const auto& familyFiles = HostFonts[static_cast<std::size_t>(family)];
    const auto fontDirectory = std::filesystem::path(systemDirectory.data()) / L"Fonts";
    return FirstExisting(fontDirectory, {{std::filesystem::path(familyFiles[weight]), 0}, {std::filesystem::path(familyFiles[1]), 0}});
#elif defined(__linux__)
    if (const char* configured = std::getenv("ANYPS5_SYSTEM_FONTS"); configured && *configured) return std::nullopt;
    constexpr std::array<std::string_view, 5> directories{
        "/usr/share/fonts/truetype/noto", "/usr/share/fonts/opentype/noto",
        "/usr/share/fonts/noto", "/usr/share/fonts/noto-cjk",
        "/usr/share/fonts/google-noto-sans-cjk-fonts",
    };
    const auto& files = FAMILY_FILES[static_cast<std::size_t>(family)];
    for (const auto candidateWeight : {weight, std::size_t{1}}) {
        const std::vector<Font::SystemFontFile> candidates{
            {std::filesystem::path(files.substitute[candidateWeight]), files.substituteSubFont},
        };
        for (const auto path : directories) {
            if (auto file = FirstExisting(std::filesystem::path(path), candidates)) return file;
        }
    }
    return std::nullopt;
#elif defined(__APPLE__)
    if (const char* configured = std::getenv("ANYPS5_SYSTEM_FONTS"); configured && *configured) return std::nullopt;
    struct HostFace {
        std::string_view file;
        std::uint32_t subFont;
    };
    constexpr std::array<std::array<HostFace, 4>, FAMILY_FILES.size()> HostFonts{{
        {{{"Arial.ttf", 0}, {"Arial.ttf", 0}, {"Arial.ttf", 0}, {"Arial Bold.ttf", 0}}},
        {{{"Arial Italic.ttf", 0}, {"Arial Italic.ttf", 0}, {"Arial Italic.ttf", 0}, {"Arial Bold Italic.ttf", 0}}},
        {{{"Courier New.ttf", 0}, {"Courier New.ttf", 0}, {"Courier New.ttf", 0}, {"Courier New Bold.ttf", 0}}},
        {{{"Arial.ttf", 0}, {"Arial.ttf", 0}, {"Arial.ttf", 0}, {"Arial Bold.ttf", 0}}},
        {{{"Tahoma.ttf", 0}, {"Tahoma.ttf", 0}, {"Tahoma.ttf", 0}, {"Tahoma Bold.ttf", 0}}},
        {{{"ヒラギノ角ゴシック W3.ttc", 0}, {"ヒラギノ角ゴシック W3.ttc", 0}, {"ヒラギノ角ゴシック W4.ttc", 0}, {"ヒラギノ角ゴシック W6.ttc", 0}}},
        {{{"Hiragino Sans GB.ttc", 0}, {"Hiragino Sans GB.ttc", 0}, {"Hiragino Sans GB.ttc", 0}, {"Hiragino Sans GB.ttc", 2}}},
        {{{"AppleSDGothicNeo.ttc", 8}, {"AppleSDGothicNeo.ttc", 0}, {"AppleSDGothicNeo.ttc", 2}, {"AppleSDGothicNeo.ttc", 6}}},
        {{{"Tahoma.ttf", 0}, {"Tahoma.ttf", 0}, {"Tahoma.ttf", 0}, {"Tahoma Bold.ttf", 0}}},
    }};
    constexpr std::array<std::string_view, 3> directories{"/System/Library/Fonts", "/System/Library/Fonts/Supplemental", "/Library/Fonts"};
    const auto& faces = HostFonts[static_cast<std::size_t>(family)];
    for (const auto& face : {faces[weight], faces[1]}) {
        for (const auto path : directories) {
            if (auto file = FirstExisting(std::filesystem::path(path), {{std::filesystem::path(face.file), face.subFont}})) return file;
        }
    }
    return std::nullopt;
#else
    return std::nullopt;
#endif
}

std::filesystem::path ExecutableDirectory() {
#ifdef _WIN32
    return HostExecutable::Own("libSceFont").parent_path();
#elif defined(__APPLE__)
    std::uint32_t size = 0;
    _NSGetExecutablePath(nullptr, &size);
    std::vector<char> executable(size);
    std::error_code error;
    std::filesystem::path path;
    if (_NSGetExecutablePath(executable.data(), &size) == 0) path = std::filesystem::canonical(executable.data(), error);
    if (path.empty()) throw std::runtime_error("libSceFont: cannot locate the executable");
    return path.parent_path();
#else
    return std::filesystem::read_symlink("/proc/self/exe").parent_path();
#endif
}

}

bool Font::IsSystemFontSet(std::uint32_t fontSetType) {
    return std::find(SYSTEM_FONT_SET_TYPES.begin(), SYSTEM_FONT_SET_TYPES.end(), fontSetType) != SYSTEM_FONT_SET_TYPES.end();
}

std::filesystem::path Font::SystemFontDirectory() {
#ifdef _WIN32
    const wchar_t* configured = _wgetenv(L"ANYPS5_SYSTEM_FONTS");
#else
    const char* configured = std::getenv("ANYPS5_SYSTEM_FONTS");
#endif
    if (!configured || configured[0] == 0) return ExecutableDirectory() / "anyps5-fonts";
    const std::filesystem::path directory(configured);
    std::error_code error;
    const auto nativeDirectory = NativeVerbatimPath_nid_no_patch(directory, error);
    if (error || !std::filesystem::is_directory(nativeDirectory, error)) throw std::runtime_error("libSceFont: ANYPS5_SYSTEM_FONTS is not a directory: " + directory.string());
    return directory;
}

std::optional<Font::SystemFontFile> Font::FindSystemFontFile(std::uint32_t fontSetType) {
    if (!IsSystemFontSet(fontSetType)) return std::nullopt;
    return FindFamilyFile(SystemFontDirectory(), FamilyOf(fontSetType), WeightOf(fontSetType));
}

std::vector<Font::SystemFontFile> Font::FindSystemFontFallbackFiles(std::uint32_t fontSetType) {
    if (!IsSystemFontSet(fontSetType)) return {};
    const std::filesystem::path directory = SystemFontDirectory();
    const std::size_t weight = WeightOf(fontSetType);
    std::vector<SystemFontFile> files;
    const auto primary = FindFamilyFile(directory, FamilyOf(fontSetType), weight);
    const auto opened = [&](const SystemFontFile& file) {
        const auto same = [&](const SystemFontFile& other) { return other.path == file.path && other.subFontIndex == file.subFontIndex; };
        return (primary && same(*primary)) || std::any_of(files.begin(), files.end(), same);
    };
    for (const Family family : FallbackFamilies(fontSetType)) {
        auto file = FindFamilyFile(directory, family, weight);
        if (file && !opened(*file)) files.push_back(std::move(*file));
    }
    return files;
}
