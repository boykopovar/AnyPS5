#include "prx/libScePlayGo/include/Api.hpp"
#include <cerrno>
#include <cstdint>
#include <cstddef>
#include <charconv>
#include <mutex>
#include "SceTypes.hpp"
#include "prx/libc/include/AppArchive.hpp"
#include "prx/libc/include/General.hpp"
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
#include <libxml/parser.h>

// The game is fully installed on the host, so every chunk is local and nothing is pending.
static constexpr int SCE_PLAYGO_ERROR_BAD_POINTER = static_cast<int>(0x80B2000A);
static constexpr int SCE_PLAYGO_ERROR_BAD_HANDLE = static_cast<int>(0x80B20009);
static constexpr int PLAYGO_HANDLE = 1;
static constexpr int8_t PLAYGO_LOCUS_NOT_DOWNLOADED = 0;
static constexpr int8_t PLAYGO_LOCUS_LOCAL_SLOW = 2;
static constexpr int8_t PLAYGO_LOCUS_LOCAL_FAST = 3;
static constexpr uint64_t PLAYGO_LANGUAGE_MASK_ALL = ~0ull;
static constexpr uint64_t PLAYGO_OPTIONAL_CHUNK_MASK_ALL = ~0ull;
static constexpr int32_t PLAYGO_INSTALL_SPEED_FULL = 2;
static constexpr uint32_t PLAYGO_SCENARIO_CHUNK_COUNT = 1000;
static constexpr uint16_t NoPlayGoFilesChunkBound = 1000;

static std::mutex g_settingsMutex;
static int32_t g_installSpeed = PLAYGO_INSTALL_SPEED_FULL;
static uint64_t g_languageMask = PLAYGO_LANGUAGE_MASK_ALL;

static constexpr int SCE_PLAYGO_ERROR_BAD_CHUNK_ID = static_cast<int>(0x80B2000C);
static constexpr int SCE_PLAYGO_ERROR_BAD_SIZE = static_cast<int>(0x80B2000B);
static constexpr int SCE_PLAYGO_ERROR_BAD_LOCUS = static_cast<int>(0x80B20010);
static constexpr int SCE_PLAYGO_ERROR_INVALID_ARGUMENT = static_cast<int>(0x80B20004);
static constexpr int SCE_PLAYGO_ERROR_NOT_INITIALIZED = static_cast<int>(0x80B20005);
static constexpr int SCE_PLAYGO_ERROR_BAD_SPEED = static_cast<int>(0x80B2000D);
static constexpr int SCE_PLAYGO_ERROR_EPERM = static_cast<int>(0x80B2000F);
static constexpr int SCE_PLAYGO_ERROR_BAD_OPTIONAL_TYPE = static_cast<int>(0x80B20024);
static constexpr int SCE_PLAYGO_ERROR_BAD_SCENARIO_CONFIGURATION = static_cast<int>(0x80B20026);
static constexpr int32_t PLAYGO_INSTALL_SPEED_SUSPENDED = 0;
static constexpr uint32_t PLAYGO_OPTIONAL_CHUNK_TYPE_SCENARIO = 1;
static constexpr uint32_t PLAYGO_OPTIONAL_CHUNK_TYPE_LAST = 2;
static constexpr uint64_t PLAYGO_SCENARIO_MASK_ALL = 0x1F;

static bool g_initialized = false;

struct ChunkTable {
    std::set<uint16_t> ids{0};
    bool defined = false;
    bool scenario = false;
};

static bool ReadPackageChunks(ChunkTable& table) {
    constexpr std::size_t CountOffset = 0x0A;
    const auto path = ResolveArchivedPath_nid_no_patch("/app0/sce_sys/playgo-chunk.dat");
    char header[CountOffset + sizeof(uint16_t)]{};
    const auto unreadable = [] { return std::runtime_error("scePlayGo: sce_sys/playgo-chunk.dat is not a chunk table this library reads (expected a plgx or plgo header with a nonzero chunk count)"); };
    if (AppArchiveOnly_nid_no_patch(path)) {
        AppArchiveNode node{};
        if (!AppArchiveLookup_nid_no_patch(path, &node) || node.Directory || node.Size < sizeof(header) ||
            AppArchiveRead_nid_no_patch(node.Handle, 0, header, sizeof(header)) != sizeof(header)) throw unreadable();
    } else {
        std::ifstream file(path, std::ios::binary);
        if (!file) return false;
        if (!file.read(header, sizeof(header))) throw unreadable();
    }
    if (std::memcmp(header, "plgx", 4) != 0 && std::memcmp(header, "plgo", 4) != 0) throw unreadable();
    uint16_t count = 0;
    std::memcpy(&count, header + CountOffset, sizeof(count));
    if (count == 0) throw unreadable();
    for (uint32_t id = 0; id < count; ++id) table.ids.insert(static_cast<uint16_t>(id));
    table.defined = true;
    return true;
}

