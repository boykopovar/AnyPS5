#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl3/include/Objects.hpp"
#include "prx/libSceLibreSsl/include/Ec.hpp"
#include "prx/libSceLibreSsl/include/Error.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <vector>

namespace {

struct ErrnoGuard {
    int saved = errno;
    ~ErrnoGuard() {
        errno = saved;
    }
};

bool ValidSpan(const void* pointer, std::size_t bytes) {
    if (!pointer) return false;
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    return address <= std::numeric_limits<std::uintptr_t>::max() - bytes;
}

template <typename T>
bool CopyIn(const void* source, T& destination) {
    ErrnoGuard guard;
    if (!ValidSpan(source, sizeof(T))) return false;
    return GuestCopyIn_nid_no_patch(&destination, source, sizeof(T));
}

bool CopyBytesIn(void* destination, const void* source, std::size_t bytes) {
    ErrnoGuard guard;
    if (bytes == 0) return true;
    if (!ValidSpan(source, bytes)) return false;
    return GuestCopyIn_nid_no_patch(destination, source, bytes);
}

class CheckedWrite {
public:
    CheckedWrite(void* destination, std::size_t bytes)
        : destination_(destination), bytes_(bytes) {
        ErrnoGuard guard;
        if (bytes_ == 0) {
            valid_ = destination_ != nullptr;
            return;
        }
        if (!ValidSpan(destination_, bytes_)) return;
        hostWrite_.emplace(destination_, bytes_);
        valid_ = hostWrite_->Open() && GuestWritable_nid_no_patch(destination_, bytes_);
    }

    bool Valid() const {
        return valid_;
    }

    bool Write(const void* source, std::size_t bytes) const {
        if (!valid_ || bytes != bytes_) return false;
        if (bytes == 0) return true;
        ErrnoGuard guard;
        return GuestCopyOut_nid_no_patch(destination_, source, bytes);
    }

private:
    void* destination_ = nullptr;
    std::size_t bytes_ = 0;
    std::optional<GuestArena::HostWrite> hostWrite_;
    bool valid_ = false;
};

struct MallocGuard {
    unsigned char* pointer = nullptr;

    ~MallocGuard() {
        if (pointer) free_nid_postfix(pointer);
    }

