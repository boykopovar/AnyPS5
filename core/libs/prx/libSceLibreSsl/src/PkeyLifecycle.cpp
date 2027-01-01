#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>
#include <stdexcept>
#include <string>
#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libSceLibreSsl/include/Ec.hpp"
#include "prx/libSceLibreSsl/include/Error.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "PkeyEc.hpp"

namespace {
struct Pkey {
    int type;
    int saveType;
    int references;
    const void* ameth;
    void* engine;
    void* key;
    int saveParameters;
    void* attributes;
};
static_assert(sizeof(int) == 4 && sizeof(void*) == 8, "layout assumes LP64");
static_assert(sizeof(Pkey) == 56);
static_assert(offsetof(Pkey, type) == 0);
static_assert(offsetof(Pkey, saveType) == 4);
static_assert(offsetof(Pkey, references) == 8);
static_assert(offsetof(Pkey, ameth) == 16);
static_assert(offsetof(Pkey, engine) == 24);
static_assert(offsetof(Pkey, key) == 32);
static_assert(offsetof(Pkey, saveParameters) == 40);
static_assert(offsetof(Pkey, attributes) == 48);

constexpr int PkeyRsa = 6;
constexpr int PkeyEc = 408;
constexpr int LibraryEvp = 6;
constexpr int FunctionUnknown = 0xfff;
constexpr int ReasonDifferentKeyTypes = 101;
constexpr int ReasonMallocFailure = 65;
constexpr int ReasonMissingParameters = 103;
constexpr int ReasonExpectingAnRsaKey = 127;
constexpr int ReasonExpectingAnEcKey = 142;

const int RsaMethod = PkeyRsa;

bool IsLocalEcKey(const Pkey& pkey) {
    return pkey.type == PkeyEc && !pkey.ameth;
}

struct Asn1Method {
    int pkeyId;
    int pkeyBaseId;
    std::uint64_t pkeyFlags;
    char* pemString;
    char* info;
    void* publicDecode;
    void* publicEncode;
    void* publicCompare;
    void* publicPrint;
    void* privateDecode;
    void* privateEncode;
    void* privatePrint;
    void* pkeySize;
    void* pkeyBits;
    void* parameterDecode;
    void* parameterEncode;
    int (APS5_VABI* parameterMissing)(const void* pkey);
    int (APS5_VABI* parameterCopy)(void* to, const void* from);
};
static_assert(offsetof(Asn1Method, parameterMissing) == 120 && offsetof(Asn1Method, parameterCopy) == 128);

Asn1Method ReadAsn1Method(const void* method, const char* function) {
    Asn1Method copy{};
    const int savedErrno = errno;
    const bool read = GuestCopyIn_nid_no_patch(&copy, method, sizeof(copy));
    errno = savedErrno;
    if (!read) throw std::invalid_argument(std::string(function) + ": unreadable algorithm method");
    return copy;
}

void FreeKey(Pkey& pkey, Pkey* guestPkey = nullptr) {
    if (pkey.engine) NotImplemented_nid_no_patch("EVP_PKEY_free_it of a key with an ENGINE");
    if (pkey.ameth == &RsaMethod || (pkey.type == PkeyRsa && !pkey.ameth)) {
        auto* rsa = static_cast<LibreSslRsa*>(pkey.key);
        pkey.key = nullptr;
        if (guestPkey && !GuestCopyOut_nid_no_patch(reinterpret_cast<std::byte*>(guestPkey) + offsetof(Pkey, key), &pkey.key, sizeof(pkey.key)))
            GuestFault_nid_no_patch("EVP_PKEY_set1_RSA_nid_postfix");
        if (rsa) RSA_free_nid_postfix(rsa);
    } else if (IsLocalEcKey(pkey)) {
        auto* ec = static_cast<EcKey*>(pkey.key);
        pkey.key = nullptr;
        if (guestPkey && !GuestCopyOut_nid_no_patch(reinterpret_cast<std::byte*>(guestPkey) + offsetof(Pkey, key), &pkey.key, sizeof(pkey.key)))
            GuestFault_nid_no_patch("EVP_PKEY_set1_RSA_nid_postfix");
        if (ec) EC_KEY_free_nid_postfix(ec);
    } else if (pkey.ameth) {
        NotImplemented_nid_no_patch("EVP_PKEY_free_it of a key with an unknown algorithm method");
    }
}

}

