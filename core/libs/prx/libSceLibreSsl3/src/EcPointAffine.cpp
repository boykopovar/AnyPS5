#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libSceLibreSsl/include/Ec.hpp"
#include "prx/libSceLibreSsl/include/Error.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

constexpr int EcLibrary = 16;
constexpr int AnyFunction = 0xfff;
constexpr int ErrRPassedNullParameter = 67;
constexpr int EcRIncompatibleObjects = 101;
constexpr int EcRPointAtInfinity = 106;
constexpr int EcRPointIsNotOnCurve = 107;
constexpr unsigned char UncompressedPoint = 0x04;

struct Mpi {
    Mpi() {
        mbedtls_mpi_init(&value);
    }

    ~Mpi() {
        mbedtls_mpi_free(&value);
    }

    Mpi(const Mpi&) = delete;
    Mpi& operator=(const Mpi&) = delete;

    mbedtls_mpi value;
};

void PutError(int reason) {
    LibreSslPutError_nid_no_patch(EcLibrary, AnyFunction, reason);
}

std::size_t FieldSize(const EcGroup& group) {
    return mbedtls_mpi_size(&group.group.P);
}

bool SameCurve(const EcGroup& group, const EcPoint& point) {
    return group.curve == point.curve;
}

void Check(int status) {
    if (status == MBEDTLS_ERR_MPI_ALLOC_FAILED) throw std::bad_alloc();
    if (status != 0) throw std::runtime_error("EC_POINT_set_affine_coordinates_GFp: mbedtls status " + std::to_string(status));
}

std::vector<unsigned char> Coordinate(const LibreSsl3Bignum* number, const EcGroup& group, const char* caller) {
    constexpr std::size_t ChunkLimbs = 512;
    LibreSsl3Bignum record{};
    const int savedErrno = errno;
    const bool readable = GuestCopyIn_nid_no_patch(&record, number, sizeof(record));
    errno = savedErrno;
    if (!readable) GuestFault_nid_no_patch(caller);
    const std::size_t limbs = record.top > 0 ? static_cast<std::size_t>(record.top) : 0u;
    const auto base = reinterpret_cast<std::uintptr_t>(record.data);
    if (limbs > (UINTPTR_MAX - base) / sizeof(std::uint64_t)) GuestFault_nid_no_patch(caller);
    std::vector<std::uint64_t> chunk(ChunkLimbs);
    std::vector<unsigned char> bytes(ChunkLimbs * sizeof(std::uint64_t));
    Mpi value;
    for (std::size_t end = limbs; end > 0;) {
        const std::size_t count = end < ChunkLimbs ? end : ChunkLimbs;
        end -= count;
        const int chunkErrno = errno;
        const bool chunkReadable = GuestCopyIn_nid_no_patch(chunk.data(),
            reinterpret_cast<const void*>(base + end * sizeof(std::uint64_t)), count * sizeof(std::uint64_t));
        errno = chunkErrno;
        if (!chunkReadable) GuestFault_nid_no_patch(caller);
        for (std::size_t i = 0; i < count; ++i) {
            const std::uint64_t limb = chunk[count - 1 - i];
            for (std::size_t b = 0; b < sizeof(std::uint64_t); ++b)
                bytes[i * sizeof(std::uint64_t) + b] = static_cast<unsigned char>(limb >> (56 - 8 * b));
        }
        Mpi part;
        Check(mbedtls_mpi_read_binary(&part.value, bytes.data(), count * sizeof(std::uint64_t)));
        Check(mbedtls_mpi_shift_l(&value.value, count * 64));
        Check(mbedtls_mpi_add_mpi(&value.value, &value.value, &part.value));
        Check(mbedtls_mpi_mod_mpi(&value.value, &value.value, &group.group.P));
    }
    if (record.negative && mbedtls_mpi_cmp_int(&value.value, 0) != 0)
        Check(mbedtls_mpi_sub_mpi(&value.value, &group.group.P, &value.value));
    const std::size_t size = FieldSize(group);
    std::vector<unsigned char> encoded(size);
    if (size != 0) Check(mbedtls_mpi_write_binary(&value.value, encoded.data(), size));
    return encoded;
}

