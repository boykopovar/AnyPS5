#include "prx/libSceFreeType/include/GuestObjects.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include FT_TRUETYPE_TABLES_H

#include <algorithm>
#include <bit>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>
#include <vector>

using namespace FreeType;

namespace {

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() noexcept { errno = savedErrno; }
};

bool ValidSpan(const void* pointer, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!pointer) return false;
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    return bytes - 1 <= std::numeric_limits<std::uintptr_t>::max() - address;
}

bool GuestCopyInPreservingErrno(void* destination, const void* source, std::size_t size) {
    if (size == 0) return true;
    if (!ValidSpan(source, size)) return false;
    const ErrnoGuard savedErrno;
    return GuestCopyIn_nid_no_patch(destination, source, size);
}

bool GuestCopyOutPreservingErrno(void* destination, const void* source, std::size_t size) {
    if (size == 0) return true;
    if (!ValidSpan(destination, size)) return false;
    const ErrnoGuard savedErrno;
    return GuestCopyOut_nid_no_patch(destination, source, size);
}

class CheckedWrite {
public:
    bool Open(void* target, std::size_t size) {
        if (size == 0) {
            destination = target;
            bytes = 0;
            return true;
        }
        if (!ValidSpan(target, size)) return false;
        const ErrnoGuard savedErrno;
        writeGuard.emplace(target, size);
        if (!writeGuard->Open() || !GuestWritable_nid_no_patch(target, size)) {
            writeGuard.reset();
            return false;
        }
        destination = target;
        bytes = size;
        return true;
    }

    bool Write(const void* source) const {
        if (bytes == 0) return true;
        if (!destination) return false;
        const ErrnoGuard savedErrno;
        return GuestCopyOut_nid_no_patch(destination, source, bytes);
    }

private:
    std::optional<GuestArena::HostWrite> writeGuard;
    void* destination = nullptr;
    std::size_t bytes = 0;
};

FT_Error QueryTableLength(FT_Face face, std::uint64_t tag, FT_ULong& length) {
    length = 0;
    if constexpr (sizeof(FT_ULong) < sizeof(tag)) {
        if (tag > std::numeric_limits<FT_ULong>::max()) {
            const auto error = FT_Load_Sfnt_Table(face, 0, 0, nullptr, &length);
            return error != 0 ? error : FT_Err_Table_Missing;
        }
    }
    return FT_Load_Sfnt_Table(face, static_cast<FT_ULong>(tag), 0, nullptr, &length);
}

}

extern "C" {

int APS5_VABI FT_Sfnt_Table_Info_nid_postfix(GuestFaceRec* face, std::uint32_t tableIndex, std::uint64_t* tag, std::uint64_t* length) {
    const GuestFace* owner = FaceOf(face);
    FT_ULong nativeTag = 0;
    FT_ULong nativeLength = 0;
    const auto error = FT_Sfnt_Table_Info(owner ? owner->host : nullptr, tableIndex, tag ? &nativeTag : nullptr, length ? &nativeLength : nullptr);
    if (error == 0) {
        CheckedWrite tagWrite;
        CheckedWrite lengthWrite;
        if ((tag && !tagWrite.Open(tag, sizeof(*tag))) || (length && !lengthWrite.Open(length, sizeof(*length)))) {
            return FT_Err_Invalid_Argument;
        }
        std::uint64_t previousTag = 0;
        const bool havePreviousTag = tag && length && tag != length && GuestCopyInPreservingErrno(&previousTag, tag, sizeof(previousTag));
        const std::uint64_t guestTag = nativeTag;
        const std::uint64_t guestLength = nativeLength;
        if (tag && !tagWrite.Write(&guestTag)) return FT_Err_Invalid_Argument;
        if (length && !lengthWrite.Write(&guestLength)) {
            if (havePreviousTag) tagWrite.Write(&previousTag);
            return FT_Err_Invalid_Argument;
        }
    }
    return error;
}

int APS5_VABI FT_Load_Sfnt_Table_nid_postfix(GuestFaceRec* face, std::uint64_t tag, std::int64_t offset, unsigned char* buffer, std::uint64_t* length) {
    const GuestFace* owner = FaceOf(face);
    const FT_Face native = owner ? owner->host : nullptr;
    FT_ULong tableSize = 0;
    const auto error = QueryTableLength(native, tag, tableSize);
    if (error != 0) return error;
    std::uint64_t requested = tableSize;
    if (length && !GuestCopyInPreservingErrno(&requested, length, sizeof(requested))) return FT_Err_Invalid_Argument;
    if (length && requested == 0) {
        const std::uint64_t guestTableSize = tableSize;
        if (!GuestCopyOutPreservingErrno(length, &guestTableSize, sizeof(guestTableSize))) return FT_Err_Invalid_Argument;
        return 0;
    }
    FT_ULong fileSize = tableSize;
    if (tag != 0) {
        const auto fileError = QueryTableLength(native, 0, fileSize);
        if (fileError != 0) return fileError;
    }
    FT_ULong nativeTag = static_cast<FT_ULong>(tag);
    FT_Long nativeOffset = 0;
    if constexpr (sizeof(FT_Long) < sizeof(offset)) {
        std::uint64_t absolute = static_cast<std::uint64_t>(offset);
        if (tag != 0) {
            FT_Stream stream = native->stream;
            if (stream->read) throw std::runtime_error("FT_Load_Sfnt_Table: tagged reads through a native stream callback are not implemented on this host");
            const auto position = stream->pos;
            FT_ULong probeLength = 1;
            unsigned char probe = 0;
            const auto probeError = FT_Load_Sfnt_Table(native, nativeTag, 0, &probe, &probeLength);
            const auto afterProbe = stream->pos;
            stream->pos = position;
            if (probeError != 0) return probeError;
            absolute += static_cast<std::uint64_t>(afterProbe - 1);
        }
        if (absolute >= fileSize) return FT_Err_Invalid_Stream_Operation;
        nativeOffset = std::bit_cast<FT_Long>(static_cast<FT_ULong>(absolute));
        nativeTag = 0;
    } else {
        nativeOffset = static_cast<FT_Long>(offset);
    }
    FT_ULong nativeLength = static_cast<FT_ULong>(std::min(requested, static_cast<std::uint64_t>(std::numeric_limits<FT_ULong>::max())));
    const std::size_t writableBytes = static_cast<std::size_t>(std::min<std::uint64_t>(nativeLength, fileSize));
    CheckedWrite bufferWrite;
    if (buffer && !bufferWrite.Open(buffer, writableBytes)) return FT_Err_Invalid_Argument;
    std::vector<unsigned char> staging(buffer ? writableBytes : 0);
    if (buffer && writableBytes > 0 && !GuestCopyInPreservingErrno(staging.data(), buffer, writableBytes)) {
        return FT_Err_Invalid_Argument;
    }
    const auto readError = FT_Load_Sfnt_Table(native, nativeTag, nativeOffset, buffer ? staging.data() : nullptr, &nativeLength);
    if (buffer && writableBytes > 0 && !bufferWrite.Write(staging.data())) {
        return FT_Err_Invalid_Argument;
    }
    if (readError == 0 && requested > std::numeric_limits<FT_ULong>::max()) return FT_Err_Invalid_Stream_Operation;
    return readError;
}

}
