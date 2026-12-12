#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libSceLibreSsl/include/Error.hpp"
#include "prx/libSceLibreSsl/include/Evp.hpp"
#include "prx/libSceLibreSsl/include/PkeyContext.hpp"
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

namespace {

struct PkeyHeader {
    std::int32_t type;
    std::int32_t saveType;
    std::int32_t references;
    const void* method;
};
static_assert(offsetof(PkeyHeader, references) == 8);
static_assert(offsetof(PkeyHeader, method) == 16);

constexpr int EvpLibrary = 6;
constexpr int AnyFunction = 0xfff;
constexpr int MallocFailure = 65;
constexpr int CommandNotSupported = 147;
constexpr int InvalidOperation = 148;
constexpr int NoOperationSet = 149;
constexpr int OperationNotSupported = 150;
constexpr int OperationNotInitialized = 151;
constexpr int NoDefaultDigest = 158;

constexpr std::int32_t PkeyRsa = 6;
constexpr std::int32_t PkeyRsa2 = 19;
constexpr std::int32_t NidSha1 = 64;
constexpr std::int32_t NidSha1WithRsaEncryption = 65;
constexpr std::uint64_t FlagMethodSignature = 0x4;
constexpr std::uint64_t FlagDigestAlgorithmIdAbsent = 0x8;
constexpr int AutoArgLength = 2;
constexpr std::size_t MaxDigestSize = 64;
constexpr std::ptrdiff_t PointerSize = 8;
constexpr int DefaultKeyBits = 2048;
constexpr int LongestSalt = -2;

constexpr int PaddingPkcs1 = 1;
constexpr int PaddingSslV23 = 2;
constexpr int PaddingNone = 3;
constexpr int PaddingOaep = 4;
constexpr int PaddingX931 = 5;
constexpr int PaddingPss = 6;

constexpr int OperationUndefined = 0;
constexpr int OperationSign = 1 << 3;
constexpr int OperationVerify = 1 << 4;
constexpr int OperationVerifyRecover = 1 << 5;
constexpr int OperationSignContext = 1 << 6;
constexpr int OperationVerifyContext = 1 << 7;
constexpr int OperationTypeSign = OperationSign | OperationVerify | OperationVerifyRecover | OperationSignContext | OperationVerifyContext;

constexpr int ControlMd = 1;
constexpr int ControlDigestInit = 7;
constexpr int ControlPadding = 0x1001;
constexpr int ControlPssSaltLen = 0x1002;
constexpr int ControlGetPadding = 0x1006;
constexpr int ControlGetPssSaltLen = 0x1007;

int APS5_VABI EvpSha1Init(EvpMdContext* context) {
    return SHA1_Init_nid_postfix(static_cast<Sha1Context*>(context->mdData));
}

int APS5_VABI EvpSha1Update(EvpMdContext* context, const void* data, std::size_t length) {
    return SHA1_Update_nid_postfix(static_cast<Sha1Context*>(context->mdData), data, length);
}

int APS5_VABI EvpSha1Final(EvpMdContext* context, unsigned char* digest) {
    return SHA1_Final_nid_postfix(digest, static_cast<Sha1Context*>(context->mdData));
}

constexpr EvpMd Sha1 {
    NidSha1, NidSha1WithRsaEncryption, 20, FlagMethodSignature | FlagDigestAlgorithmIdAbsent, EvpSha1Init, EvpSha1Update, EvpSha1Final,
    nullptr, nullptr, nullptr, nullptr, {PkeyRsa, PkeyRsa2, 0, 0, 0}, 64, static_cast<std::int32_t>(PointerSize + sizeof(Sha1Context)), nullptr,
};

static_assert(sizeof(Sha1Context) == 96);
static_assert(offsetof(EvpMd, contextSize) == 104);

void QueueEvp(int reason) {
    LibreSslPutError_nid_no_patch(EvpLibrary, AnyFunction, reason, __FILE__, __LINE__);
}

int APS5_VABI RsaContextInit(PkeyContext* context);
void APS5_VABI RsaContextCleanup(PkeyContext* context);

int APS5_VABI UnavailableSign(PkeyContext*, unsigned char* signature, std::size_t* signatureLength, const unsigned char*, std::size_t) {
    NotImplemented_nid_no_patch("EVP_PKEY_sign with a key context this library created");
    return -2;
}

int APS5_VABI UnavailableVerifyRecover(PkeyContext*, unsigned char* output, std::size_t* outputLength, const unsigned char*, std::size_t) {
    NotImplemented_nid_no_patch("EVP_PKEY_verify_recover with a key context this library created");
    return -2;
}

int APS5_VABI UnavailableEncrypt(PkeyContext*, unsigned char* output, std::size_t* outputLength, const unsigned char*, std::size_t) {
    NotImplemented_nid_no_patch("EVP_PKEY_encrypt with a key context this library created");
    return -2;
}

int APS5_VABI UnavailableDecrypt(PkeyContext*, unsigned char* output, std::size_t* outputLength, const unsigned char*, std::size_t) {
    NotImplemented_nid_no_patch("EVP_PKEY_decrypt with a key context this library created");
    return -2;
}

int APS5_VABI UnavailableKeyGeneration(PkeyContext*, void*) {
    NotImplemented_nid_no_patch("EVP_PKEY_keygen with a key context this library created");
    return -2;
}

int APS5_VABI UnavailableControlString(PkeyContext*, const char*, const char*) {
    NotImplemented_nid_no_patch("EVP_PKEY_CTX_ctrl_str with a key context this library created");
    return -2;
}

RsaPkeyContext& RequireRsaContextData(PkeyContext& context, const char* function) {
    if (!context.data) throw std::invalid_argument(std::string(function) + ": an RSA key context without its method data");
    const int savedErrno = errno;
    const bool ok = GuestReadable_nid_no_patch(context.data, sizeof(RsaPkeyContext));
    errno = savedErrno;
    if (!ok) throw std::invalid_argument(std::string(function) + ": unreadable RSA key context data");
    return *static_cast<RsaPkeyContext*>(context.data);
}

const RsaPkeyContext& RequireRsaContextData(const PkeyContext& context, const char* function) {
    return RequireRsaContextData(const_cast<PkeyContext&>(context), function);
}

bool IsBuiltInDigest(const EvpMd* digest) {
    return digest == &Sha1 || digest == EVP_md5_nid_postfix() || digest == EVP_sha256_nid_postfix() ||
        digest == EVP_sha384_nid_postfix() || digest == EVP_sha512_nid_postfix();
}

struct RsaDigestSnapshot {
    const EvpMd* source = nullptr;
    std::shared_ptr<const EvpMd> active;
    std::vector<std::shared_ptr<const EvpMd>> retained;
};

std::mutex gRsaDigestSnapshotsMutex;
std::unordered_map<const RsaPkeyContext*, RsaDigestSnapshot> gRsaDigestSnapshots;

std::shared_ptr<const EvpMd> GetActiveRsaDigestSnapshot(const RsaPkeyContext* data) {
    const std::lock_guard<std::mutex> lock(gRsaDigestSnapshotsMutex);
    const auto it = gRsaDigestSnapshots.find(data);
    if (it == gRsaDigestSnapshots.end()) return {};
    return it->second.active;
}

std::shared_ptr<const EvpMd> FindRsaDigestSnapshot(const RsaPkeyContext* data, const EvpMd* pointer) {
    if (!pointer) return {};
    const std::lock_guard<std::mutex> lock(gRsaDigestSnapshotsMutex);
    const auto it = gRsaDigestSnapshots.find(data);
    if (it == gRsaDigestSnapshots.end()) return {};
    if (it->second.active && it->second.active.get() == pointer) return it->second.active;
    for (const auto& entry : it->second.retained) {
        if (entry && entry.get() == pointer) return entry;
    }
    return {};
}

void RetainRsaDigestSnapshot(const RsaPkeyContext* data, std::shared_ptr<const EvpMd> snapshot) {
    if (!snapshot) return;
    const std::lock_guard<std::mutex> lock(gRsaDigestSnapshotsMutex);
    auto& entry = gRsaDigestSnapshots[data];
    if (entry.active && entry.active.get() == snapshot.get()) return;
    for (const auto& existing : entry.retained) {
        if (existing && existing.get() == snapshot.get()) return;
    }
    entry.retained.push_back(std::move(snapshot));
}

void ClearActiveRsaDigestSnapshot(const RsaPkeyContext* data, bool retainOld) {
    const std::lock_guard<std::mutex> lock(gRsaDigestSnapshotsMutex);
    const auto it = gRsaDigestSnapshots.find(data);
    if (it == gRsaDigestSnapshots.end()) return;
    if (retainOld && it->second.active) {
        auto old = std::move(it->second.active);
        bool present = false;
        for (const auto& existing : it->second.retained) {
            if (existing && existing.get() == old.get()) {
                present = true;
                break;
            }
        }
        if (!present) it->second.retained.push_back(std::move(old));
    }
    it->second.source = nullptr;
    it->second.active.reset();
    if (it->second.retained.empty()) gRsaDigestSnapshots.erase(it);
}

void StoreRsaDigestSnapshot(const RsaPkeyContext* data, const EvpMd* source, std::shared_ptr<const EvpMd> snapshot) {
    const std::lock_guard<std::mutex> lock(gRsaDigestSnapshotsMutex);
    if (!source || !snapshot) {
        const auto it = gRsaDigestSnapshots.find(data);
        if (it != gRsaDigestSnapshots.end()) {
            it->second.source = nullptr;
            it->second.active.reset();
            if (it->second.retained.empty()) gRsaDigestSnapshots.erase(it);
        }
        return;
    }
    auto& entry = gRsaDigestSnapshots[data];
    entry.source = source;
    entry.active = std::move(snapshot);
}

void CopyRsaDigestSnapshot(const RsaPkeyContext* target, const RsaPkeyContext* source) {
    const std::lock_guard<std::mutex> lock(gRsaDigestSnapshotsMutex);
    const auto it = gRsaDigestSnapshots.find(source);
    if (it == gRsaDigestSnapshots.end()) {
        gRsaDigestSnapshots.erase(target);
        return;
    }
    gRsaDigestSnapshots[target] = it->second;
}

void EraseRsaDigestSnapshot(const RsaPkeyContext* data) {
    const std::lock_guard<std::mutex> lock(gRsaDigestSnapshotsMutex);
    gRsaDigestSnapshots.erase(data);
}

void CopyIn(void* destination, const void* source, std::size_t bytes, const std::string& message);

std::optional<EvpMd> ResolveRsaDigest(const RsaPkeyContext& data, const char* function) {
    if (!data.digest) return std::nullopt;
    if (IsBuiltInDigest(data.digest)) return *data.digest;
    {
        const std::lock_guard<std::mutex> lock(gRsaDigestSnapshotsMutex);
        const auto it = gRsaDigestSnapshots.find(&data);
        if (it != gRsaDigestSnapshots.end() && it->second.source == data.digest && it->second.active) return *it->second.active;
    }
    EvpMd digest {};
    CopyIn(&digest, data.digest, sizeof(digest), std::string(function) + ": unreadable digest");
    return digest;
}

int APS5_VABI RsaContextCopy(PkeyContext* target, PkeyContext* source) {
    if (!RsaContextInit(target)) return 0;
    const auto& from = RequireRsaContextData(*source, "pkey_rsa_copy");
    auto& to = RequireRsaContextData(*target, "pkey_rsa_copy");
    if (from.publicExponent) NotImplemented_nid_no_patch("pkey_rsa_copy of a key context with a keygen public exponent");
    to.bits = from.bits;
    to.padding = from.padding;
    to.digest = from.digest;
    to.maskDigest = from.maskDigest;
    to.saltLength = from.saltLength;
    CopyRsaDigestSnapshot(&to, &from);
    return 1;
}

LibreSslRsa* KeyOf(const PkeyContext& context, const char* function) {
    if (!context.key) throw std::invalid_argument(std::string(function) + ": a key context without a key");
    return EVP_PKEY_get1_RSA_nid_postfix(context.key);
}

int SetupTemporaryBuffer(RsaPkeyContext& data, const LibreSslRsa& rsa, const char* function) {
    if (data.buffer) return 1;
    const int size = RSA_size_nid_postfix(const_cast<LibreSslRsa*>(&rsa));
    if (size <= 0) throw std::invalid_argument(std::string(function) + ": an RSA key with a non-positive size");
    data.buffer = static_cast<unsigned char*>(malloc_nid_postfix(static_cast<std::size_t>(size)));
    return data.buffer ? 1 : 0;
}

void CopyGuestBytes(const unsigned char* source, std::size_t bytes, std::vector<unsigned char>& destination, const std::string& message);

int APS5_VABI RsaVerify(PkeyContext* context, const unsigned char* signature, std::size_t signatureLength, const unsigned char* data, std::size_t dataLength) {
    auto& method = RequireRsaContextData(*context, "pkey_rsa_verify");
    struct RsaGuard {
        LibreSslRsa* value;
        ~RsaGuard() {
            if (value) RSA_free_nid_postfix(value);
        }
    } rsaGuard {KeyOf(*context, "pkey_rsa_verify")};
    auto* rsa = rsaGuard.value;
    const int modulusSize = RSA_size_nid_postfix(rsa);
    const auto digest = ResolveRsaDigest(method, "pkey_rsa_verify");
    if (digest) {
        if (method.padding == PaddingPkcs1) {
            if (signatureLength > static_cast<std::size_t>(std::numeric_limits<unsigned int>::max())) {
                return RSA_verify_nid_postfix(digest->type, data, static_cast<unsigned int>(dataLength), nullptr, 0, rsa);
            }
            std::vector<unsigned char> signatureCopy;
            const unsigned char* verifySignature = signature;
            if (modulusSize > 0 && signatureLength == static_cast<std::size_t>(modulusSize)) {
                CopyGuestBytes(signature, signatureLength, signatureCopy, "EVP_DigestVerifyFinal: unreadable signature");
                verifySignature = signatureCopy.data();
            }
            return RSA_verify_nid_postfix(digest->type, data, static_cast<unsigned int>(dataLength), verifySignature,
                static_cast<unsigned int>(signatureLength), rsa);
        }
        if (method.padding == PaddingPss) {
            const int digestSize = EVP_MD_size_nid_postfix(&*digest);
            if (digestSize < 0 || dataLength != static_cast<std::size_t>(digestSize) || !SetupTemporaryBuffer(method, *rsa, "pkey_rsa_verify")) return -1;
            if (signatureLength > static_cast<std::size_t>(std::numeric_limits<int>::max())) return 0;
            std::vector<unsigned char> signatureCopy;
            const unsigned char* decryptSignature = signature;
            if (modulusSize > 0 && signatureLength > 0 && signatureLength <= static_cast<std::size_t>(modulusSize)) {
                CopyGuestBytes(signature, signatureLength, signatureCopy, "EVP_DigestVerifyFinal: unreadable signature");
                decryptSignature = signatureCopy.data();
            }
            const int recovered = RSA_public_decrypt_nid_postfix(static_cast<int>(signatureLength), decryptSignature, method.buffer, rsa, PaddingNone);
            return recovered <= 0 ? 0 : RSA_verify_PKCS1_PSS_nid_postfix(rsa, data, &*digest, method.buffer, method.saltLength);
        }
        if (method.padding != PaddingX931) return -1;
        NotImplemented_nid_no_patch("EVP_DigestVerifyFinal with RSA X9.31 padding");
    }
    if (!SetupTemporaryBuffer(method, *rsa, "pkey_rsa_verify")) return -1;
    if (signatureLength > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        return RSA_public_decrypt_nid_postfix(0, nullptr, method.buffer, rsa, method.padding) > 0 ? 0 : 0;
    }
    std::vector<unsigned char> signatureCopy;
    const unsigned char* decryptSignature = signature;
    if (modulusSize > 0 && signatureLength > 0 && signatureLength <= static_cast<std::size_t>(modulusSize)) {
        CopyGuestBytes(signature, signatureLength, signatureCopy, "EVP_DigestVerifyFinal: unreadable signature");
        decryptSignature = signatureCopy.data();
    }
    const int length = RSA_public_decrypt_nid_postfix(static_cast<int>(signatureLength), decryptSignature, method.buffer, rsa, method.padding);
    if (length == 0) return 0;
    const bool same = static_cast<std::size_t>(length) == dataLength && std::memcmp(method.buffer, data, static_cast<std::size_t>(length)) == 0;
    return same ? 1 : 0;
}

bool CheckPaddingDigest(const EvpMd* digest, int padding) {
    if (!digest) return true;
    if (padding != PaddingPkcs1 && padding != PaddingPss) NotImplemented_nid_no_patch("pkey_rsa_ctrl with a padding mode other than PKCS#1 v1.5 or PSS");
    return true;
}

int APS5_VABI RsaControl(PkeyContext* context, int command, int argument, void* pointer) {
    auto& data = RequireRsaContextData(*context, "pkey_rsa_ctrl");
    switch (command) {
    case ControlMd: {
        const auto* digestPointer = static_cast<const EvpMd*>(pointer);
        if (!digestPointer) {
            data.digest = nullptr;
            ClearActiveRsaDigestSnapshot(&data, true);
            return 1;
        }
        if (IsBuiltInDigest(digestPointer)) {
            if (!CheckPaddingDigest(digestPointer, data.padding)) return 0;
            data.digest = digestPointer;
            ClearActiveRsaDigestSnapshot(&data, true);
            return 1;
        }
        auto snapshot = FindRsaDigestSnapshot(&data, digestPointer);
        if (!snapshot) {
            EvpMd digestSnapshot {};
            CopyIn(&digestSnapshot, digestPointer, sizeof(digestSnapshot), "pkey_rsa_ctrl: unreadable digest");
            if (!CheckPaddingDigest(&digestSnapshot, data.padding)) return 0;
            snapshot = std::make_shared<const EvpMd>(digestSnapshot);
        } else if (!CheckPaddingDigest(snapshot.get(), data.padding)) {
            return 0;
        }
        const EvpMd* storedDigest = snapshot.get();
        data.digest = storedDigest;
        StoreRsaDigestSnapshot(&data, storedDigest, std::move(snapshot));
        return 1;
    }
    case ControlDigestInit:
        return 1;
    case ControlPadding:
        if (argument != PaddingPkcs1 && argument != PaddingPss) return -2;
        data.padding = argument;
        return 1;
    case ControlGetPadding:
        *static_cast<int*>(pointer) = data.padding;
        return 1;
    case ControlPssSaltLen:
        if (data.padding != PaddingPss || argument < LongestSalt) return -2;
        data.saltLength = argument;
        return 1;
    case ControlGetPssSaltLen:
        if (data.padding != PaddingPss) return -2;
        *static_cast<int*>(pointer) = data.saltLength;
        return 1;
    default:
        return -2;
    }
}

int APS5_VABI RsaContextInit(PkeyContext* context) {
    auto* data = static_cast<RsaPkeyContext*>(malloc_nid_postfix(sizeof(RsaPkeyContext)));
    if (!data) return 0;
    std::memset(data, 0, sizeof(*data));
    data->bits = DefaultKeyBits;
    data->padding = PaddingPkcs1;
    data->saltLength = LongestSalt;
    EraseRsaDigestSnapshot(data);
    context->data = data;
    context->generationInformation = data->generationInformation;
    context->generationInformationCount = 2;
    return 1;
}

void APS5_VABI RsaContextCleanup(PkeyContext* context) {
    auto* data = static_cast<RsaPkeyContext*>(context->data);
    if (!data) return;
    if (data->publicExponent) NotImplemented_nid_no_patch("pkey_rsa_cleanup of a key context with a keygen public exponent");
    EraseRsaDigestSnapshot(data);
    free_nid_postfix(data->buffer);
    free_nid_postfix(data);
    context->data = nullptr;
}

constexpr PkeyMethod RsaMethod {
    .pkeyId = PkeyRsa,
    .flags = AutoArgLength,
    .init = RsaContextInit,
    .copy = RsaContextCopy,
    .cleanup = RsaContextCleanup,
    .keyGeneration = UnavailableKeyGeneration,
    .sign = UnavailableSign,
    .verify = RsaVerify,
    .verifyRecover = UnavailableVerifyRecover,
    .encrypt = UnavailableEncrypt,
    .decrypt = UnavailableDecrypt,
    .control = RsaControl,
    .controlString = UnavailableControlString,
};
static_assert(RsaMethod.verifyContext == nullptr);
static_assert(RsaMethod.verifyContextInit == nullptr);
static_assert(RsaMethod.flags == 2);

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

void CopyIn(void* destination, const void* source, std::size_t bytes, const std::string& message) {
    if (bytes == 0) return;
    if (!ValidSpan(source, bytes)) throw std::invalid_argument(message);
    const ErrnoGuard savedErrno;
    if (!GuestCopyIn_nid_no_patch(destination, source, bytes)) throw std::invalid_argument(message);
}

void CopyGuestBytes(const unsigned char* source, std::size_t bytes, std::vector<unsigned char>& destination, const std::string& message) {
    destination.clear();
    if (bytes == 0) return;
    if (!ValidSpan(source, bytes)) throw std::invalid_argument(message);
    {
        const ErrnoGuard savedErrno;
        GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, bytes);
        if (!GuestReadable_nid_no_patch(source, bytes)) throw std::invalid_argument(message);
    }
    destination.resize(bytes);
    const ErrnoGuard savedErrno;
    if (!GuestCopyInUnsynced_nid_no_patch(destination.data(), source, bytes)) throw std::invalid_argument(message);
}

