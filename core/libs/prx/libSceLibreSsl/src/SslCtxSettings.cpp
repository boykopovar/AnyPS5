#include "prx/libc/include/Api.hpp"
#include "prx/libSceLibreSsl/include/ObjectTable.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
#include "prx/libc/include/General.hpp"

static_assert(offsetof(LibreSslCtxInternal, alpnClientProtoList) == 416);
static_assert(offsetof(LibreSslCtxInternal, alpnClientProtoListLen) == 424);
static_assert(offsetof(LibreSslCtxInternal, tlsextSupportedgroupsLength) == 448);
static_assert(offsetof(LibreSslCtxInternal, tlsextSupportedgroups) == 456);

namespace {

constexpr std::array<int, 29> CurveNids = {
    721, 722, 723, 724, 725, 726, 727, 728, 729, 730, 731, 732, 733, 734, 708, 709,
    710, 711, 409, 712, 713, 714, 415, 715, 716, 928, 932, 934, 950,
};

struct NistCurve {
    std::string_view name;
    int nid;
};

constexpr std::array<NistCurve, 15> NistCurves = {{
    {"B-163", 723}, {"B-233", 727}, {"B-283", 730}, {"B-409", 732}, {"B-571", 734},
    {"K-163", 721}, {"K-233", 726}, {"K-283", 729}, {"K-409", 731}, {"K-571", 733},
    {"P-192", 409}, {"P-224", 713}, {"P-256", 415}, {"P-384", 715}, {"P-521", 716},
}};

template <typename TObject, typename TField>
TField ReadField(const TObject* object, TField TObject::* field, const char* function) {
    TField value{};
    const auto* const source = reinterpret_cast<const std::byte*>(object) + (reinterpret_cast<const std::byte*>(&(static_cast<const TObject*>(nullptr)->*field)) - static_cast<const std::byte*>(nullptr));
    if (!object || !GuestCopyIn_nid_no_patch(&value, source, sizeof(value))) GuestFault_nid_no_patch(function);
    return value;
}

template <typename TObject, typename TField>
void WriteField(TObject* object, TField TObject::* field, const std::type_identity_t<TField>& value, const char* function) {
    auto* const destination = reinterpret_cast<std::byte*>(object) + (reinterpret_cast<const std::byte*>(&(static_cast<const TObject*>(nullptr)->*field)) - static_cast<const std::byte*>(nullptr));
    if (!object || !GuestCopyOut_nid_no_patch(destination, &value, sizeof(value))) GuestFault_nid_no_patch(function);
}

LibreSslCtxInternal* Internal(LibreSslCtx* ctx, const char* function) {
    auto* const internal = ReadField(ctx, &LibreSslCtx::internal, function);
    if (!internal) GuestFault_nid_no_patch(function);
    return internal;
}

int NistCurveNid(std::string_view name) {
    for (const NistCurve& curve : NistCurves)
        if (curve.name == name) return curve.nid;
    return 0;
}

std::uint16_t CurveId(int nid) {
    for (std::size_t i = 0; i < CurveNids.size(); ++i)
        if (CurveNids[i] == nid) return static_cast<std::uint16_t>(i + 1);
    return 0;
}

constexpr std::size_t GuestChunk = 4096;

struct GuestFree {
    void operator()(unsigned char* block) const {
        free_nid_postfix(block);
    }
};

std::string GuestText(const char* text, const char* function) {
    std::string result;
    char chunk[GuestChunk];
    auto address = reinterpret_cast<std::uintptr_t>(text);
    while (true) {
        const std::size_t step = GuestChunk - address % GuestChunk;
        if (!GuestCopyIn_nid_no_patch(chunk, reinterpret_cast<const void*>(address), step)) GuestFault_nid_no_patch(function);
        if (const void* end = std::memchr(chunk, 0, step)) return result.append(chunk, static_cast<std::size_t>(static_cast<const char*>(end) - chunk));
        result.append(chunk, step);
        address += step;
    }
}

}