bool WritableBignum(const LibreSsl3Bignum* record) {
    LibreSsl3Bignum local{};
    const int savedErrno = errno;
    const bool writable = GuestWritable_nid_no_patch(const_cast<LibreSsl3Bignum*>(record), sizeof(*record));
    const bool readable = writable && GuestCopyIn_nid_no_patch(&local, record, sizeof(local));
    errno = savedErrno;
    if (!readable) return false;
    if (!local.data) return true;
    const std::size_t limbs = local.capacity > 0 ? static_cast<std::size_t>(local.capacity) : 0u;
    return limbs == 0u || GuestWritable_nid_no_patch(local.data, limbs * sizeof(std::uint64_t));
}

}

extern "C" {

int APS5_VABI EC_POINT_get_affine_coordinates_GFp_nid_postfix(const EcGroup* group, const EcPoint* point,
    LibreSsl3Bignum* x, LibreSsl3Bignum* y, void*) {
    if (!group || !point) throw std::invalid_argument("EC_POINT_get_affine_coordinates_GFp requires a group and a point");
    if (!SameCurve(*group, *point)) {
        PutError(EcRIncompatibleObjects);
        return 0;
    }
    if (mbedtls_ecp_is_zero(const_cast<mbedtls_ecp_point*>(&point->point)) == 1) {
        PutError(EcRPointAtInfinity);
        return 0;
    }
    const std::size_t size = FieldSize(*group);
    std::vector<unsigned char> encoded(1 + 2 * size);
    std::size_t written = 0;
    if (mbedtls_ecp_point_write_binary(&group->group, &point->point, MBEDTLS_ECP_PF_UNCOMPRESSED,
            &written, encoded.data(), encoded.size()) != 0 ||
        written != encoded.size())
        return 0;
    if (x && !WritableBignum(x)) GuestFault_nid_no_patch(__func__);
    if (y && !WritableBignum(y)) GuestFault_nid_no_patch(__func__);
    if (x && !LibreSslBinToBignum_nid_no_patch(encoded.data() + 1, static_cast<int>(size),
                 reinterpret_cast<Bignum*>(x)))
        return 0;
    if (y && !LibreSslBinToBignum_nid_no_patch(encoded.data() + 1 + size, static_cast<int>(size),
                 reinterpret_cast<Bignum*>(y)))
        return 0;
    return 1;
}

int APS5_VABI EC_POINT_set_affine_coordinates_GFp_nid_postfix(const EcGroup* group, EcPoint* point,
    const LibreSsl3Bignum* x, const LibreSsl3Bignum* y, void*) {
    if (!group || !point) throw std::invalid_argument("EC_POINT_set_affine_coordinates_GFp requires a group and a point");
    if (!SameCurve(*group, *point)) {
        PutError(EcRIncompatibleObjects);
        return 0;
    }
    if (!x || !y) {
        PutError(ErrRPassedNullParameter);
        return 0;
    }
    const std::size_t size = FieldSize(*group);
    const std::vector<unsigned char> xb = Coordinate(x, *group, __func__);
    const std::vector<unsigned char> yb = Coordinate(y, *group, __func__);
    std::vector<unsigned char> encoded(1 + 2 * size, 0);
    encoded[0] = UncompressedPoint;
    std::memcpy(encoded.data() + 1, xb.data(), size);
    std::memcpy(encoded.data() + 1 + size, yb.data(), size);
    if (mbedtls_ecp_point_read_binary(&group->group, &point->point, encoded.data(), encoded.size()) != 0) {
        PutError(EcRPointIsNotOnCurve);
        return 0;
    }
    if (mbedtls_ecp_check_pubkey(&group->group, &point->point) != 0) {
        PutError(EcRPointIsNotOnCurve);
        return 0;
    }
    return 1;
}

}
