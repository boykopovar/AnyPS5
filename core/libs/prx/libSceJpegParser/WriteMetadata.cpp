#include "MetadataState.hpp"
#include "prx/libSceRtc/include/Rtc.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libkernel/File/include/File.hpp"
#include "prx/libkernel/File/include/FileFlags.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libkernel/include/Api.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using Byte = std::uint8_t;
using Bytes = std::span<const Byte>;
using JpegParser::GuestString;

constexpr int kInvalidFile = static_cast<int>(0x809D4038u);
constexpr std::uint16_t kFileTypeMask = 0170000;
constexpr std::uint16_t kRegularFile = 0100000;
constexpr std::size_t kMaxApp1Length = 65535;
constexpr std::size_t kMaxTiffSize = kMaxApp1Length - 8;
constexpr std::size_t kMaxMakerNoteFrames = 0x7fff;
constexpr std::size_t kMaxMakerNoteFramePayload = 0x10008;
constexpr std::size_t kCopyChunkSize = 65536;
constexpr std::string_view kExifSignature("Exif\0\0", 6);
constexpr std::string_view kMakerSignature("SONY PS\0\0\0\0\0SCE", 15);
constexpr const char* kTemporaryDirectory = "/user/av_contents/content_tmp";
constexpr const char* kTemporaryPath = "/user/av_contents/content_tmp/CE37BC08-A1B8-44AF-8AAD-08372EB06B5A.jpg";

std::mutex g_writerMutex;

struct MetadataValue {
    std::int32_t type;
    std::int64_t size;
    union {
        std::int64_t number;
        const char* text;
    };
};
static_assert(sizeof(GuestString) == 32 && sizeof(MetadataValue) == 24);

struct MetadataUpdates {
    std::optional<std::string> title;
    std::optional<std::string> appliTitle;
    std::optional<std::string> comment;
    std::optional<std::string> appliTitleId;
    std::optional<std::string> appliContentId;

    bool HasMakerNoteUpdates() const {
        return appliTitle.has_value() || comment.has_value() || appliTitleId.has_value() || appliContentId.has_value();
    }
};

struct MakerFrame {
    std::array<char, 4> id{};
    std::vector<Byte> text;
};

struct TiffEntry {
    std::uint16_t tag = 0;
    std::uint16_t type = 0;
    std::uint32_t count = 0;
    std::array<Byte, 4> inlineBytes{};
    std::vector<Byte> data;
};

struct SourceLayout {
    FileStat stat{};
    bool hasSof = false;
    bool multiPicture = false;
    bool hasExif = false;
    bool multipleExif = false;
    std::int64_t exifPos = 0;
    std::int64_t exifSegmentEnd = 0;
    std::vector<Byte> exif;
};

void CopyIn(void* destination, const void* source, std::size_t size) {
    const int saved = errno;
    const bool copied = GuestCopyIn_nid_no_patch(destination, source, size);
    errno = saved;
    if (!copied) throw std::invalid_argument("JPEG metadata writer: unreadable guest object");
}

void CopyOut(void* destination, const void* source, std::size_t size) {
    const int saved = errno;
    const bool copied = GuestCopyOut_nid_no_patch(destination, source, size);
    errno = saved;
    if (!copied) throw std::invalid_argument("JPEG metadata writer: unwritable guest object");
}

template<class TFunction>
TFunction Virtual(const void* object, std::size_t slot) {
    std::uintptr_t table = 0;
    CopyIn(&table, object, sizeof(table));
    TFunction target{};
    if (!table || table > UINTPTR_MAX - slot)
        throw std::invalid_argument("JPEG metadata writer: invalid virtual table");
    CopyIn(&target, reinterpret_cast<const void*>(table + slot), sizeof(target));
    if (!target) throw std::invalid_argument("JPEG metadata writer: missing virtual method");
    return target;
}

bool Fits(Bytes data, std::size_t offset, std::size_t size) {
    return offset <= data.size() && size <= data.size() - offset;
}

bool RangesOverlap(std::size_t aStart, std::size_t aSize, std::size_t bStart, std::size_t bSize) {
    if (!aSize || !bSize) return false;
    return aStart < bStart + bSize && bStart < aStart + aSize;
}

std::uint32_t ReadUint(Bytes bytes, bool little) {
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < bytes.size(); ++i)
        value = (value << 8) | bytes[little ? bytes.size() - 1 - i : i];
    return value;
}

std::uint32_t ReadUintAt(Bytes bytes, std::size_t offset, std::size_t size, bool little) {
    return ReadUint(bytes.subspan(offset, size), little);
}

void AppendUint(std::vector<Byte>& out, std::uint32_t value, std::size_t size, bool little) {
    for (std::size_t i = 0; i < size; ++i)
        out.push_back(static_cast<Byte>(value >> (8 * (little ? i : size - 1 - i))));
}

void WriteUintAt(std::vector<Byte>& out, std::size_t offset, std::uint32_t value, std::size_t size, bool little) {
    for (std::size_t i = 0; i < size; ++i)
        out[offset + i] = static_cast<Byte>(value >> (8 * (little ? i : size - 1 - i)));
}

class OpenFile {
public:
    explicit OpenFile(int descriptor = -1) : fd(descriptor) {}
    ~OpenFile() {
        if (fd >= 0) sceKernelClose(fd);
    }
    OpenFile(const OpenFile&) = delete;
    OpenFile& operator=(const OpenFile&) = delete;