class CheckedWrite {
public:
    bool Open(void* target, std::size_t size) {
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

    void OpenOrThrow(void* target, std::size_t size, const std::string& message) {
        if (!Open(target, size)) throw std::invalid_argument(message);
    }

    void WriteAtOrThrow(std::size_t offset, const void* source, std::size_t size, const std::string& message) const {
        if (!destination || offset > bytes || size > bytes - offset) throw std::invalid_argument(message);
        const ErrnoGuard savedErrno;
        auto* const target = static_cast<std::byte*>(destination) + offset;
        if (!GuestCopyOut_nid_no_patch(target, source, size)) throw std::invalid_argument(message);
    }

    void WriteOrThrow(const void* source, const std::string& message) const {
        WriteAtOrThrow(0, source, bytes, message);
    }

    void Close() {
        writeGuard.reset();
        destination = nullptr;
        bytes = 0;
    }

private:
    std::optional<GuestArena::HostWrite> writeGuard;
    void* destination = nullptr;
    std::size_t bytes = 0;
};

void RequireOurMethod(const PkeyContext& context, const char* function) {
    if (context.method != &RsaMethod) NotImplemented_nid_no_patch((std::string(function) + ": a key context this library did not create").c_str());
}

PkeyContext* NewContext(void* key, void* engine) {
    if (!key) return nullptr;
    if (engine) NotImplemented_nid_no_patch("EVP_PKEY_CTX_new with an ENGINE");
    PkeyHeader header {};
    CopyIn(&header, key, sizeof(header), "EVP_PKEY_CTX_new: unreadable key");
    if (!header.method) return nullptr;
    if (header.type != PkeyRsa) NotImplemented_nid_no_patch("EVP_PKEY_CTX_new for a key that is not RSA");
    CheckedWrite refWrite;
    refWrite.OpenOrThrow(static_cast<std::byte*>(key) + offsetof(PkeyHeader, references), sizeof(header.references),
        "EVP_PKEY_CTX_new: unwritable key");
    auto* context = static_cast<PkeyContext*>(malloc_nid_postfix(sizeof(PkeyContext)));
    if (!context) {
        QueueEvp(MallocFailure);
        return nullptr;
    }
    std::memset(context, 0, sizeof(*context));
    context->method = &RsaMethod;
    context->key = key;
    std::atomic_ref<std::int32_t>(static_cast<PkeyHeader*>(key)->references).fetch_add(1, std::memory_order_relaxed);
    if (RsaMethod.init && RsaMethod.init(context) <= 0) {
        PkeyContextFree_nid_no_patch(context);
        return nullptr;
    }
    return context;
}

void FreeContext(PkeyContext* context) {
    if (!context) return;
    PkeyContext localContext {};
    CopyIn(&localContext, context, sizeof(localContext), "EVP_PKEY_CTX_free: unreadable key context");
    RequireOurMethod(localContext, "EVP_PKEY_CTX_free");
    if (RsaMethod.cleanup) RsaMethod.cleanup(context);
    EVP_PKEY_free_nid_postfix(localContext.key);
    EVP_PKEY_free_nid_postfix(localContext.peerKey);
    free_nid_postfix(context);
}

PkeyContext* DuplicateContext(PkeyContext* context) {
    if (!context) throw std::invalid_argument("EVP_PKEY_CTX_dup: null key context");
    PkeyContext localContext {};
    CopyIn(&localContext, context, sizeof(localContext), "EVP_PKEY_CTX_dup: unreadable key context");
    RequireOurMethod(localContext, "EVP_PKEY_CTX_dup");
    CheckedWrite refWrite;
    if (localContext.key) {
        refWrite.OpenOrThrow(static_cast<std::byte*>(localContext.key) + offsetof(PkeyHeader, references),
            sizeof(std::int32_t), "EVP_PKEY_CTX_dup: unwritable key");
    }
    auto* copy = static_cast<PkeyContext*>(malloc_nid_postfix(sizeof(PkeyContext)));
    if (!copy) return nullptr;
    std::memset(copy, 0, sizeof(*copy));
    copy->method = localContext.method;
    copy->engine = localContext.engine;
    if (localContext.key) {
        std::atomic_ref<std::int32_t>(static_cast<PkeyHeader*>(localContext.key)->references).fetch_add(1, std::memory_order_relaxed);
    }
    copy->key = localContext.key;
    copy->peerKey = localContext.peerKey;
    copy->operation = localContext.operation;
    struct CopyGuard {
        PkeyContext* value;
        ~CopyGuard() {
            if (value) FreeContext(value);
        }
    } copyGuard {copy};
    if (localContext.method->copy(copy, context) > 0) {
        copyGuard.value = nullptr;
        return copy;
    }
    return nullptr;
}

int ControlContext(PkeyContext* context, int keyType, int operationType, int command, int argument, void* pointer) {
    if (!context || !context->method || !context->method->control) {
        QueueEvp(CommandNotSupported);
        return -2;
    }
    if (keyType != -1 && context->method->pkeyId != keyType) return -1;
    if (context->operation == OperationUndefined) {
        QueueEvp(NoOperationSet);
        return -1;
    }
    if (operationType != -1 && !(context->operation & operationType)) {
        QueueEvp(InvalidOperation);
        return -1;
    }
    const int result = context->method->control(context, command, argument, pointer);
    if (result == -2) QueueEvp(CommandNotSupported);
    return result;
}

int VerifyWithKey(PkeyContext* context, const unsigned char* signature, std::size_t signatureLength, const unsigned char* data, std::size_t dataLength) {
    if (!context || !context->method || !context->method->verify) {
        QueueEvp(OperationNotSupported);
        return -2;
    }
    if (context->operation != OperationVerify) {
        QueueEvp(OperationNotInitialized);
        return -1;
    }
    return context->method->verify(context, signature, signatureLength, data, dataLength);
}

const EvpMd* DefaultDigest(const PkeyContext& context) {
    if (!context.key) return nullptr;
    PkeyHeader header {};
    CopyIn(&header, context.key, sizeof(header), "EVP_DigestVerifyInit: unreadable key");
    if (header.type != PkeyRsa) return nullptr;
    return &Sha1;
}

} // namespace