    unsigned char* Release() {
        unsigned char* value = pointer;
        pointer = nullptr;
        return value;
    }
};

constexpr int ErrLibEc = 16;
constexpr int ErrLibX509 = 11;
constexpr int ErrLibAsn1 = 13;
constexpr int AnyFunction = 0xfff;

constexpr int ErrRMallocFailure = 65;
constexpr int ErrREcLib = 16;
constexpr int Asn1RTooLong = 155;
constexpr int EcRInvalidForm = 104;
constexpr int EcRMissingParameters = 124;
constexpr int X509RUnsupportedAlgorithm = 111;
constexpr int X509RPublicKeyEncodeError = 126;
constexpr int X509RMethodNotSupported = 124;

constexpr int RsaType = 6;
constexpr int RsaPssType = 912;
constexpr int HmacType = 855;
constexpr int EcType = 408;

constexpr std::array<unsigned char, 9> RsaOid{0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x01};
constexpr std::array<unsigned char, 9> RsaPssOid{0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x0a};
constexpr std::array<unsigned char, 7> EcPublicKeyOid{0x2a, 0x86, 0x48, 0xce, 0x3d, 0x02, 0x01};

void PutError(int library, int reason) {
    LibreSslPutError_nid_no_patch(library, AnyFunction, reason);
}

void AppendLength(std::vector<unsigned char>& output, std::size_t length) {
    if (length < 128) {
        output.push_back(static_cast<unsigned char>(length));
        return;
    }
    std::array<unsigned char, sizeof(std::size_t)> bytes{};
    std::size_t count = 0;
    while (length) {
        bytes[bytes.size() - ++count] = static_cast<unsigned char>(length);
        length >>= 8;
    }
    output.push_back(static_cast<unsigned char>(0x80 | count));
    output.insert(output.end(), bytes.end() - static_cast<std::ptrdiff_t>(count), bytes.end());
}

std::vector<unsigned char> Wrap(unsigned char tag, std::span<const unsigned char> content) {
    std::vector<unsigned char> output;
    output.reserve(content.size() + 1 + sizeof(std::size_t) + 1);
    output.push_back(tag);
    AppendLength(output, content.size());
    output.insert(output.end(), content.begin(), content.end());
    return output;
}

void Append(std::vector<unsigned char>& output, const std::vector<unsigned char>& value) {
    output.insert(output.end(), value.begin(), value.end());
}

std::vector<unsigned char> EncodeInteger(std::span<const unsigned char> value) {
    while (value.size() > 1 && value.front() == 0) value = value.subspan(1);
    std::vector<unsigned char> content(value.begin(), value.end());
    if (content.empty()) content.push_back(0);
    if (content.front() & 0x80) content.insert(content.begin(), 0);
    return Wrap(0x02, content);
}

bool EncodeBn(const void* value, std::vector<unsigned char>& bytes) {
    if (!value) return false;
    const auto* bn = static_cast<const Bignum*>(value);
    const int length = BN_num_bits_nid_postfix(bn);
    if (length < 0) return false;
    bytes.resize(static_cast<std::size_t>((length + 7) / 8));
    if (!bytes.empty() && BN_bn2bin_nid_postfix(bn, bytes.data()) != static_cast<int>(bytes.size())) return false;
    return true;
}

bool EncodeRsa(const LibreSsl3Rsa* rsa, std::vector<unsigned char>& output, bool pss) {
    if (!rsa) return false;
    if (pss) {
        LibreSsl3Rsa local{};
        if (!CopyIn(rsa, local)) throw std::invalid_argument("i2d_PUBKEY: unreadable RSA-PSS key");
        if (local.pss != nullptr)
            NotImplemented_nid_no_patch("i2d_PUBKEY of an RSA-PSS key with PSS parameters");
    }
    const void* n = nullptr;
    const void* e = nullptr;
    const void* d = nullptr;
    RSA_get0_key_nid_postfix(rsa, &n, &e, &d);
    std::vector<unsigned char> key;
    const std::array<const void*, 2> components{n, e};
    for (const void* component : components) {
        std::vector<unsigned char> bytes;
        if (!EncodeBn(component, bytes)) return false;
        Append(key, EncodeInteger(bytes));
    }
    std::vector<unsigned char> algorithm;
    Append(algorithm, Wrap(0x06, pss ? RsaPssOid : RsaOid));
    if (!pss) Append(algorithm, Wrap(0x05, {}));

    std::vector<unsigned char> bits;
    bits.push_back(0);
    Append(bits, Wrap(0x30, key));

    std::vector<unsigned char> body;
    Append(body, Wrap(0x30, algorithm));
    Append(body, Wrap(0x03, bits));
    output = Wrap(0x30, body);
    return true;
}

bool EncodeEc(const EcKey* ec, std::vector<unsigned char>& output) {
    if (!ec) {
        PutError(ErrLibEc, EcRMissingParameters);
        PutError(ErrLibEc, ErrREcLib);
        return false;
    }
    std::array<unsigned char, sizeof(EcKey)> rawEc{};
    if (!CopyBytesIn(rawEc.data(), ec, rawEc.size()))
        throw std::invalid_argument("i2d_PUBKEY: unreadable EC key");
    EcGroup* group = nullptr;
    EcPoint* publicKey = nullptr;
    std::int32_t conversionForm = 0;
    std::memcpy(&group, rawEc.data() + offsetof(EcKey, group), sizeof(group));
    std::memcpy(&publicKey, rawEc.data() + offsetof(EcKey, publicKey), sizeof(publicKey));
    std::memcpy(&conversionForm, rawEc.data() + offsetof(EcKey, conversionForm), sizeof(conversionForm));
    if (!group) {
        PutError(ErrLibEc, EcRMissingParameters);
        PutError(ErrLibEc, ErrREcLib);
        return false;
    }
    NamedCurve namedCurve{};
    if (!CopyIn(group, namedCurve))
        throw std::invalid_argument("i2d_PUBKEY: unreadable EC group");
    const int curve = namedCurve.nid;
    const LibreSslAsn1Object* curveObject = LibreSsl3::IsNamedCurve(curve) ? LibreSsl3::ObjectByNid(curve) : nullptr;
    if (!curveObject || curveObject->length <= 0 || !curveObject->data)
        NotImplemented_nid_no_patch("i2d_PUBKEY of an EC group without a LibreSSL curve name");
    if (!publicKey) GuestFault_nid_no_patch("i2d_PUBKEY");
    const std::size_t length = EC_POINT_point2oct_nid_postfix(
        group, publicKey, conversionForm, nullptr, 0, nullptr);
    if (length == 0) {
        PutError(ErrLibEc, EcRInvalidForm);
        return false;
    }
    std::vector<unsigned char> point(1 + length);
    point[0] = 0;
    if (EC_POINT_point2oct_nid_postfix(
            group, publicKey, conversionForm, point.data() + 1, length, nullptr) != length) {
        PutError(ErrLibEc, ErrREcLib);
        return false;
    }
    const std::span<const unsigned char> curveOid(curveObject->data, static_cast<std::size_t>(curveObject->length));
    std::vector<unsigned char> algorithm;
    Append(algorithm, Wrap(0x06, EcPublicKeyOid));
    Append(algorithm, Wrap(0x06, curveOid));

    std::vector<unsigned char> body;
    Append(body, Wrap(0x30, algorithm));
    Append(body, Wrap(0x03, point));
    output = Wrap(0x30, body);
    return true;
}

bool EncodeSpki(const LibreSsl3EvpPkey& key, std::vector<unsigned char>& output) {
    if (key.type == RsaType) return EncodeRsa(static_cast<const LibreSsl3Rsa*>(key.key), output, false);
    if (key.type == RsaPssType) return EncodeRsa(static_cast<const LibreSsl3Rsa*>(key.key), output, true);
    if (key.type == EcType) return EncodeEc(static_cast<const EcKey*>(key.key), output);
    if (key.type == HmacType) {
        PutError(ErrLibX509, X509RMethodNotSupported);
        return false;
    }
    NotImplemented_nid_no_patch("i2d_PUBKEY of a key that is neither RSA nor EC");
}

}