static void RejectUnreadablePlayGoFiles() {
    std::error_code error;
    const auto directory = ResolveArchivedPath_nid_no_patch("/app0/sce_sys");
    const auto check = [](const std::string& name) {
        if (name.rfind("playgo-", 0) == 0)
            throw std::runtime_error("scePlayGo: sce_sys/" + name + " is present but no chunk table (playgo-chunk.dat) or scenario file (playgo-scenario.json) is, so the chunk ids are unknown");
    };
    for (const auto& entry : std::filesystem::directory_iterator(directory, error)) check(entry.path().filename().string());
    if (AppArchiveHasDirectory_nid_no_patch(directory)) {
        for (const auto& entry : AppArchiveListDirectory_nid_no_patch(directory)) check(entry.Name);
    }
}

static bool ReadExplicitChunks(ChunkTable& table) {
    const char* text = std::getenv("APS5_PLAYGO_UNLISTED_CHUNKS");
    if (text == nullptr || text[0] == '\0') return false;
    const std::string value(text);
    if (value == "installed" || value == "absent") return false;
    std::size_t start = 0;
    while (start <= value.size()) {
        const auto end = value.find(',', start);
        const auto token = value.substr(start, end == std::string::npos ? std::string::npos : end - start);
        std::uint32_t parsed = 0;
        const auto result = std::from_chars(token.data(), token.data() + token.size(), parsed);
        if (token.empty() || result.ec != std::errc{} || result.ptr != token.data() + token.size() || parsed > 0xFFFF) {
            throw std::runtime_error("scePlayGo: APS5_PLAYGO_UNLISTED_CHUNKS must be installed, absent, or a comma-separated list of chunk ids from 0 to 65535, not \"" + value + "\"");
        }
        table.ids.insert(static_cast<uint16_t>(parsed));
        if (end == std::string::npos) break;
        start = end + 1;
    }
    table.defined = true;
    return true;
}

static uint16_t ParseChunkId(const xmlChar* value, const char* field) {
    const std::string_view text(reinterpret_cast<const char*>(value));
    std::uint32_t id = 0;
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), id);
    if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size() ||
        id > std::numeric_limits<uint16_t>::max()) {
        throw std::runtime_error("scePlayGo: playgo-chunkdefs.xml " + std::string(field) + " " + std::string(text)
            + " is not a chunk id from 0 to 65535");
    }
    return static_cast<uint16_t>(id);
}

static void ReadChunkElements(ChunkTable& table, const xmlNode* node, bool& foundDefault) {
    for (; node; node = node->next) {
        if (node->type != XML_ELEMENT_NODE) continue;
        using Attribute = std::unique_ptr<xmlChar, xmlFreeFunc>;
        if (xmlStrEqual(node->name, BAD_CAST "chunk")) {
            const Attribute id(xmlGetNoNsProp(node, BAD_CAST "id"), xmlFree);
            if (id) table.ids.insert(ParseChunkId(id.get(), "chunk id"));
        }
        if (!foundDefault) {
            const Attribute value(xmlGetNoNsProp(node, BAD_CAST "default_chunk"), xmlFree);
            if (value) {
                const auto last = ParseChunkId(value.get(), "default_chunk");
                for (std::uint32_t id = 0; id <= last; ++id) table.ids.insert(static_cast<uint16_t>(id));
                foundDefault = true;
            }
        }
        ReadChunkElements(table, node->children, foundDefault);
    }
}