extern "C" {

PkeyContext* PkeyContextNew_nid_no_patch(void* key, void* engine) {
    return NewContext(key, engine);
}

PkeyContext* PkeyContextDuplicate_nid_no_patch(PkeyContext* context) {
    return DuplicateContext(context);
}

void PkeyContextFree_nid_no_patch(PkeyContext* context) {
    FreeContext(context);
}

int PkeyContextControl_nid_no_patch(PkeyContext* context, int keyType, int operationType, int command, int argument, void* pointer) {
    return ControlContext(context, keyType, operationType, command, argument, pointer);
}

int APS5_VABI EVP_DigestVerifyInit_nid_postfix(EvpMdContext* context, void** pctx, const EvpMd* type, void* engine, void* pkey) {
    if (!context) throw std::invalid_argument(std::string(__func__) + ": null digest context");
    EvpMdContext localContext {};
    CopyIn(&localContext, context, sizeof(localContext), std::string(__func__) + ": unreadable digest context");
    if (!localContext.pkeyContext && !pkey) return 0;
    if (engine) NotImplemented_nid_no_patch((std::string(__func__) + ": ENGINE").c_str());
    std::optional<EvpMd> localType;
    if (type && !IsBuiltInDigest(type)) {
        EvpMd snapshot {};
        CopyIn(&snapshot, type, sizeof(snapshot), std::string(__func__) + ": unreadable digest");
        localType = snapshot;
    }
    CheckedWrite contextWrite;
    contextWrite.OpenOrThrow(context, sizeof(EvpMdContext), std::string(__func__) + ": unwritable digest context");
    CheckedWrite pctxWrite;
    if (pctx) pctxWrite.OpenOrThrow(pctx, sizeof(void*), std::string(__func__) + ": unwritable pkey context output");

    CheckedWrite pkeyContextWrite;
    auto* pkeyContext = static_cast<PkeyContext*>(localContext.pkeyContext);
    std::shared_ptr<const EvpMd> existingContextSnapshot;
    if (pkeyContext) {
        PkeyContext localPkeyContext {};
        CopyIn(&localPkeyContext, pkeyContext, sizeof(localPkeyContext), std::string(__func__) + ": unreadable key context");
        RequireOurMethod(localPkeyContext, __func__);
        pkeyContextWrite.OpenOrThrow(pkeyContext, sizeof(PkeyContext), std::string(__func__) + ": unwritable key context");
        if (localContext.digest && !IsBuiltInDigest(localContext.digest)) {
            const auto& rsaData = RequireRsaContextData(localPkeyContext, __func__);
            existingContextSnapshot = FindRsaDigestSnapshot(&rsaData, localContext.digest);
            if (!existingContextSnapshot) {
                EvpMd existingDigest {};
                CopyIn(&existingDigest, localContext.digest, sizeof(existingDigest), std::string(__func__) + ": unreadable digest");
            }
        }
    } else {
        if (localContext.digest && !IsBuiltInDigest(localContext.digest)) {
            EvpMd existingDigest {};
            CopyIn(&existingDigest, localContext.digest, sizeof(existingDigest), std::string(__func__) + ": unreadable digest");
        }
        pkeyContext = NewContext(pkey, nullptr);
        if (!pkeyContext) return 0;
        void* rawPkeyContext = pkeyContext;
        contextWrite.WriteAtOrThrow(offsetof(EvpMdContext, pkeyContext), &rawPkeyContext, sizeof(rawPkeyContext),
            std::string(__func__) + ": unwritable digest context");
    }
    contextWrite.Close();
    const auto* method = pkeyContext->method;
    const EvpMd* digest = localType ? &*localType : type;
    if (!digest) {
        digest = DefaultDigest(*pkeyContext);
        if (!digest) {
            QueueEvp(NoDefaultDigest);
            return 0;
        }
    }
    if (method->verifyContextInit) {
        if (method->verifyContextInit(pkeyContext, context) <= 0) return 0;
        pkeyContext->operation = OperationVerifyContext;
    } else {
        if (!method->verify) {
            QueueEvp(OperationNotSupported);
            return 0;
        }
        pkeyContext->operation = OperationVerify;
        if (method->verifyInit && method->verifyInit(pkeyContext) <= 0) {
            pkeyContext->operation = OperationUndefined;
            return 0;
        }
    }
    RsaPkeyContext* rsaData = method == &RsaMethod ? &RequireRsaContextData(*pkeyContext, __func__) : nullptr;
    std::shared_ptr<const EvpMd> previousSnapshot = rsaData ? GetActiveRsaDigestSnapshot(rsaData) : std::shared_ptr<const EvpMd> {};
    if (ControlContext(pkeyContext, -1, OperationTypeSign, ControlMd, 0, const_cast<EvpMd*>(digest)) <= 0) return 0;
    std::shared_ptr<const EvpMd> activeSnapshot = rsaData ? GetActiveRsaDigestSnapshot(rsaData) : std::shared_ptr<const EvpMd> {};
    const EvpMd* initDigest = activeSnapshot ? activeSnapshot.get() : digest;
    if (pctx) {
        void* outPkeyContext = pkeyContext;
        pctxWrite.WriteOrThrow(&outPkeyContext, std::string(__func__) + ": unwritable pkey context output");
        pctxWrite.Close();
    }
    struct PreviousSnapshotRetentionGuard {
        EvpMdContext* mdContext;
        RsaPkeyContext* rsa;
        std::shared_ptr<const EvpMd>& previous;
        ~PreviousSnapshotRetentionGuard() {
            if (!previous || !rsa || !mdContext) return;
            if (mdContext->pkeyContext && mdContext->digest == previous.get()) RetainRsaDigestSnapshot(rsa, previous);
        }
    } retentionGuard {context, rsaData, previousSnapshot};
    if (!EVP_DigestInit_ex_nid_postfix(context, initDigest, nullptr)) return 0;
    const int digestInit = ControlContext(pkeyContext, -1, OperationTypeSign, ControlDigestInit, 0, context);
    if (digestInit <= 0 && digestInit != -2) return 0;
    return 1;
}

int APS5_VABI EVP_DigestVerifyFinal_nid_postfix(EvpMdContext* context, unsigned char* signature, std::size_t signatureLength) {
    if (!context) NotImplemented_nid_no_patch(__func__);
    EvpMdContext localContext {};
    CopyIn(&localContext, context, sizeof(localContext), std::string(__func__) + ": unreadable digest context");
    if (!localContext.pkeyContext) NotImplemented_nid_no_patch(__func__);
    auto* pkeyContext = static_cast<PkeyContext*>(localContext.pkeyContext);
    PkeyContext localPkeyContext {};
    CopyIn(&localPkeyContext, pkeyContext, sizeof(localPkeyContext), std::string(__func__) + ": unreadable key context");
    RequireOurMethod(localPkeyContext, __func__);
    std::shared_ptr<const EvpMd> pinnedDigest;
    EvpMd localDigest {};
    if (localContext.digest && !IsBuiltInDigest(localContext.digest)) {
        if (localPkeyContext.data) {
            const auto& rsaData = RequireRsaContextData(localPkeyContext, __func__);
            pinnedDigest = FindRsaDigestSnapshot(&rsaData, localContext.digest);
        }
        if (!pinnedDigest) {
            CopyIn(&localDigest, localContext.digest, sizeof(localDigest), std::string(__func__) + ": unreadable digest");
            localContext.digest = &localDigest;
        }
    }
    EvpMdContext copy {};
    struct MdCopyGuard {
        EvpMdContext* value;
        ~MdCopyGuard() {
            if (value) EVP_MD_CTX_cleanup_nid_postfix(value);
        }
    } mdCopyGuard {&copy};
    if (!CopyContext_nid_no_patch(copy, localContext, __func__)) return -1;
    unsigned char digest[MaxDigestSize];
    std::uint32_t digestLength = 0;
    const int finalized = EVP_DigestFinal_ex_nid_postfix(&copy, digest, &digestLength);
    mdCopyGuard.value = nullptr;
    EVP_MD_CTX_cleanup_nid_postfix(&copy);
    if (!finalized) return finalized;
    return VerifyWithKey(pkeyContext, signature, signatureLength, digest, digestLength);
}

}