    void Close() {
        if (fd < 0) return;
        const int descriptor = fd;
        fd = -1;
        if (sceKernelClose(descriptor) != 0)
            throw std::runtime_error("JPEG metadata writer: file close failed");
    }

    bool ReadAt(std::int64_t pos, std::int64_t fileSize, std::span<Byte> bytes) const {
        if (pos < 0 || pos > fileSize || bytes.size() > static_cast<std::uint64_t>(fileSize - pos))
            return false;
        while (!bytes.empty()) {
            const auto count = sceKernelPread(fd, bytes.data(), bytes.size(), pos);
            if (count < 0) throw std::runtime_error("JPEG metadata writer: file read failed");
            if (count == 0) return false;
            bytes = bytes.subspan(static_cast<std::size_t>(count));
            pos += count;
        }
        return true;
    }

    void WriteAll(Bytes bytes) const {
        while (!bytes.empty()) {
            const auto count = sceKernelWrite(fd, bytes.data(), bytes.size());
            if (count <= 0) throw std::runtime_error("JPEG metadata writer: file write failed");
            bytes = bytes.subspan(static_cast<std::size_t>(count));
        }
    }

    int fd;
};

class TemporaryFile {
public:
    ~TemporaryFile() {
        if (!owned) return;
        if (file.fd >= 0) {
            sceKernelClose(file.fd);
            file.fd = -1;
        }
        sceKernelUnlink(kTemporaryPath);
    }

    void CreateExclusive() {
        static_cast<void>(sceKernelMkdir("/user", 0777));
        static_cast<void>(sceKernelMkdir("/user/av_contents", 0777));
        static_cast<void>(sceKernelMkdir(kTemporaryDirectory, 0777));
        const int descriptor = sceKernelOpen(kTemporaryPath, SCE_KERNEL_O_WRONLY | SCE_KERNEL_O_CREAT | SCE_KERNEL_O_EXCL, 0600);
        if (descriptor < 0)
            NotImplemented_nid_no_patch("JPEG metadata writer: cannot create temporary file exclusively");
        file.fd = descriptor;
        owned = true;
    }

    void Commit(const char* destination, std::uint16_t mode) {
        const auto preserveMode = [&] {
            if (sceKernelFchmod(file.fd, static_cast<std::uint16_t>(mode & 0777)) != 0)
                throw std::runtime_error("JPEG metadata writer: failed to preserve file mode");
        };
#ifdef _WIN32
        preserveMode();
#endif
        if (sceKernelFsync(file.fd) != 0)
            throw std::runtime_error("JPEG metadata writer: failed to sync temporary file");
#ifdef _WIN32
        file.Close();
#endif
        if (sceKernelRename(kTemporaryPath, destination) != 0)
            throw std::runtime_error("JPEG metadata writer: failed to replace target file");
        owned = false;
#ifndef _WIN32
        preserveMode();
        file.Close();
#endif
    }

    OpenFile file;

private:
    bool owned = false;
};

int ParseJpeg(const OpenFile& file, SourceLayout& layout) {
    std::array<Byte, 2> pair{};
    if (!file.ReadAt(0, layout.stat.st_size, pair) || pair[0] != 0xff || pair[1] != 0xd8)
        return kInvalidFile;
    for (std::int64_t pos = 2; pos < layout.stat.st_size;) {
        if (!file.ReadAt(pos, layout.stat.st_size, pair) || pair[0] != 0xff)
            return kInvalidFile;
        const auto marker = pair[1];
        if (marker == 0xff) {
            ++pos;
            continue;
        }
        const std::int64_t markerPos = pos;
        pos += 2;
        if (marker == 0xda || marker == 0xd9) break;
        if (marker == 1 || (marker >= 0xd0 && marker <= 0xd7)) continue;
        if (!file.ReadAt(pos, layout.stat.st_size, pair)) return kInvalidFile;
        const auto length = ReadUint(pair, false);
        if (length < 2 || length > static_cast<std::uint64_t>(layout.stat.st_size - pos))
            return kInvalidFile;
        if (marker == 0xe1 && length >= 8) {
            std::array<Byte, 6> signature{};
            if (!file.ReadAt(pos + 2, layout.stat.st_size, signature)) return kInvalidFile;
            if (std::memcmp(signature.data(), kExifSignature.data(), kExifSignature.size()) == 0) {
                if (layout.hasExif) {
                    layout.multipleExif = true;
                } else {
                    layout.hasExif = true;
                    layout.exifPos = markerPos;
                    layout.exifSegmentEnd = pos + static_cast<std::int64_t>(length);
                    layout.exif.resize(length - 8);
                    if (!layout.exif.empty() && !file.ReadAt(pos + 8, layout.stat.st_size, layout.exif))
                        return kInvalidFile;
                }
            }
        }
        if (marker == 0xe2 && length >= 6) {
            std::array<Byte, 4> id{};
            if (!file.ReadAt(pos + 2, layout.stat.st_size, id)) return kInvalidFile;
            if (std::memcmp(id.data(), "MPF\0", 4) == 0) layout.multiPicture = true;
        }
        if (marker >= 0xc0 && marker <= 0xcf && marker != 0xc4 && marker != 0xc8 && marker != 0xcc) {
            std::array<Byte, 6> fields{};
            if (length < 8 || !file.ReadAt(pos + 2, layout.stat.st_size, fields) || !fields[5] ||
                length != 8u + 3u * fields[5])
                return kInvalidFile;
            if (!ReadUintAt(fields, 1, 2, false) || !ReadUintAt(fields, 3, 2, false))
                return kInvalidFile;
            layout.hasSof = true;
        }
        pos += static_cast<std::int64_t>(length);
    }
    return layout.hasSof ? 0 : kInvalidFile;
}