namespace LibreSsl {

bool PkeyAssignEcKey_nid_no_patch(void* value, EcKey* key) {
    if (!value) throw std::invalid_argument(std::string(__func__) + ": null key");
    auto& pkey = *static_cast<Pkey*>(value);
    if (key && pkey.key == key && std::atomic_ref<std::int32_t>(key->references).load() == 1)
        throw std::invalid_argument(std::string(__func__) + ": the key holds the only reference to this EC_KEY object");
    if (pkey.key) FreeKey(pkey);
    if (pkey.engine) NotImplemented_nid_no_patch("EVP_PKEY_assign_EC_KEY of a key with an ENGINE");
    if (pkey.ameth && pkey.ameth != &RsaMethod)
        NotImplemented_nid_no_patch("EVP_PKEY_assign_EC_KEY of a key with an unknown algorithm method");
    pkey.ameth = nullptr;
    pkey.type = PkeyEc;
    pkey.saveType = PkeyEc;
    pkey.key = key;
    return key != nullptr;
}

}

extern "C" {

void* APS5_VABI EVP_PKEY_new_nid_postfix(void) {
    const auto freeKey = [](Pkey* key) { free_nid_postfix(key); };
    std::unique_ptr<Pkey, decltype(freeKey)> pkey(static_cast<Pkey*>(malloc_nid_postfix(sizeof(Pkey))), freeKey);
    if (!pkey) {
        LibreSslPutError_nid_no_patch(LibraryEvp, FunctionUnknown, ReasonMallocFailure);
        return nullptr;
    }
    Pkey initial{};
    std::memset(&initial, 0, sizeof(initial));
    initial.references = 1;
    initial.saveParameters = 1;
    if (!GuestCopyOut_nid_no_patch(pkey.get(), &initial, sizeof(initial)))
        throw std::invalid_argument(std::string(__func__) + ": unwritable key");
    return pkey.release();
}

void APS5_VABI EVP_PKEY_free_nid_postfix(void* value) {
    if (!value) return;
    auto* pkey = static_cast<Pkey*>(value);
    auto references = std::atomic_ref<int>(pkey->references);
    if (references.fetch_sub(1, std::memory_order_acq_rel) - 1 > 0) return;
    const bool knownMethod = pkey->ameth == &RsaMethod || IsLocalEcKey(*pkey) ||
        (pkey->ameth == nullptr && ((pkey->type == 0 && !pkey->key) || pkey->type == PkeyRsa));
    if (!knownMethod || pkey->engine || pkey->attributes) {
        references.fetch_add(1, std::memory_order_relaxed);
        NotImplemented_nid_no_patch("EVP_PKEY_free of a key that holds non-RSA/EC algorithm data, an engine or attributes");
    }
    FreeKey(*pkey);
    free_nid_postfix(pkey);
}

int APS5_VABI EVP_PKEY_set1_RSA_nid_postfix(void* value, LibreSslRsa* key) {
    if (!value) throw std::invalid_argument(std::string(__func__) + ": null key");
    Pkey pkey{};
    if (!GuestCopyIn_nid_no_patch(&pkey, value, sizeof(pkey))) GuestFault_nid_no_patch(__func__);
    if (key && pkey.key == key) {
        int keyReferences = 0;
        if (!GuestCopyIn_nid_no_patch(&keyReferences, reinterpret_cast<const std::byte*>(key) + offsetof(LibreSslRsa, references), sizeof(keyReferences))) GuestFault_nid_no_patch(__func__);
        if (keyReferences == 1)
            throw std::invalid_argument(std::string(__func__) + ": the key holds the only reference to this RSA object");
    }
    if (!GuestWritable_nid_no_patch(value, sizeof(pkey))) GuestFault_nid_no_patch(__func__);
    if (pkey.key) FreeKey(pkey, static_cast<Pkey*>(value));
    auto* const base = static_cast<std::byte*>(value);
    if (pkey.saveType != PkeyRsa || !pkey.ameth) {
        if (pkey.engine) NotImplemented_nid_no_patch("EVP_PKEY_set1_RSA of a key with an ENGINE");
        pkey.ameth = &RsaMethod;
        pkey.type = PkeyRsa;
        pkey.saveType = PkeyRsa;
        if (!GuestCopyOut_nid_no_patch(base + offsetof(Pkey, ameth), &pkey.ameth, sizeof(pkey.ameth))
            || !GuestCopyOut_nid_no_patch(base + offsetof(Pkey, type), &pkey.type, sizeof(pkey.type))
            || !GuestCopyOut_nid_no_patch(base + offsetof(Pkey, saveType), &pkey.saveType, sizeof(pkey.saveType)))
            GuestFault_nid_no_patch(__func__);
    }
    pkey.key = key;
    if (!GuestCopyOut_nid_no_patch(base + offsetof(Pkey, key), &pkey.key, sizeof(pkey.key))) GuestFault_nid_no_patch(__func__);
    if (!key) return 0;
    std::atomic_ref<int>(key->references).fetch_add(1);
    return 1;
}

LibreSslRsa* APS5_VABI EVP_PKEY_get1_RSA_nid_postfix(void* value) {
    if (!value) throw std::invalid_argument(std::string(__func__) + ": null key");
    Pkey pkey{};
    if (!GuestCopyIn_nid_no_patch(&pkey, value, sizeof(pkey))) GuestFault_nid_no_patch(__func__);
    if (pkey.type != PkeyRsa) {
        LibreSslPutError_nid_no_patch(LibraryEvp, FunctionUnknown, ReasonExpectingAnRsaKey);
        return nullptr;
    }
    auto* rsa = static_cast<LibreSslRsa*>(pkey.key);
    if (!rsa) throw std::invalid_argument(std::string(__func__) + ": RSA key without an RSA object");
    std::atomic_ref<int>(rsa->references).fetch_add(1);
    return rsa;
}

EcKey* APS5_VABI EVP_PKEY_get1_EC_KEY_nid_postfix(void* value) {
    if (!value) throw std::invalid_argument(std::string(__func__) + ": null key");
    Pkey pkey{};
    if (!GuestCopyIn_nid_no_patch(&pkey, value, sizeof(pkey))) GuestFault_nid_no_patch(__func__);
    if (pkey.type != PkeyEc) {
        LibreSslPutError_nid_no_patch(LibraryEvp, FunctionUnknown, ReasonExpectingAnEcKey);
        return nullptr;
    }
    auto* ec = static_cast<EcKey*>(pkey.key);
    if (!ec) throw std::invalid_argument(std::string(__func__) + ": EC key without an EC_KEY object");
    std::atomic_ref<std::int32_t>(ec->references).fetch_add(1);
    return ec;
}

int APS5_VABI EVP_PKEY_copy_parameters_nid_postfix(void* to, const void* from) {
    if (!to || !from) throw std::invalid_argument(std::string(__func__) + ": null key");
    Pkey target{};
    Pkey source{};
    if (!GuestCopyIn_nid_no_patch(&target, to, sizeof(target))) GuestFault_nid_no_patch(__func__);
    if (!GuestCopyIn_nid_no_patch(&source, from, sizeof(source))) GuestFault_nid_no_patch(__func__);
    if (target.type != source.type) {
        LibreSslPutError_nid_no_patch(LibraryEvp, FunctionUnknown, ReasonDifferentKeyTypes);
        return 0;
    }
    if (IsLocalEcKey(source)) NotImplemented_nid_no_patch("EVP_PKEY_copy_parameters of an EC key");
    if (!source.ameth || source.ameth == &RsaMethod) return 0;
    const Asn1Method method = ReadAsn1Method(source.ameth, __func__);
    if (method.parameterMissing && method.parameterMissing(from)) {
        LibreSslPutError_nid_no_patch(LibraryEvp, FunctionUnknown, ReasonMissingParameters);
        return 0;
    }
    return method.parameterCopy ? method.parameterCopy(to, from) : 0;
}

}