extern "C" {

int APS5_VABI i2d_PUBKEY_nid_postfix(LibreSsl3EvpPkey* key, unsigned char** output) {
    if (!key) return 0;
    LibreSsl3EvpPkey localKey{};
    if (!CopyIn(key, localKey))
        throw std::invalid_argument("i2d_PUBKEY: unreadable key");
    if (!localKey.method && localKey.type != EcType) {
        PutError(ErrLibX509, X509RUnsupportedAlgorithm);
        return -1;
    }
    std::vector<unsigned char> encoded;
    if (!EncodeSpki(localKey, encoded)) {
        PutError(ErrLibX509, X509RPublicKeyEncodeError);
        return -1;
    }
    if (encoded.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        PutError(ErrLibAsn1, Asn1RTooLong);
        return -1;
    }
    const int length = static_cast<int>(encoded.size());
    if (!output) return length;
    unsigned char* target = nullptr;
    if (!CopyIn(output, target))
        throw std::invalid_argument("i2d_PUBKEY: unreadable output pointer");
    if (target) {
        CheckedWrite outputWrite(output, sizeof(unsigned char*));
        if (!outputWrite.Valid())
            throw std::invalid_argument("i2d_PUBKEY: unwritable output pointer");
        CheckedWrite bufferWrite(target, encoded.size());
        if (!bufferWrite.Valid())
            throw std::invalid_argument("i2d_PUBKEY: unwritable output buffer");
        if (!bufferWrite.Write(encoded.data(), encoded.size()))
            throw std::invalid_argument("i2d_PUBKEY: unwritable output buffer");
        unsigned char* next = target + encoded.size();
        if (!outputWrite.Write(&next, sizeof(next)))
            throw std::invalid_argument("i2d_PUBKEY: unwritable output pointer");
        return length;
    }
    if (!CheckedWrite(output, sizeof(unsigned char*)).Valid())
        throw std::invalid_argument("i2d_PUBKEY: unwritable output pointer");
    MallocGuard allocated;
    allocated.pointer = static_cast<unsigned char*>(malloc_nid_postfix(encoded.size()));
    if (!allocated.pointer) {
        PutError(ErrLibX509, ErrRMallocFailure);
        return -1;
    }
    {
        CheckedWrite allocatedWrite(allocated.pointer, encoded.size());
        if (!allocatedWrite.Write(encoded.data(), encoded.size()))
            throw std::invalid_argument("i2d_PUBKEY: unwritable allocated buffer");
    }
    CheckedWrite outputWrite(output, sizeof(unsigned char*));
    unsigned char* next = allocated.pointer;
    if (!outputWrite.Write(&next, sizeof(next)))
        throw std::invalid_argument("i2d_PUBKEY: unwritable output pointer");
    allocated.Release();
    return length;
}

}