bool IsMissingPath(int error) {
    return error == SCE_KERNEL_ERROR_ENOENT || error == SCE_KERNEL_ERROR_ENOTDIR;
}

bool IsAbsoluteGuestPath(std::string_view path) {
    if (path.empty() || path.front() == '/' || path.front() == '\\')
        return true;
#ifdef _WIN32
    const char drive = path.front();
    const bool asciiLetter = (drive >= 'A' && drive <= 'Z') || (drive >= 'a' && drive <= 'z');
    if (path.size() > 1 && asciiLetter && path[1] == ':')
        return true;
#endif
    return false;
}

int CaptureGuestBase(const char* path, std::string& base) {
    if (!path || IsAbsoluteGuestPath(path))
        return 0;
    int& guestErrno = *__error_nid_postfix();
    for (std::size_t capacity = 1024;; capacity *= 2) {
        base.resize(capacity);
        const int saved = guestErrno;
        const char* cwd = getcwd_nid_postfix(base.data(), base.size());
        const int error = cwd ? 0 : guestErrno;
        guestErrno = saved;
        if (cwd) {
            base.resize(std::strlen(cwd));
            return 0;
        }
        if (IsMissingPath(SceKernelError(error))) return kInvalidFile;
        if (SceKernelError(error) != SCE_KERNEL_ERROR_ERANGE || capacity > base.max_size() / 2)
            throw std::runtime_error("JPEG metadata writer: cannot get working directory");
    }
}

class ScopedResolutionBase {
public:
    explicit ScopedResolutionBase(const std::string& cwd) noexcept
        : previous(SetResolutionBase_nid_no_patch(cwd.empty() ? nullptr : cwd.c_str() + 1)) {}
    ~ScopedResolutionBase() { SetResolutionBase_nid_no_patch(previous); }
    ScopedResolutionBase(const ScopedResolutionBase&) = delete;
    ScopedResolutionBase& operator=(const ScopedResolutionBase&) = delete;

private:
    const char* previous;
};

bool IsRegularFile(const FileStat& stat) {
    return (stat.st_mode & kFileTypeMask) == kRegularFile && stat.st_size >= 0;
}

void ValidateLayout(const SourceLayout& layout) {
    if (layout.multiPicture)
        NotImplemented_nid_no_patch("JPEG metadata writer: multi-picture format");
    if (!layout.hasExif)
        NotImplemented_nid_no_patch("JPEG metadata writer: JPEG without Exif APP1");
    if (layout.multipleExif)
        NotImplemented_nid_no_patch("JPEG metadata writer: multiple Exif APP1 segments");
}

int OpenAndParse(const char* path, OpenFile& file, SourceLayout& layout) {
    FileStat preStat{};
    const int statError = sceKernelStat(path, &preStat);
    if (IsMissingPath(statError)) return kInvalidFile;
    if (statError != 0 || !IsRegularFile(preStat))
        throw std::runtime_error("JPEG metadata writer: cannot stat a regular source file");
    if (ResolveArchivedPath_nid_no_patch(path, false) != ResolveArchivedPath_nid_no_patch(path, true))
        return kInvalidFile;
    const int fd = sceKernelOpen(path, SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_NOFOLLOW, 0);
    if (fd == SCE_KERNEL_ERROR_EMLINK)
        NotImplemented_nid_no_patch("JPEG metadata writer: symbolic link destination");
    if (IsMissingPath(fd)) return kInvalidFile;
    if (fd < 0) throw std::runtime_error("JPEG metadata writer: cannot open source");
    file.fd = fd;
    if (sceKernelFstat(file.fd, &layout.stat) != 0 || !IsRegularFile(layout.stat))
        throw std::runtime_error("JPEG metadata writer: cannot stat the open source");
    if (layout.stat.st_dev != preStat.st_dev || layout.stat.st_ino != preStat.st_ino)
        throw std::runtime_error("JPEG metadata writer: source changed while opening");
    return ParseJpeg(file, layout);
}

bool SameSource(const SourceLayout& first, const SourceLayout& second) {
    return first.stat.st_dev == second.stat.st_dev &&
           first.stat.st_ino == second.stat.st_ino &&
           first.stat.st_size == second.stat.st_size &&
           first.stat.st_mtim.tv_sec == second.stat.st_mtim.tv_sec &&
           first.stat.st_mtim.tv_nsec == second.stat.st_mtim.tv_nsec &&
           first.exifPos == second.exifPos &&
           first.exifSegmentEnd == second.exifSegmentEnd &&
           first.exif == second.exif;
}

std::string FormatLocalDateTime() {
    RtcDateTime now{};
    if (sceRtcGetCurrentClockLocalTime(&now) != 0)
        throw std::runtime_error("JPEG metadata writer: failed to get local RTC time");
    if (now.year > 9999 || now.month < 1 || now.month > 12 || now.day < 1 || now.day > 31 ||
        now.hour > 23 || now.minute > 59 || now.second > 59)
        throw std::runtime_error("JPEG metadata writer: invalid local RTC time");
    char buffer[20]{};
    const int written = std::snprintf(buffer, sizeof(buffer), "%04u:%02u:%02u %02u:%02u:%02u",
        now.year, now.month, now.day, now.hour, now.minute, now.second);
    if (written != 19)
        throw std::runtime_error("JPEG metadata writer: failed to format local RTC time");
    return std::string(buffer, 20);
}

