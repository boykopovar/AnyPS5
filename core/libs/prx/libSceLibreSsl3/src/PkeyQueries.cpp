#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl3/include/Key.hpp"
#include "prx/libSceLibreSsl/include/Ec.hpp"
#include "prx/libc/include/General.hpp"

#include <cerrno>
#include <stdexcept>
#include <vector>

namespace {

int EcPkeyCompare_nid_no_patch(const LibreSsl3EvpPkey* first, const LibreSsl3EvpPkey* second) {
    if (!first || !second || !first->key || !second->key) return -2;
    const auto* left = static_cast<const EcKey*>(first->key);
    const auto* right = static_cast<const EcKey*>(second->key);
    const EcGroup* leftGroup = EC_KEY_get0_group_nid_postfix(left);
    const EcGroup* rightGroup = EC_KEY_get0_group_nid_postfix(right);
    if (!leftGroup || !rightGroup) return -2;
    const EcPoint* leftPoint = EC_KEY_get0_public_key_nid_postfix(left);
    const EcPoint* rightPoint = EC_KEY_get0_public_key_nid_postfix(right);
    if (!leftPoint || !rightPoint) return -2;
    const int groupResult = EC_GROUP_cmp_nid_postfix(leftGroup, rightGroup, nullptr);
    if (groupResult < 0) return -2;
    if (groupResult > 0) return 0;
    const std::size_t leftLength = EC_POINT_point2oct_nid_postfix(leftGroup, leftPoint, 4, nullptr, 0, nullptr);
    const std::size_t rightLength = EC_POINT_point2oct_nid_postfix(rightGroup, rightPoint, 4, nullptr, 0, nullptr);
    if (leftLength == 0 || rightLength == 0) return -2;
    std::vector<unsigned char> leftBytes(leftLength);
    std::vector<unsigned char> rightBytes(rightLength);
    if (EC_POINT_point2oct_nid_postfix(leftGroup, leftPoint, 4, leftBytes.data(), leftBytes.size(), nullptr) != leftLength) return -2;
    if (EC_POINT_point2oct_nid_postfix(rightGroup, rightPoint, 4, rightBytes.data(), rightBytes.size(), nullptr) != rightLength) return -2;
    return leftBytes == rightBytes ? 1 : 0;
}

using PkeyQuery = int (APS5_VABI *)(const LibreSsl3EvpPkey*);
using PkeyCompare = int (APS5_VABI *)(const LibreSsl3EvpPkey*, const LibreSsl3EvpPkey*);

static_assert(sizeof(PkeyQuery) == 8);
static_assert(sizeof(PkeyCompare) == 8);
static_assert(offsetof(LibreSsl3EvpPkey, method) == 8);

template <typename T>
bool CopyGuestInPreservingErrno(T& destination, const T* source) {
    const int savedErrno = errno;
    const bool ok = GuestCopyIn_nid_no_patch(&destination, source, sizeof(T));
    errno = savedErrno;
    return ok;
}

LibreSsl3EvpPkey CopyKey(const LibreSsl3EvpPkey* key, const char* function) {
    LibreSsl3EvpPkey guestKey{};
    if (!CopyGuestInPreservingErrno(guestKey, key))
        NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    return guestKey;
}

template<class TCallback>
TCallback ReadCallback_nid_no_patch(const void* method, std::size_t offset, const char* function) {
    TCallback callback{};
    if (!CopyGuestInPreservingErrno(callback, reinterpret_cast<const TCallback*>(static_cast<const unsigned char*>(method) + offset)))
        NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    return callback;
}

} // namespace

extern "C" {

bool GuestEcGroupReadable(const EcGroup* group, bool order) {
    if (!group) return false;
    if (!GuestReadable_nid_no_patch(group, sizeof(EcGroup))) return false;
    if (!order) return true;
    const auto& value = group->group.N;
    const unsigned short count = value.MBEDTLS_PRIVATE(n);
    const auto* limbs = value.MBEDTLS_PRIVATE(p);
    return count == 0 || (limbs != nullptr && GuestReadable_nid_no_patch(limbs, count * sizeof(*limbs)));
}

int APS5_VABI EVP_PKEY_size_nid_postfix(const LibreSsl3EvpPkey* key) {
    if (!key)
        return 0;
    const auto guestKey = CopyKey(key, __func__);
    if (!guestKey.method) {
        if (guestKey.type == 894)
            return 32;
        if (guestKey.type == 408 && guestKey.key) {
            LibreSsl3EcKey ec{};
            if (!CopyGuestInPreservingErrno(ec, static_cast<const LibreSsl3EcKey*>(guestKey.key)))
                NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
            if (!ec.group) return 0;
            if (!GuestEcGroupReadable(static_cast<const EcGroup*>(ec.group), true))
                NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
            return ECDSA_size_nid_disambig1_nid_postfix(reinterpret_cast<const EcKey*>(&ec));
        }
        return 0;
    }
    const auto size = ReadCallback_nid_no_patch<PkeyQuery>(guestKey.method, 96, __func__);
    return size ? size(key) : 0;
}

int APS5_VABI EVP_PKEY_security_bits_nid_postfix(const LibreSsl3EvpPkey* key) {
    if (!key)
        return 0;
    const auto guestKey = CopyKey(key, __func__);
    if (!guestKey.method) {
        if (guestKey.type != 408)
            return -2;
        int ecBits = 0;
        if (guestKey.key) {
            LibreSsl3EcKey ec{};
            if (!CopyGuestInPreservingErrno(ec, static_cast<const LibreSsl3EcKey*>(guestKey.key)))
                NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
            if (ec.group) {
                if (!GuestEcGroupReadable(static_cast<const EcGroup*>(ec.group), false))
                    NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
                ecBits = EC_GROUP_order_bits_nid_postfix(static_cast<const EcGroup*>(ec.group));
            }
        }
        if (ecBits >= 512) return 256;
        if (ecBits >= 384) return 192;
        if (ecBits >= 256) return 128;
        if (ecBits >= 224) return 112;
        if (ecBits >= 160) return 80;
        return ecBits / 2;
    }
    const auto securityBits = ReadCallback_nid_no_patch<PkeyQuery>(guestKey.method, 112, __func__);
    return securityBits ? securityBits(key) : -2;
}

int APS5_VABI EVP_PKEY_cmp_nid_postfix(const LibreSsl3EvpPkey* first, const LibreSsl3EvpPkey* second) {
    if (!first || !second)
        throw std::invalid_argument("EVP_PKEY_cmp requires two keys");
    const auto guestFirst = CopyKey(first, __func__);
    const auto guestSecond = CopyKey(second, __func__);
    if (guestFirst.type != guestSecond.type)
        return -1;
    if (!guestFirst.method)
        return guestFirst.type == 408 ? EcPkeyCompare_nid_no_patch(first, second) : -2;
    const auto compareParameters = ReadCallback_nid_no_patch<PkeyCompare>(guestFirst.method, 160, __func__);
    if (compareParameters) {
        const int result = compareParameters(first, second);
        if (result <= 0)
            return result;
    }
    const auto comparePublic = ReadCallback_nid_no_patch<PkeyCompare>(CopyKey(first, __func__).method, 56, __func__);
    return comparePublic ? comparePublic(first, second) : -2;
}

}
