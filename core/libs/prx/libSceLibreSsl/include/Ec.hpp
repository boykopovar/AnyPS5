#pragma once

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <type_traits>
#include "mbedtls/bignum.h"
#include "mbedtls/ecp.h"

struct NamedCurve {
    int nid;
    mbedtls_ecp_group_id id;
    std::uint64_t serial = 0;

    bool operator==(const NamedCurve&) const = default;
};

struct EcGroup {
    explicit EcGroup(const NamedCurve& named);
    EcGroup(const NamedCurve& named, const mbedtls_ecp_group& parameters, const mbedtls_mpi& cofactorValue);
    ~EcGroup();

    EcGroup(const EcGroup&) = delete;
    EcGroup& operator=(const EcGroup&) = delete;

    const NamedCurve curve;
    mbedtls_ecp_group group;
    std::int32_t asn1Flag = 0;
    mbedtls_mpi cofactor;
};

enum class EcRootResult {
    Found,
    NotASquare,
    PIsNotPrime,
    TooManyIterations,
};

extern "C" {

std::uint64_t ExplicitCurveSerial_nid_no_patch(const mbedtls_ecp_group* parameters, const mbedtls_mpi* cofactor);
EcGroup* NewEcGroup_nid_no_patch(const NamedCurve& named, const mbedtls_ecp_group& parameters, const mbedtls_mpi& cofactor);
EcRootResult EcModSqrt_nid_no_patch(mbedtls_mpi& root, const mbedtls_mpi& radicand, const mbedtls_mpi& p);

}

struct EcPoint {
    explicit EcPoint(const NamedCurve& named);
    ~EcPoint();

    EcPoint(const EcPoint&) = delete;
    EcPoint& operator=(const EcPoint&) = delete;

    const NamedCurve curve;
    mbedtls_ecp_point point;
};

struct Bignum;

struct EcPrivateKey {
    EcPrivateKey();
    explicit EcPrivateKey(const NamedCurve& named);
    ~EcPrivateKey();

    EcPrivateKey(const EcPrivateKey&) = delete;
    EcPrivateKey& operator=(const EcPrivateKey&) = delete;

    NamedCurve curve;
    mbedtls_mpi value;
    Bignum* guestValue = nullptr;
    bool guestValueValid = false;
    std::mutex mutex;
};

struct EcKey {
    EcKey() = default;
    ~EcKey();

    EcKey(const EcKey&) = delete;
    EcKey& operator=(const EcKey&) = delete;

    const void* method = nullptr;
    std::int32_t version = 1;
    EcGroup* group = nullptr;
    EcPoint* publicKey = nullptr;
    EcPrivateKey* privateKey = nullptr;
    std::uint32_t encodingFlags = 0;
    std::int32_t conversionForm = 4;
    std::int32_t references = 1;
    std::int32_t flags = 0;
    void* extraData = nullptr;
};

extern "C" bool EcdsaSignNumbers_nid_no_patch(const unsigned char* digest, int digestLength, EcKey* key, mbedtls_mpi* r, mbedtls_mpi* s,
    const char* function);

static_assert(std::is_standard_layout_v<EcGroup>);
static_assert(offsetof(EcGroup, curve) == 0);
static_assert(offsetof(NamedCurve, nid) == 0);
static_assert(std::is_standard_layout_v<EcKey>);
static_assert(sizeof(EcKey) == 64);
static_assert(offsetof(EcKey, references) == 48);