std::optional<int> ReadMetadataUpdates(const void* metadata, JpegParser::Allocate allocate,
    JpegParser::Free release, MetadataUpdates& updates) {
    using Getter = int (APS5_VABI*)(void*, const GuestString*, MetadataValue*);
    const auto get = Virtual<Getter>(metadata, 0x10);
    constexpr std::array<std::string_view, 5> keys{
        "title", "appli_title", "comment", "appli_title_id", "appli_content_id"};
    std::array<std::optional<std::string>*, 5> targets{
        &updates.title, &updates.appliTitle, &updates.comment, &updates.appliTitleId, &updates.appliContentId};
    std::array<int, 5> results{};
    bool anyPresent = false;
    for (std::size_t i = 0; i < keys.size(); ++i) {
        const std::string_view name = keys[i];
        GuestString key{};
        key.size = name.size();
        key.capacity = std::max<std::size_t>(15, name.size());
        std::unique_ptr<void, JpegParser::Free> longKey(nullptr, release);
        if (name.size() < 16) {
            std::memcpy(key.bytes, name.data(), name.size());
        } else {
            longKey.reset(allocate(name.size() + 1));
            if (!longKey) throw std::bad_alloc();
            CopyOut(longKey.get(), name.data(), name.size() + 1);
            key.pointer = static_cast<const char*>(longKey.get());
        }
        MetadataValue value{2, 0, {.text = nullptr}};
        const int result = get(const_cast<void*>(metadata), &key, &value);
        results[i] = result;
        if (result != 0) continue;
        anyPresent = true;
        if (value.type != 2 || value.size < 0 ||
            static_cast<std::uint64_t>(value.size) > kMaxTiffSize)
            throw std::invalid_argument("JPEG metadata writer: invalid metadata text");
        std::string text;
        if (value.size > 0) {
            if (!value.text)
                throw std::invalid_argument("JPEG metadata writer: null metadata text");
            text.resize(static_cast<std::size_t>(value.size));
            CopyIn(text.data(), value.text, text.size());
        }
        *targets[i] = std::move(text);
    }
    if (!anyPresent) {
        const int first = results[0];
        for (int result : results) {
            if (result != first)
                NotImplemented_nid_no_patch("JPEG metadata writer: mixed metadata lookup failure");
        }
        return first;
    }
    for (int result : results) {
        if (result != 0 && result != 1)
            NotImplemented_nid_no_patch("JPEG metadata writer: metadata lookup failure mixed with present keys");
    }
    return std::nullopt;
}

std::size_t TypeUnitSize(std::uint16_t type) {
    switch (type) {
    case 1:
    case 2:
    case 6:
    case 7:
        return 1;
    case 3:
    case 8:
        return 2;
    case 4:
    case 9:
    case 11:
        return 4;
    case 5:
    case 10:
    case 12:
        return 8;
    default:
        return 0;
    }
}

bool IsSupportedTag(std::uint16_t tag, bool inSubIfd) {
    if (!inSubIfd) {
        switch (tag) {
        case 0x0100:
        case 0x0101:
        case 0x0102:
        case 0x0103:
        case 0x0106:
        case 0x010e:
        case 0x010f:
        case 0x0110:
        case 0x0112:
        case 0x0115:
        case 0x011a:
        case 0x011b:
        case 0x011c:
        case 0x0128:
        case 0x0131:
        case 0x0132:
        case 0x013b:
        case 0x0213:
        case 0x8298:
        case 0x8769:
            return true;
        default:
            return false;
        }
    }
    switch (tag) {
    case 0x829a:
    case 0x829d:
    case 0x8822:
    case 0x8827:
    case 0x9000:
    case 0x9003:
    case 0x9004:
    case 0x9010:
    case 0x9011:
    case 0x9012:
    case 0x9101:
    case 0x9102:
    case 0x9201:
    case 0x9202:
    case 0x9203:
    case 0x9204:
    case 0x9205:
    case 0x9206:
    case 0x9207:
    case 0x9208:
    case 0x9209:
    case 0x920a:
    case 0x9214:
    case 0x927c:
    case 0x9286:
    case 0x9290:
    case 0x9291:
    case 0x9292:
    case 0xa000:
    case 0xa001:
    case 0xa002:
    case 0xa003:
    case 0xa20e:
    case 0xa20f:
    case 0xa210:
    case 0xa217:
    case 0xa300:
    case 0xa301:
    case 0xa401:
    case 0xa402:
    case 0xa403:
    case 0xa404:
    case 0xa405:
    case 0xa406:
    case 0xa407:
    case 0xa408:
    case 0xa409:
    case 0xa40a:
    case 0xa40c:
    case 0xa420:
        return true;
    default:
        return false;
    }
}