extern "C" {

int APS5_VABI SSL_CTX_set_alpn_protos_nid_postfix(LibreSslCtx* ctx, const unsigned char* protos, unsigned int length) {
    LibreSslCtxInternal* const internal = Internal(ctx, __func__);
    if (!protos && length) GuestFault_nid_no_patch(__func__);
    unsigned char head[GuestChunk];
    const std::size_t first = std::min<std::size_t>(length, GuestChunk - reinterpret_cast<std::uintptr_t>(protos) % GuestChunk);
    if (!GuestCopyIn_nid_no_patch(head, protos, first)) GuestFault_nid_no_patch(__func__);
    std::unique_ptr<unsigned char, GuestFree> list(static_cast<unsigned char*>(malloc_nid_postfix(length)));
    if (!list) {
        auto* const old = ReadField(internal, &LibreSslCtxInternal::alpnClientProtoList, __func__);
        WriteField(internal, &LibreSslCtxInternal::alpnClientProtoList, static_cast<unsigned char*>(nullptr), __func__);
        free_nid_postfix(old);
        return 1;
    }
    std::memcpy(list.get(), head, first);
    if (!GuestCopyIn_nid_no_patch(list.get() + first, protos + first, length - first)) GuestFault_nid_no_patch(__func__);
    auto* const old = ReadField(internal, &LibreSslCtxInternal::alpnClientProtoList, __func__);
    WriteField(internal, &LibreSslCtxInternal::alpnClientProtoList, list.get(), __func__);
    WriteField(internal, &LibreSslCtxInternal::alpnClientProtoListLen, static_cast<std::size_t>(length), __func__);
    list.release();
    free_nid_postfix(old);
    return 0;
}

int APS5_VABI SSL_CTX_set1_groups_list_nid_postfix(LibreSslCtx* ctx, const char* list) {
    LibreSslCtxInternal* const internal = Internal(ctx, __func__);
    if (!list) GuestFault_nid_no_patch(__func__);
    std::vector<std::uint16_t> groups;
    std::size_t start = 0;
    try {
        const std::string text = GuestText(list, __func__);
        const std::string_view names = text;
        while (true) {
            const std::size_t end = names.find(':', start);
            const std::string name(names.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start));
            int nid = OBJ_sn2nid_nid_postfix(name.c_str());
            if (!nid) nid = LibreSslAddedObjectLongNameNid_nid_no_patch(name.c_str());
            if (!nid) nid = NistCurveNid(name);
            if (!nid) return 0;
            const std::uint16_t group = CurveId(nid);
            if (!group) return 0;
            groups.push_back(group);
            if (end == std::string_view::npos) break;
            start = end + 1;
        }
    } catch (const std::bad_alloc&) {
        return 0;
    }
    auto* result = static_cast<std::uint16_t*>(malloc_nid_postfix(groups.size() * sizeof(std::uint16_t)));
    if (!result) return 0;
    std::memcpy(result, groups.data(), groups.size() * sizeof(std::uint16_t));
    auto* const old = ReadField(internal, &LibreSslCtxInternal::tlsextSupportedgroups, __func__);
    WriteField(internal, &LibreSslCtxInternal::tlsextSupportedgroups, result, __func__);
    WriteField(internal, &LibreSslCtxInternal::tlsextSupportedgroupsLength, groups.size(), __func__);
    free_nid_postfix(old);
    return 1;
}

int LibreSslSetCtxGroups_nid_no_patch(LibreSslCtx* ctx, const int* groups, std::size_t count) {
    LibreSslCtxInternal* const internal = Internal(ctx, __func__);
    auto* result = static_cast<std::uint16_t*>(calloc_nid_postfix(count, sizeof(std::uint16_t)));
    if (!result) return 0;
    if (count && !groups) {
        free_nid_postfix(result);
        GuestFault_nid_no_patch(__func__);
    }
    for (std::size_t i = 0; i < count; ++i) {
        int nid = 0;
        if (!GuestCopyIn_nid_no_patch(&nid, groups + i, sizeof(nid))) {
            free_nid_postfix(result);
            GuestFault_nid_no_patch(__func__);
        }
        result[i] = CurveId(nid);
        if (!result[i]) {
            free_nid_postfix(result);
            return 0;
        }
    }
    auto* const old = ReadField(internal, &LibreSslCtxInternal::tlsextSupportedgroups, __func__);
    WriteField(internal, &LibreSslCtxInternal::tlsextSupportedgroups, result, __func__);
    WriteField(internal, &LibreSslCtxInternal::tlsextSupportedgroupsLength, count, __func__);
    free_nid_postfix(old);
    return 1;
}

}