static bool ReadChunkDefinitions(ChunkTable& table) {
    constexpr auto maxSize = std::numeric_limits<int>::max();
    const auto path = ResolveArchivedPath_nid_no_patch("/app0/playgo-chunkdefs.xml");
    std::string text;
    if (AppArchiveOnly_nid_no_patch(path)) {
        AppArchiveNode node{};
        if (!AppArchiveLookup_nid_no_patch(path, &node) || node.Directory)
            throw std::runtime_error("scePlayGo: cannot open playgo-chunkdefs.xml in app0.zar");
        if (node.Size > maxSize)
            throw std::runtime_error("scePlayGo: playgo-chunkdefs.xml is too large to parse");
        text.resize(static_cast<std::size_t>(node.Size));
        if (AppArchiveRead_nid_no_patch(node.Handle, 0, text.data(), node.Size) != node.Size)
            throw std::runtime_error("scePlayGo: cannot read playgo-chunkdefs.xml in app0.zar");
    } else {
        std::ifstream file(path, std::ios::binary);
        if (!file) return false;
        text.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    }
    if (text.size() > maxSize)
        throw std::runtime_error("scePlayGo: playgo-chunkdefs.xml is too large to parse");
    constexpr int flags = XML_PARSE_NONET | XML_PARSE_NOERROR | XML_PARSE_NOWARNING;
    const std::unique_ptr<xmlDoc, decltype(&xmlFreeDoc)> doc(
        xmlReadMemory(text.data(), static_cast<int>(text.size()), "playgo-chunkdefs.xml", nullptr, flags), xmlFreeDoc);
    if (!doc) throw std::runtime_error("scePlayGo: playgo-chunkdefs.xml is not well-formed XML");
    if (doc->intSubset || doc->extSubset)
        throw std::runtime_error("scePlayGo: playgo-chunkdefs.xml document type declarations are unsupported");
    bool foundDefault = false;
    ReadChunkElements(table, xmlDocGetRootElement(doc.get()), foundDefault);
    table.defined = true;
    return true;
}

struct ErrnoGuard {
    int saved = errno;
    ~ErrnoGuard() { errno = saved; }
};

static const ChunkTable& Chunks() {
    static const ChunkTable chunks = [] {
        const ErrnoGuard errnoGuard;
        ChunkTable table;
        if (ReadChunkDefinitions(table) || ReadPackageChunks(table) || ReadExplicitChunks(table)) return table;
        const auto scenario = ResolveArchivedPath_nid_no_patch("/app0/sce_sys/playgo-scenario.json");
        AppArchiveNode node{};
        table.scenario = AppArchiveOnly_nid_no_patch(scenario)
            ? AppArchiveLookup_nid_no_patch(scenario, &node) && !node.Directory
            : std::ifstream(scenario).good();
        if (table.scenario) {
            for (uint32_t id = 1; id < PLAYGO_SCENARIO_CHUNK_COUNT; ++id) table.ids.insert(static_cast<uint16_t>(id));
            return table;
        }
        RejectUnreadablePlayGoFiles();
        const char* configured = std::getenv("APS5_PLAYGO_UNLISTED_CHUNKS");
        if (configured == nullptr || configured[0] == '\0') {
            for (uint16_t id = 1; id < NoPlayGoFilesChunkBound; ++id) table.ids.insert(id);
        }
        return table;
    }();
    return chunks;
}

enum class UnlistedChunkAnswer { Stop, Installed, Absent };

static UnlistedChunkAnswer UnlistedChunks() {
    static const UnlistedChunkAnswer answer = [] {
        const char* text = std::getenv("APS5_PLAYGO_UNLISTED_CHUNKS");
        if (text == nullptr || text[0] == '\0') return UnlistedChunkAnswer::Stop;
        const std::string value(text);
        if (value == "installed") return UnlistedChunkAnswer::Installed;
        if (value == "absent") return UnlistedChunkAnswer::Absent;
        ChunkTable explicitChunks;
        ReadExplicitChunks(explicitChunks);
        return UnlistedChunkAnswer::Stop;
    }();
    return answer;
}