std::vector<MakerFrame> ParseSonyMakerNote(Bytes maker) {
    if (maker.size() < 24 ||
        std::memcmp(maker.data(), kMakerSignature.data(), kMakerSignature.size()) != 0 ||
        maker[15] != 1 || maker[16] != 0 || maker[17] != 0)
        NotImplemented_nid_no_patch("JPEG metadata writer: unsupported MakerNote");
    const std::uint32_t blockSize = ReadUintAt(maker, 18, 4, false);
    const std::uint32_t count = ReadUintAt(maker, 22, 2, false);
    if (count > kMaxMakerNoteFrames)
        NotImplemented_nid_no_patch("JPEG metadata writer: invalid MakerNote frame count");
    Bytes cursor = maker.subspan(24);
    std::vector<MakerFrame> frames;
    frames.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        if (cursor.size() < 19 ||
            std::memcmp(cursor.data(), "TXXX", 4) != 0 ||
            cursor[8] != 0 || cursor[9] != 0 || cursor[10] != 3 || cursor[18] != 0)
            NotImplemented_nid_no_patch("JPEG metadata writer: unsupported MakerNote frame");
        const std::uint32_t size = ReadUintAt(cursor, 4, 4, false);
        if (size < 10 || size > kMaxMakerNoteFramePayload || !Fits(cursor, 10, size))
            NotImplemented_nid_no_patch("JPEG metadata writer: invalid MakerNote frame size");
        MakerFrame frame;
        std::memcpy(frame.id.data(), cursor.data() + 14, 4);
        Bytes text = cursor.subspan(19, size - 9);
        while (!text.empty() && text.back() == 0) text = text.first(text.size() - 1);
        frame.text.assign(text.begin(), text.end());
        frames.push_back(std::move(frame));
        cursor = cursor.subspan(10 + size);
    }
    const std::size_t frameEndSize = maker.size() - cursor.size();
    for (Byte byte : cursor) {
        if (byte != 0)
            NotImplemented_nid_no_patch("JPEG metadata writer: unexpected MakerNote trailing data");
    }
    if (blockSize != 0 && blockSize != frameEndSize - 22)
        NotImplemented_nid_no_patch("JPEG metadata writer: inconsistent MakerNote block size");
    return frames;
}

bool IsReplacedMakerId(const std::array<char, 4>& id, const MetadataUpdates& updates) {
    const std::string_view name(id.data(), id.size());
    return (name == "ALBM" && updates.appliTitle.has_value()) ||
           (name == "GDSC" && updates.comment.has_value()) ||
           (name == "GPNM" && updates.appliTitleId.has_value()) ||
           (name == "GCID" && updates.appliContentId.has_value());
}

std::vector<Byte> BuildMakerNote(Bytes existing, const MetadataUpdates& updates) {
    std::vector<MakerFrame> frames;
    if (!existing.empty()) {
        for (auto& frame : ParseSonyMakerNote(existing)) {
            if (!IsReplacedMakerId(frame.id, updates))
                frames.push_back(std::move(frame));
        }
    }
    const auto appendIfNonEmpty = [&](std::array<char, 4> id, const std::optional<std::string>& value) {
        if (!value || value->empty()) return;
        MakerFrame frame;
        frame.id = id;
        frame.text.assign(value->begin(), value->end());
        frames.push_back(std::move(frame));
    };
    appendIfNonEmpty({'A', 'L', 'B', 'M'}, updates.appliTitle);
    appendIfNonEmpty({'G', 'D', 'S', 'C'}, updates.comment);
    appendIfNonEmpty({'G', 'P', 'N', 'M'}, updates.appliTitleId);
    appendIfNonEmpty({'G', 'C', 'I', 'D'}, updates.appliContentId);
    if (frames.empty())
        return {};
    if (frames.size() > kMaxMakerNoteFrames)
        NotImplemented_nid_no_patch("JPEG metadata writer: too many MakerNote frames");
    std::vector<Byte> out;
    out.insert(out.end(), kMakerSignature.begin(), kMakerSignature.end());
    out.insert(out.end(), {1, 0, 0, 0, 0, 0, 0, 0, 0});
    for (const auto& frame : frames) {
        if (frame.text.size() > kMaxTiffSize || frame.text.size() + 10 > kMaxMakerNoteFramePayload)
            NotImplemented_nid_no_patch("JPEG metadata writer: MakerNote frame exceeds limit");
        const std::uint32_t size = static_cast<std::uint32_t>(frame.text.size() + 10);
        out.insert(out.end(), {'T', 'X', 'X', 'X'});
        AppendUint(out, size, 4, false);
        out.insert(out.end(), {0, 0, 3, 'X', 'X', 'X'});
        out.insert(out.end(), frame.id.begin(), frame.id.end());
        out.push_back(0);
        out.insert(out.end(), frame.text.begin(), frame.text.end());
        out.push_back(0);
        if (out.size() > kMaxTiffSize)
            NotImplemented_nid_no_patch("JPEG metadata writer: MakerNote exceeds APP1 limit");
    }
    WriteUintAt(out, 18, static_cast<std::uint32_t>(out.size() - 22), 4, false);
    WriteUintAt(out, 22, static_cast<std::uint32_t>(frames.size()), 2, false);
    return out;
}

std::size_t EntryByteSize(const TiffEntry& entry) {
    return static_cast<std::size_t>(entry.count) * TypeUnitSize(entry.type);
}

std::vector<Byte> EntryBytes(const TiffEntry& entry) {
    const std::size_t byteSize = EntryByteSize(entry);
    if (byteSize <= 4)
        return std::vector<Byte>(entry.inlineBytes.begin(), entry.inlineBytes.begin() + byteSize);
    return entry.data;
}

TiffEntry MakeEntry(std::uint16_t tag, std::uint16_t type, std::vector<Byte> bytes) {
    const std::size_t unitSize = TypeUnitSize(type);
    if (!unitSize || bytes.size() % unitSize != 0 || bytes.size() / unitSize > UINT32_MAX)
        throw std::invalid_argument("JPEG metadata writer: invalid TIFF entry size");
    TiffEntry entry;
    entry.tag = tag;
    entry.type = type;
    entry.count = static_cast<std::uint32_t>(bytes.size() / unitSize);
    if (bytes.size() <= 4) {
        if (!bytes.empty()) std::memcpy(entry.inlineBytes.data(), bytes.data(), bytes.size());
    } else {
        entry.data = std::move(bytes);
    }
    return entry;
}

