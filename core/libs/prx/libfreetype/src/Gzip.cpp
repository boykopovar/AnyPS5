#include "prx/libfreetype/include/Gzip.hpp"
#include "prx/libc/include/General.hpp"
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_GZIP_H
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <stdexcept>
#include <vector>

namespace {

struct GuestMemoryContext {
    FreeType::GuestMemoryRec* guest;
    std::vector<bool> allocated;
    bool fault = false;
};

struct ReplayContext {
    const std::vector<bool>* allocated;
    std::size_t next;
};

GuestMemoryContext* ContextOf(FT_Memory memory) {
    return static_cast<GuestMemoryContext*>(memory->user);
}

template <typename TCallback>
TCallback ReadCallback(FreeType::GuestMemoryRec* guest, TCallback FreeType::GuestMemoryRec::*field) {
    TCallback callback = nullptr;
    if (!GuestCopyIn_nid_no_patch(&callback, &(guest->*field), sizeof(callback))) return nullptr;
    return callback;
}

void* Allocate(FT_Memory memory, long size) {
    auto* context = ContextOf(memory);
    const auto alloc = context->fault ? nullptr : ReadCallback(context->guest, &FreeType::GuestMemoryRec::alloc);
    if (!alloc) {
        context->fault = true;
        context->allocated.push_back(false);
        return nullptr;
    }
    void* block = alloc(context->guest, size);
    context->allocated.push_back(block != nullptr);
    return block;
}

void Release(FT_Memory memory, void* block) {
    auto* context = ContextOf(memory);
    if (context->fault) return;
    const auto release = ReadCallback(context->guest, &FreeType::GuestMemoryRec::free);
    if (!release) {
        context->fault = true;
        return;
    }
    release(context->guest, block);
}

void* Reallocate(FT_Memory memory, long current, long size, void* block) {
    auto* context = ContextOf(memory);
    if (context->fault) return nullptr;
    const auto realloc = ReadCallback(context->guest, &FreeType::GuestMemoryRec::realloc);
    if (!realloc) {
        context->fault = true;
        return nullptr;
    }
    return realloc(context->guest, current, size, block);
}

void* ReplayAllocate(FT_Memory memory, long size) {
    auto* replay = static_cast<ReplayContext*>(memory->user);
    const std::size_t index = replay->next++;
    if (index < replay->allocated->size() && !(*replay->allocated)[index]) return nullptr;
    return std::malloc(static_cast<std::size_t>(size));
}

void HostRelease(FT_Memory, void* block) {
    std::free(block);
}

void* HostReallocate(FT_Memory, long, long size, void* block) {
    return std::realloc(block, static_cast<std::size_t>(size));
}

std::size_t BytesProduced(const std::vector<std::uint8_t>& produced, FT_Error error, const std::vector<bool>& allocated, FT_ULong capacity,
                          const FT_Byte* input, FT_ULong inputLength) {
    std::vector<std::uint8_t> repeated(produced.size(), 0xff);
    ReplayContext replay{&allocated, 0};
    FT_MemoryRec_ host{&replay, ReplayAllocate, HostRelease, HostReallocate};
    FT_ULong length = capacity;
    if (FT_Gzip_Uncompress(&host, repeated.data(), &length, input, inputLength) != error)
        throw std::logic_error("FT_Gzip_Uncompress: the replayed decompression ended differently");
    return static_cast<std::size_t>(std::mismatch(produced.begin(), produced.end(), repeated.begin()).first - produced.begin());
}

void CopyGuestInBytes(const void* guestAddress, void* hostBuffer, std::size_t bytes, const char* caller) {
    if (!GuestCopyIn_nid_no_patch(hostBuffer, guestAddress, bytes)) NotImplemented_nid_no_patch(caller);
}

void CopyGuestOutBytes(void* guestAddress, const void* hostBuffer, std::size_t bytes, const char* caller) {
    if (!GuestCopyOut_nid_no_patch(guestAddress, hostBuffer, bytes)) GuestFault_nid_no_patch(caller);
}

}

extern "C" {

std::int32_t APS5_VABI FT_Gzip_Uncompress_nid_postfix(FreeType::GuestMemoryRec* memory, std::uint8_t* output, std::uint64_t* outputLength, const std::uint8_t* input, std::uint64_t inputLength) {
    if (!memory || !outputLength || !output) return FT_Err_Invalid_Argument;
    std::uint64_t requestedLength = 0;
    if (!GuestCopyIn_nid_no_patch(&requestedLength, outputLength, sizeof(requestedLength))) GuestFault_nid_no_patch(__func__);
    if (requestedLength > std::numeric_limits<FT_ULong>::max() || inputLength > std::numeric_limits<FT_ULong>::max()) return FT_Err_Invalid_Argument;
    if (!ReadCallback(memory, &FreeType::GuestMemoryRec::alloc)) GuestFault_nid_no_patch(__func__);
    std::vector<std::uint8_t> hostInput;
    if (input && inputLength > 0) {
        hostInput.resize(static_cast<std::size_t>(inputLength));
        CopyGuestInBytes(input, hostInput.data(), hostInput.size(), __func__);
    }
    const FT_Byte* nativeInput = input ? hostInput.data() : nullptr;
    std::vector<std::uint8_t> hostOutput(requestedLength ? static_cast<std::size_t>(requestedLength) : 1);
    GuestMemoryContext context{memory, {}};
    FT_MemoryRec_ host{&context, Allocate, Release, Reallocate};
    FT_ULong length = static_cast<FT_ULong>(requestedLength);
    const FT_Error error = FT_Gzip_Uncompress(&host, hostOutput.data(), &length, nativeInput, static_cast<FT_ULong>(inputLength));
    if (error == FT_Err_Array_Too_Large || error == FT_Err_Invalid_Table || error == FT_Err_Out_Of_Memory) {
        const std::size_t produced = BytesProduced(hostOutput, error, context.allocated, static_cast<FT_ULong>(requestedLength), nativeInput,
                                                   static_cast<FT_ULong>(inputLength));
        if (produced > 0) CopyGuestOutBytes(output, hostOutput.data(), produced, __func__);
    }
    if (error == FT_Err_Ok && input) {
        const std::uint64_t writtenLength = length;
        CopyGuestOutBytes(output, hostOutput.data(), static_cast<std::size_t>(writtenLength), __func__);
        CopyGuestOutBytes(outputLength, &writtenLength, sizeof(writtenLength), __func__);
    }
    if (context.fault) GuestFault_nid_no_patch(__func__);
    return error;
}

}