static bool IsKnownChunk(uint16_t id) {
    const auto& chunks = Chunks();
    if (chunks.ids.contains(id)) return true;
    if (chunks.defined) return false;
    switch (UnlistedChunks()) {
    case UnlistedChunkAnswer::Installed: return true;
    case UnlistedChunkAnswer::Absent: return false;
    case UnlistedChunkAnswer::Stop: break;
    }
    if (chunks.scenario)
        throw std::runtime_error("scePlayGo: sce_sys/playgo-chunk.dat is missing and sce_sys/playgo-scenario.json lists no chunks, so chunk ID " + std::to_string(id) + " outside the listed ids 0 to " + std::to_string(PLAYGO_SCENARIO_CHUNK_COUNT - 1) + " cannot be checked; set APS5_PLAYGO_UNLISTED_CHUNKS=installed or =absent, or give a comma-separated list of installed chunk ids");
    return false;
}

static bool IsValidLocus(int8_t locus) {
    return locus == PLAYGO_LOCUS_NOT_DOWNLOADED || locus == PLAYGO_LOCUS_LOCAL_SLOW || locus == PLAYGO_LOCUS_LOCAL_FAST;
}

static int ValidateChunks(const uint16_t* chunk_ids, uint32_t number_of_entries) {
    if (!chunk_ids) return SCE_PLAYGO_ERROR_BAD_POINTER;
    if (number_of_entries == 0) return SCE_PLAYGO_ERROR_BAD_SIZE;
    for (uint32_t index = 0; index < number_of_entries; ++index) {
        uint16_t chunkId = 0;
        if (!GuestCopyIn_nid_no_patch(&chunkId, &chunk_ids[index], sizeof(chunkId))) return SCE_PLAYGO_ERROR_BAD_POINTER;
        if (!IsKnownChunk(chunkId)) return SCE_PLAYGO_ERROR_BAD_CHUNK_ID;
    }
    return 0;
}

static uint64_t SupportedOptionalChunkMask(uint32_t type) {
    return type == PLAYGO_OPTIONAL_CHUNK_TYPE_SCENARIO ? PLAYGO_SCENARIO_MASK_ALL : PLAYGO_OPTIONAL_CHUNK_MASK_ALL;
}

static int ValidateOptionalChunkRequest(uint32_t type, const PlayGoOptionalChunk* option) {
    if (!option) return SCE_PLAYGO_ERROR_BAD_POINTER;
    if (type > PLAYGO_OPTIONAL_CHUNK_TYPE_LAST) return SCE_PLAYGO_ERROR_BAD_OPTIONAL_TYPE;
    PlayGoOptionalChunk localOption{};
    if (!GuestCopyIn_nid_no_patch(&localOption, option, sizeof(localOption))) return SCE_PLAYGO_ERROR_BAD_POINTER;
    if (type == PLAYGO_OPTIONAL_CHUNK_TYPE_SCENARIO && (localOption.bitmask & ~PLAYGO_SCENARIO_MASK_ALL) != 0) return SCE_PLAYGO_ERROR_BAD_SCENARIO_CONFIGURATION;
    return 0;
}