void RemoveTag(std::vector<TiffEntry>& entries, std::uint16_t tag) {
    entries.erase(std::remove_if(entries.begin(), entries.end(),
        [tag](const TiffEntry& entry) { return entry.tag == tag; }), entries.end());
}

TiffEntry* FindTag(std::vector<TiffEntry>& entries, std::uint16_t tag) {
    const auto found = std::find_if(entries.begin(), entries.end(),
        [tag](const TiffEntry& entry) { return entry.tag == tag; });
    return found == entries.end() ? nullptr : &*found;
}

void SortEntries(std::vector<TiffEntry>& entries) {
    std::sort(entries.begin(), entries.end(),
        [](const TiffEntry& left, const TiffEntry& right) { return left.tag < right.tag; });
}

struct ParsedDirectory {
    std::size_t offset = 0;
    std::size_t tableSize = 0;
    std::vector<TiffEntry> entries;
    std::optional<std::size_t> subIfdOffset;
};

ParsedDirectory ParseDirectory(Bytes tiff, std::size_t offset, bool little, bool inSubIfd,
    std::size_t& copiedBytes) {
    if (offset < 8 || !Fits(tiff, offset, 2))
        NotImplemented_nid_no_patch("JPEG metadata writer: malformed TIFF directory");
    const std::uint32_t count = ReadUintAt(tiff, offset, 2, little);
    const std::uint64_t tableSize64 = 2 + std::uint64_t{count} * 12 + 4;
    if (tableSize64 > tiff.size() || !Fits(tiff, offset, static_cast<std::size_t>(tableSize64)))
        NotImplemented_nid_no_patch("JPEG metadata writer: truncated TIFF directory");
    const std::size_t tableSize = static_cast<std::size_t>(tableSize64);
    const std::uint32_t nextIfd = ReadUintAt(tiff, offset + 2 + std::size_t{count} * 12, 4, little);
    if (nextIfd != 0)
        NotImplemented_nid_no_patch("JPEG metadata writer: chained TIFF directory");
    ParsedDirectory directory;
    directory.offset = offset;
    directory.tableSize = tableSize;
    for (std::uint32_t i = 0; i < count; ++i) {
        const Bytes raw = tiff.subspan(offset + 2 + std::size_t{i} * 12, 12);
        const std::uint16_t tag = static_cast<std::uint16_t>(ReadUintAt(raw, 0, 2, little));
        const std::uint16_t type = static_cast<std::uint16_t>(ReadUintAt(raw, 2, 2, little));
        const std::uint32_t units = ReadUintAt(raw, 4, 4, little);
        if (std::any_of(directory.entries.begin(), directory.entries.end(),
                [tag](const TiffEntry& entry) { return entry.tag == tag; }))
            NotImplemented_nid_no_patch("JPEG metadata writer: duplicate TIFF tag");
        if (!IsSupportedTag(tag, inSubIfd))
            NotImplemented_nid_no_patch("JPEG metadata writer: unsupported TIFF tag");
        const std::size_t unitSize = TypeUnitSize(type);
        if (!unitSize)
            NotImplemented_nid_no_patch("JPEG metadata writer: unsupported TIFF field type");
        const std::uint64_t byteSize = std::uint64_t{units} * unitSize;
        if (byteSize > tiff.size())
            NotImplemented_nid_no_patch("JPEG metadata writer: invalid TIFF field size");
        if (!inSubIfd && tag == 0x8769) {
            if (type != 4 || units != 1)
                NotImplemented_nid_no_patch("JPEG metadata writer: malformed Exif SubIFD pointer");
            directory.subIfdOffset = ReadUintAt(raw, 8, 4, little);
        } else if (!inSubIfd && (tag == 0x010e || tag == 0x0132) && type != 2) {
            NotImplemented_nid_no_patch("JPEG metadata writer: malformed IFD0 text tag");
        } else if (inSubIfd && tag == 0x927c && type != 7) {
            NotImplemented_nid_no_patch("JPEG metadata writer: malformed MakerNote tag");
        }
        TiffEntry entry;
        entry.tag = tag;
        entry.type = type;
        entry.count = units;
        if (byteSize <= 4) {
            std::memcpy(entry.inlineBytes.data(), raw.data() + 8, 4);
        } else {
            const std::uint32_t valueOffset = ReadUintAt(raw, 8, 4, little);
            if (valueOffset < 8 || !Fits(tiff, valueOffset, static_cast<std::size_t>(byteSize)))
                NotImplemented_nid_no_patch("JPEG metadata writer: out-of-bounds TIFF field data");
            if (byteSize > kMaxTiffSize - copiedBytes)
                NotImplemented_nid_no_patch("JPEG metadata writer: TIFF field payload exceeds APP1 limit");
            copiedBytes += static_cast<std::size_t>(byteSize);
            const Bytes valueBytes = tiff.subspan(valueOffset, static_cast<std::size_t>(byteSize));
            entry.data.assign(valueBytes.begin(), valueBytes.end());
        }
        directory.entries.push_back(std::move(entry));
    }
    return directory;
}