extern "C" {

int APS5_VABI scePlayGoClose(int handle) {
    if (handle != PLAYGO_HANDLE) return SCE_PLAYGO_ERROR_BAD_HANDLE;
    return 0;
}

int APS5_VABI scePlayGoGetChunkId(int handle, uint16_t* outChunkIdList, uint32_t numberOfEntries, uint32_t* outEntries) {
    if (handle != PLAYGO_HANDLE) return SCE_PLAYGO_ERROR_BAD_HANDLE;
    if (!outEntries) return SCE_PLAYGO_ERROR_BAD_POINTER;
    const auto& valid = Chunks().ids;
    if (!outChunkIdList) {
        if (!GuestWritable_nid_no_patch(outEntries, sizeof(*outEntries))) return SCE_PLAYGO_ERROR_BAD_POINTER;
        const auto count = static_cast<uint32_t>(valid.size());
        return GuestCopyOut_nid_no_patch(outEntries, &count, sizeof(count)) ? 0 : SCE_PLAYGO_ERROR_BAD_POINTER;
    }
    if (numberOfEntries == 0 || numberOfEntries > 1000) return SCE_PLAYGO_ERROR_BAD_SIZE;
    std::vector<uint16_t> list;
    for (const auto id : valid) {
        if (list.size() == numberOfEntries) break;
        list.push_back(id);
    }
    const std::size_t listBytes = list.size() * sizeof(uint16_t);
    if (!GuestWritable_nid_no_patch(outEntries, sizeof(*outEntries)) ||
        (listBytes != 0 && !GuestWritable_nid_no_patch(outChunkIdList, listBytes))) {
        return SCE_PLAYGO_ERROR_BAD_POINTER;
    }
    if (listBytes != 0 && !GuestCopyOut_nid_no_patch(outChunkIdList, list.data(), listBytes)) return SCE_PLAYGO_ERROR_BAD_POINTER;
    const auto written = static_cast<uint32_t>(list.size());
    return GuestCopyOut_nid_no_patch(outEntries, &written, sizeof(written)) ? 0 : SCE_PLAYGO_ERROR_BAD_POINTER;
}

int APS5_VABI scePlayGoGetEta(int handle, const uint16_t* chunk_ids, uint32_t number_of_entries, int64_t* out_eta) {
    if (handle != PLAYGO_HANDLE) return SCE_PLAYGO_ERROR_BAD_HANDLE;
    if (!out_eta) return SCE_PLAYGO_ERROR_BAD_POINTER;
    if (const int error = ValidateChunks(chunk_ids, number_of_entries)) return error;
    const int64_t eta = 0;
    return GuestCopyOut_nid_no_patch(out_eta, &eta, sizeof(eta)) ? 0 : SCE_PLAYGO_ERROR_BAD_POINTER;
}

int APS5_VABI scePlayGoGetInstallChunkId(int handle, uint16_t* out_chunk_id_list, uint32_t number_of_entries, uint32_t* out_entries) {
    return scePlayGoGetChunkId(handle, out_chunk_id_list, number_of_entries, out_entries);
}

int APS5_VABI scePlayGoGetInstallSpeed(int handle, int32_t* out_speed) {
    if (handle != PLAYGO_HANDLE) return SCE_PLAYGO_ERROR_BAD_HANDLE;
    if (!out_speed) return SCE_PLAYGO_ERROR_BAD_POINTER;
    int32_t speed;
    {
        std::lock_guard lock(g_settingsMutex);
        speed = g_installSpeed;
    }
    return GuestCopyOut_nid_no_patch(out_speed, &speed, sizeof(speed)) ? 0 : SCE_PLAYGO_ERROR_BAD_POINTER;
}

int APS5_VABI scePlayGoGetLanguageMask(int handle, uint64_t* out_language_mask) {
    if (handle != PLAYGO_HANDLE) return SCE_PLAYGO_ERROR_BAD_HANDLE;
    if (!out_language_mask) return SCE_PLAYGO_ERROR_BAD_POINTER;
    uint64_t languageMask;
    {
        std::lock_guard lock(g_settingsMutex);
        languageMask = g_languageMask;
    }
    return GuestCopyOut_nid_no_patch(out_language_mask, &languageMask, sizeof(languageMask)) ? 0 : SCE_PLAYGO_ERROR_BAD_POINTER;
}

int APS5_VABI scePlayGoGetLocus(int handle, const uint16_t* chunkIds, uint32_t numberOfEntries, int8_t* outLoci) {
    if (handle != PLAYGO_HANDLE) return SCE_PLAYGO_ERROR_BAD_HANDLE;
    if (!outLoci) return SCE_PLAYGO_ERROR_BAD_POINTER;
    if (chunkIds && numberOfEntries > 1000) return SCE_PLAYGO_ERROR_BAD_SIZE;
    if (const int error = ValidateChunks(chunkIds, numberOfEntries)) return error;
    const std::vector<int8_t> loci(numberOfEntries, PLAYGO_LOCUS_LOCAL_FAST);
    return GuestCopyOut_nid_no_patch(outLoci, loci.data(), loci.size()) ? 0 : SCE_PLAYGO_ERROR_BAD_POINTER;
}

int APS5_VABI scePlayGoGetOptionalChunk(int handle, std::uint32_t type, PlayGoOptionalChunk* option) {
    if (handle != PLAYGO_HANDLE) return SCE_PLAYGO_ERROR_BAD_HANDLE;
    if (!option) return SCE_PLAYGO_ERROR_BAD_POINTER;
    if (type > PLAYGO_OPTIONAL_CHUNK_TYPE_LAST) return SCE_PLAYGO_ERROR_BAD_OPTIONAL_TYPE;
    PlayGoOptionalChunk supported{};
    supported.bitmask = SupportedOptionalChunkMask(type);
    return GuestCopyOut_nid_no_patch(option, &supported, sizeof(supported)) ? 0 : SCE_PLAYGO_ERROR_BAD_POINTER;
}

int APS5_VABI scePlayGoGetProgress(int handle, const uint16_t* chunk_ids, uint32_t number_of_entries, PlayGoProgress* out_progress) {
    if (handle != PLAYGO_HANDLE) return SCE_PLAYGO_ERROR_BAD_HANDLE;
    if (!out_progress) return SCE_PLAYGO_ERROR_BAD_POINTER;
    if (const int error = ValidateChunks(chunk_ids, number_of_entries)) return error;
    PlayGoProgress progress{};
    progress.progress_size = 1;
    progress.total_size = 1;
    return GuestCopyOut_nid_no_patch(out_progress, &progress, sizeof(progress)) ? 0 : SCE_PLAYGO_ERROR_BAD_POINTER;
}

int APS5_VABI scePlayGoGetRequiredDisc(int handle, std::uint32_t type, const PlayGoOptionalChunk* option, uint32_t* out_required_disc) {
    if (handle != PLAYGO_HANDLE) return SCE_PLAYGO_ERROR_BAD_HANDLE;
    if (!out_required_disc) return SCE_PLAYGO_ERROR_BAD_POINTER;
    if (const int error = ValidateOptionalChunkRequest(type, option)) return error;
    const uint32_t disc = 0;
    return GuestCopyOut_nid_no_patch(out_required_disc, &disc, sizeof(disc)) ? 0 : SCE_PLAYGO_ERROR_BAD_POINTER;
}

int APS5_VABI scePlayGoGetSupportedOptionalChunk(int handle, std::uint32_t type, PlayGoOptionalChunk* option) {
    if (handle != PLAYGO_HANDLE) return SCE_PLAYGO_ERROR_BAD_HANDLE;
    if (!option) return SCE_PLAYGO_ERROR_BAD_POINTER;
    if (type > PLAYGO_OPTIONAL_CHUNK_TYPE_LAST) return SCE_PLAYGO_ERROR_BAD_OPTIONAL_TYPE;
    PlayGoOptionalChunk supported{};
    supported.bitmask = SupportedOptionalChunkMask(type);
    return GuestCopyOut_nid_no_patch(option, &supported, sizeof(supported)) ? 0 : SCE_PLAYGO_ERROR_BAD_POINTER;
}

int APS5_VABI scePlayGoGetToDoList(int handle, PlayGoToDo* out_todo_list, uint32_t number_of_entries, uint32_t* out_entries) {
    if (handle != PLAYGO_HANDLE) return SCE_PLAYGO_ERROR_BAD_HANDLE;
    (void)out_todo_list;
    (void)number_of_entries;
    if (!out_entries) return SCE_PLAYGO_ERROR_BAD_POINTER;
    const uint32_t entries = 0;
    return GuestCopyOut_nid_no_patch(out_entries, &entries, sizeof(entries)) ? 0 : SCE_PLAYGO_ERROR_BAD_POINTER;
}

int APS5_VABI scePlayGoInitialize(const PlayGoInitParams* init) {
    if (!init) return SCE_PLAYGO_ERROR_BAD_POINTER;
    std::lock_guard lock(g_settingsMutex);
    g_initialized = true;
    return 0;
}

int APS5_VABI scePlayGoOpen(int* out_handle, const void* param) {
    (void)param;
    if (!out_handle) return SCE_PLAYGO_ERROR_BAD_POINTER;
    return GuestCopyOut_nid_no_patch(out_handle, &PLAYGO_HANDLE, sizeof(PLAYGO_HANDLE)) ? 0 : SCE_PLAYGO_ERROR_BAD_POINTER;
}

int APS5_VABI scePlayGoPrefetch(int handle, const uint16_t* chunk_ids, uint32_t number_of_entries, int8_t minimum_locus) {
    if (handle != PLAYGO_HANDLE) return SCE_PLAYGO_ERROR_BAD_HANDLE;
    if (const int error = ValidateChunks(chunk_ids, number_of_entries)) return error;
    return IsValidLocus(minimum_locus) ? 0 : SCE_PLAYGO_ERROR_BAD_LOCUS;
}

int APS5_VABI scePlayGoPrefetchOptionalChunk(int handle, int32_t type, const PlayGoOptionalChunk* option) {
    if (handle != PLAYGO_HANDLE) return SCE_PLAYGO_ERROR_BAD_HANDLE;
    return ValidateOptionalChunkRequest(static_cast<uint32_t>(type), option);
}

int APS5_VABI scePlayGoSetInstallSpeed(int handle, int32_t speed) {
    if (handle != PLAYGO_HANDLE) return SCE_PLAYGO_ERROR_BAD_HANDLE;
    if (speed < PLAYGO_INSTALL_SPEED_SUSPENDED || speed > PLAYGO_INSTALL_SPEED_FULL) return SCE_PLAYGO_ERROR_BAD_SPEED;
    std::lock_guard lock(g_settingsMutex);
    g_installSpeed = speed;
    return 0;
}

int APS5_VABI scePlayGoSetInstallSpeed2(int32_t reserved, uint32_t speed) {
    std::lock_guard lock(g_settingsMutex);
    if (!g_initialized) return SCE_PLAYGO_ERROR_NOT_INITIALIZED;
    if (reserved != 0) return SCE_PLAYGO_ERROR_INVALID_ARGUMENT;
    if (speed > static_cast<uint32_t>(PLAYGO_INSTALL_SPEED_FULL)) return SCE_PLAYGO_ERROR_BAD_SPEED;
    if (speed == static_cast<uint32_t>(PLAYGO_INSTALL_SPEED_SUSPENDED)) return SCE_PLAYGO_ERROR_EPERM;
    g_installSpeed = static_cast<int32_t>(speed);
    return 0;
}

int APS5_VABI scePlayGoSetToDoList(int handle, const PlayGoToDo* todo_list, uint32_t number_of_entries) {
    if (handle != PLAYGO_HANDLE) return SCE_PLAYGO_ERROR_BAD_HANDLE;
    if (!todo_list) return SCE_PLAYGO_ERROR_BAD_POINTER;
    if (number_of_entries == 0) return SCE_PLAYGO_ERROR_BAD_SIZE;
    for (uint32_t index = 0; index < number_of_entries; ++index) {
        PlayGoToDo entry{};
        if (!GuestCopyIn_nid_no_patch(&entry, &todo_list[index], sizeof(entry))) return SCE_PLAYGO_ERROR_BAD_POINTER;
        if (!IsKnownChunk(entry.chunk_id)) return SCE_PLAYGO_ERROR_BAD_CHUNK_ID;
        if (!IsValidLocus(entry.locus)) return SCE_PLAYGO_ERROR_BAD_LOCUS;
    }
    return 0;
}

int APS5_VABI scePlayGoTerminate(void) {
    std::lock_guard lock(g_settingsMutex);
    g_initialized = false;
    return 0;
}

int APS5_VABI scePlayGoRequestNextChunk(int handle, const void* reserved) {
    if (handle != PLAYGO_HANDLE) return SCE_PLAYGO_ERROR_BAD_HANDLE;
    if (reserved) return SCE_PLAYGO_ERROR_INVALID_ARGUMENT;
    return 0;
}

int APS5_VABI scePlayGoRequestOptionalChunk(int handle, std::uint32_t type, const PlayGoOptionalChunk* option) {
    if (handle != PLAYGO_HANDLE) return SCE_PLAYGO_ERROR_BAD_HANDLE;
    return ValidateOptionalChunkRequest(type, option);
}

int APS5_VABI scePlayGoSetLanguageMask(int handle, uint64_t language_mask) {
    if (handle != PLAYGO_HANDLE) return SCE_PLAYGO_ERROR_BAD_HANDLE;
    std::lock_guard lock(g_settingsMutex);
    g_languageMask = language_mask;
    return 0;
}

int APS5_VABI scePlayGoSnapshot(int handle, const char* filename) {
    static_cast<void>(handle);
    static_cast<void>(filename);
    NotImplemented_nid_no_patch(__func__);
}

}