void ValidateDataBounds(Bytes tiff, const ParsedDirectory& dir, const ParsedDirectory& ifd0,
    const ParsedDirectory* subIfd, bool little) {
    for (std::uint32_t i = 0; i < dir.entries.size(); ++i) {
        const Bytes raw = tiff.subspan(dir.offset + 2 + std::size_t{i} * 12, 12);
        const std::size_t byteSize = EntryByteSize(dir.entries[i]);
        if (byteSize <= 4) continue;
        const std::size_t valueOffset = ReadUintAt(raw, 8, 4, little);
        if (RangesOverlap(valueOffset, byteSize, ifd0.offset, ifd0.tableSize) ||
            (subIfd && RangesOverlap(valueOffset, byteSize, subIfd->offset, subIfd->tableSize)))
            NotImplemented_nid_no_patch("JPEG metadata writer: overlapping TIFF field data");
    }
}

void SerializeDirectory(std::vector<Byte>& out, std::vector<Byte>& data, std::size_t dataStart,
    const std::vector<TiffEntry>& entries, bool little) {
    AppendUint(out, static_cast<std::uint32_t>(entries.size()), 2, little);
    for (const auto& entry : entries) {
        AppendUint(out, entry.tag, 2, little);
        AppendUint(out, entry.type, 2, little);
        AppendUint(out, entry.count, 4, little);
        if (EntryByteSize(entry) > 4) {
            if (dataStart > kMaxTiffSize || data.size() > kMaxTiffSize - dataStart)
                NotImplemented_nid_no_patch("JPEG metadata writer: Exif APP1 exceeds 65535 bytes");
            const std::size_t pad = (dataStart + data.size()) & 1u;
            if (pad > kMaxTiffSize - dataStart - data.size() ||
                entry.data.size() > kMaxTiffSize - dataStart - data.size() - pad)
                NotImplemented_nid_no_patch("JPEG metadata writer: Exif APP1 exceeds 65535 bytes");
            if (pad) data.push_back(0);
            AppendUint(out, static_cast<std::uint32_t>(dataStart + data.size()), 4, little);
            data.insert(data.end(), entry.data.begin(), entry.data.end());
        } else {
            out.insert(out.end(), entry.inlineBytes.begin(), entry.inlineBytes.end());
        }
    }
    AppendUint(out, 0, 4, little);
}

std::vector<Byte> RebuildExif(Bytes tiff, const std::string& dateTime, const MetadataUpdates& updates) {
    if (tiff.size() < 8 || tiff.size() > kMaxTiffSize || tiff[0] != tiff[1] ||
        (tiff[0] != 'I' && tiff[0] != 'M'))
        NotImplemented_nid_no_patch("JPEG metadata writer: malformed TIFF header");
    const bool little = tiff[0] == 'I';
    if (ReadUintAt(tiff, 2, 2, little) != 42)
        NotImplemented_nid_no_patch("JPEG metadata writer: unsupported TIFF magic");
    const std::size_t ifd0Offset = ReadUintAt(tiff, 4, 4, little);
    std::size_t copiedBytes = 0;
    ParsedDirectory ifd0 = ParseDirectory(tiff, ifd0Offset, little, false, copiedBytes);
    std::optional<ParsedDirectory> subIfd;
    if (ifd0.subIfdOffset) {
        ParsedDirectory parsed = ParseDirectory(tiff, *ifd0.subIfdOffset, little, true, copiedBytes);
        if (RangesOverlap(ifd0.offset, ifd0.tableSize, parsed.offset, parsed.tableSize))
            NotImplemented_nid_no_patch("JPEG metadata writer: overlapping TIFF directories");
        subIfd.emplace(std::move(parsed));
    }
    const ParsedDirectory* subPtr = subIfd ? &*subIfd : nullptr;
    ValidateDataBounds(tiff, ifd0, ifd0, subPtr, little);
    if (subIfd) ValidateDataBounds(tiff, *subIfd, ifd0, subPtr, little);

    if (updates.title) {
        RemoveTag(ifd0.entries, 0x010e);
        std::vector<Byte> text;
        if (updates.title->empty()) {
            text.assign(2, 0);
        } else {
            if (updates.title->size() >= kMaxTiffSize)
                NotImplemented_nid_no_patch("JPEG metadata writer: title exceeds APP1 limit");
            text.assign(updates.title->begin(), updates.title->end());
            text.push_back(0);
        }
        ifd0.entries.push_back(MakeEntry(0x010e, 2, std::move(text)));
    }
    RemoveTag(ifd0.entries, 0x0132);
    ifd0.entries.push_back(MakeEntry(0x0132, 2, std::vector<Byte>(dateTime.begin(), dateTime.end())));

    bool hasSubIfd = subIfd.has_value();
    std::vector<TiffEntry> subEntries = subIfd ? std::move(subIfd->entries) : std::vector<TiffEntry>{};
    if (updates.HasMakerNoteUpdates()) {
        hasSubIfd = true;
        std::vector<Byte> existing;
        if (const TiffEntry* maker = FindTag(subEntries, 0x927c))
            existing = EntryBytes(*maker);
        std::vector<Byte> rebuilt = BuildMakerNote(existing, updates);
        RemoveTag(subEntries, 0x927c);
        subEntries.push_back(MakeEntry(0x927c, 7, std::move(rebuilt)));
    } else if (TiffEntry* maker = FindTag(subEntries, 0x927c)) {
        std::vector<Byte> existing = EntryBytes(*maker);
        if (!existing.empty()) {
            static_cast<void>(ParseSonyMakerNote(existing));
            if (existing.size() >= kMaxTiffSize)
                NotImplemented_nid_no_patch("JPEG metadata writer: MakerNote exceeds APP1 limit");
            existing.push_back(0);
            *maker = MakeEntry(0x927c, 7, std::move(existing));
        }
    }

    if (hasSubIfd) RemoveTag(ifd0.entries, 0x8769);
    const std::size_t ifd0Count = ifd0.entries.size() + (hasSubIfd ? 1 : 0);
    const std::size_t subIfdOffset = 8 + 2 + ifd0Count * 12 + 4;
    const std::size_t subIfdSize = hasSubIfd ? 2 + subEntries.size() * 12 + 4 : 0;
    const std::size_t dataStart = subIfdOffset + subIfdSize;
    if (dataStart > kMaxTiffSize)
        NotImplemented_nid_no_patch("JPEG metadata writer: Exif APP1 exceeds 65535 bytes");
    if (hasSubIfd) {
        std::vector<Byte> offsetBytes;
        AppendUint(offsetBytes, static_cast<std::uint32_t>(subIfdOffset), 4, little);
        ifd0.entries.push_back(MakeEntry(0x8769, 4, std::move(offsetBytes)));
    }
    SortEntries(ifd0.entries);
    if (hasSubIfd) SortEntries(subEntries);

    std::vector<Byte> out;
    out.reserve(dataStart);
    out.push_back(little ? 'I' : 'M');
    out.push_back(little ? 'I' : 'M');
    AppendUint(out, 42, 2, little);
    AppendUint(out, 8, 4, little);
    std::vector<Byte> data;
    SerializeDirectory(out, data, dataStart, ifd0.entries, little);
    if (hasSubIfd) SerializeDirectory(out, data, dataStart, subEntries, little);
    out.insert(out.end(), data.begin(), data.end());
    return out;
}

void CopyRange(const OpenFile& source, const OpenFile& destination, std::int64_t start,
    std::int64_t end, std::int64_t fileSize, std::vector<Byte>& buffer) {
    if (start < 0 || end < start || end > fileSize)
        throw std::runtime_error("JPEG metadata writer: invalid copy range");
    std::int64_t pos = start;
    while (pos < end) {
        const std::size_t chunk = static_cast<std::size_t>(
            std::min<std::uint64_t>(static_cast<std::uint64_t>(end - pos), buffer.size()));
        const std::span<Byte> slice(buffer.data(), chunk);
        if (!source.ReadAt(pos, fileSize, slice))
            throw std::runtime_error("JPEG metadata writer: source truncated during copy");
        destination.WriteAll(slice);
        pos += static_cast<std::int64_t>(chunk);
    }
}

void WriteApp1Segment(const OpenFile& destination, Bytes tiff) {
    if (tiff.size() > kMaxTiffSize)
        NotImplemented_nid_no_patch("JPEG metadata writer: Exif APP1 exceeds 65535 bytes");
    std::vector<Byte> header;
    header.reserve(10);
    header.push_back(0xff);
    header.push_back(0xe1);
    AppendUint(header, static_cast<std::uint32_t>(tiff.size() + 8), 2, false);
    header.insert(header.end(), kExifSignature.begin(), kExifSignature.end());
    destination.WriteAll(header);
    destination.WriteAll(tiff);
}

} // namespace

int JpegParser::WriteFields_nid_no_patch(const char* path, const void* metadata, Allocate allocate, Free release) {
    std::string basePath;
    if (const int error = CaptureGuestBase(path, basePath); error != 0)
        return error;
    FileStat temporary{};
    static_cast<void>(sceKernelStat(kTemporaryPath, &temporary));
    SourceLayout initial;
    {
        OpenFile source;
        const ScopedResolutionBase scopedBase(basePath);
        if (const int error = OpenAndParse(path, source, initial); error != 0)
            return error;
    }
    ValidateLayout(initial);
    const std::string dateTime = FormatLocalDateTime();
    MetadataUpdates updates;
    if (const auto status = ReadMetadataUpdates(metadata, allocate, release, updates))
        return *status;
    const std::lock_guard lock(g_writerMutex);
    OpenFile source;
    SourceLayout current;
    {
        const ScopedResolutionBase scopedBase(basePath);
        if (const int error = OpenAndParse(path, source, current); error != 0)
            throw std::runtime_error("JPEG metadata writer: source changed before update");
    }
    ValidateLayout(current);
    if (!SameSource(initial, current))
        throw std::runtime_error("JPEG metadata writer: source changed before update");
    const std::vector<Byte> rebuiltTiff = RebuildExif(current.exif, dateTime, updates);
    TemporaryFile output;
    output.CreateExclusive();
    std::vector<Byte> buffer(kCopyChunkSize);
    CopyRange(source, output.file, 0, current.exifPos, current.stat.st_size, buffer);
    WriteApp1Segment(output.file, rebuiltTiff);
    CopyRange(source, output.file, current.exifSegmentEnd, current.stat.st_size, current.stat.st_size, buffer);
    Byte extra = 0;
    const std::int64_t tail = sceKernelPread(source.fd, &extra, 1, current.stat.st_size);
    if (tail < 0) throw std::runtime_error("JPEG metadata writer: source verification read failed");
    if (tail != 0) throw std::runtime_error("JPEG metadata writer: source grew during update");
    source.Close();
    {
        const ScopedResolutionBase scopedBase(basePath);
        output.Commit(path, current.stat.st_mode);
    }
    return 0;
}
