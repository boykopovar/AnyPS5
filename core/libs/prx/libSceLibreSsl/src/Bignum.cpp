#include "prx/libSceLibreSsl/libSceLibreSsl.hpp"
#include "prx/libSceLibreSsl/include/Error.hpp"
#include "prx/libc/include/Api.hpp"
#include <bit>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <new>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

namespace {

static_assert(sizeof(Bignum) == 24);
static_assert(offsetof(Bignum, d) == 0);
static_assert(offsetof(Bignum, top) == 8);
static_assert(offsetof(Bignum, dmax) == 12);
static_assert(offsetof(Bignum, neg) == 16);
static_assert(offsetof(Bignum, flags) == 20);

constexpr int FlagMalloced = 1;
constexpr std::uintptr_t GuestChunkBytes = 4096;
constexpr int FlagStaticData = 2;

using Mag = std::vector<std::uint64_t>;

struct Int {
    Mag mag;
    bool neg = false;
};

void Trim(Mag& m) {
    while (!m.empty() && m.back() == 0) m.pop_back();
}

int Compare(const Mag& a, const Mag& b) {
    if (a.size() != b.size()) return a.size() < b.size() ? -1 : 1;
    for (std::size_t i = a.size(); i-- > 0;) {
        if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
    }
    return 0;
}

Mag AddMag(const Mag& a, const Mag& b) {
    const std::size_t count = a.size() > b.size() ? a.size() : b.size();
    Mag r;
    r.reserve(count + 1);
    std::uint64_t carry = 0;
    for (std::size_t i = 0; i < count; i++) {
        const unsigned __int128 sum = static_cast<unsigned __int128>(i < a.size() ? a[i] : 0) + (i < b.size() ? b[i] : 0) + carry;
        r.push_back(static_cast<std::uint64_t>(sum));
        carry = static_cast<std::uint64_t>(sum >> 64);
    }
    if (carry) r.push_back(carry);
    return r;
}

Mag SubMag(const Mag& a, const Mag& b) {
    Mag r(a.size());
    std::uint64_t borrow = 0;
    for (std::size_t i = 0; i < a.size(); i++) {
        const std::uint64_t x = a[i];
        const std::uint64_t y = i < b.size() ? b[i] : 0;
        const std::uint64_t diff = x - y;
        const std::uint64_t first = x < y;
        r[i] = diff - borrow;
        borrow = first | (diff < borrow);
    }
    Trim(r);
    return r;
}

Mag MulMag(const Mag& a, const Mag& b) {
    if (a.empty() || b.empty()) return {};
    Mag r(a.size() + b.size(), 0);
    for (std::size_t i = 0; i < a.size(); i++) {
        std::uint64_t carry = 0;
        for (std::size_t j = 0; j < b.size(); j++) {
            const unsigned __int128 product = static_cast<unsigned __int128>(a[i]) * b[j] + r[i + j] + carry;
            r[i + j] = static_cast<std::uint64_t>(product);
            carry = static_cast<std::uint64_t>(product >> 64);
        }
        r[i + b.size()] = carry;
    }
    Trim(r);
    return r;
}

std::size_t BitLength(const Mag& m) {
    if (m.empty()) return 0;
    return (m.size() - 1) * 64 + std::bit_width(m.back());
}

Mag ShiftLeft(const Mag& m, std::size_t bits) {
    if (m.empty()) return {};
    const std::size_t words = bits / 64;
    const unsigned rest = static_cast<unsigned>(bits % 64);
    Mag r(m.size() + words + 1, 0);
    for (std::size_t i = 0; i < m.size(); i++) {
        r[i + words] |= m[i] << rest;
        if (rest) r[i + words + 1] |= m[i] >> (64 - rest);
    }
    Trim(r);
    return r;
}

void ShiftRightOne(Mag& m) {
    for (std::size_t i = 0; i < m.size(); i++) {
        m[i] >>= 1;
        if (i + 1 < m.size()) m[i] |= m[i + 1] << 63;
    }
    Trim(m);
}

void DivMod(const Mag& a, const Mag& b, Mag& quotient, Mag& remainder) {
    remainder = a;
    quotient.clear();
    const std::size_t aBits = BitLength(a);
    const std::size_t bBits = BitLength(b);
    if (aBits < bBits) return;
    const std::size_t shift = aBits - bBits;
    Mag divisor = ShiftLeft(b, shift);
    quotient.assign(shift / 64 + 1, 0);
    for (std::size_t s = shift + 1; s-- > 0;) {
        if (Compare(remainder, divisor) >= 0) {
            remainder = SubMag(remainder, divisor);
            quotient[s / 64] |= std::uint64_t(1) << (s % 64);
        }
        ShiftRightOne(divisor);
    }
    Trim(quotient);
}

Int AddSigned(const Int& x, const Int& y) {
    Int r;
    if (x.neg == y.neg) {
        r.mag = AddMag(x.mag, y.mag);
        r.neg = x.neg;
    } else {
        const int order = Compare(x.mag, y.mag);
        if (order > 0) {
            r.mag = SubMag(x.mag, y.mag);
            r.neg = x.neg;
        } else if (order < 0) {
            r.mag = SubMag(y.mag, x.mag);
            r.neg = y.neg;
        }
    }
    if (r.mag.empty()) r.neg = false;
    return r;
}

bool InverseMod(const Int& a, const Mag& n, Mag& out) {
    if (n.size() == 1 && n[0] == 1) {
        out.clear();
        return true;
    }
    Mag quotient;
    Mag r1;
    DivMod(a.mag, n, quotient, r1);
    if (a.neg && !r1.empty()) r1 = SubMag(n, r1);
    Mag r0 = n;
    Int t0;
    Int t1;
    t1.mag = {1};
    while (!r1.empty()) {
        Mag remainder;
        DivMod(r0, r1, quotient, remainder);
        Int scaled;
        scaled.mag = MulMag(quotient, t1.mag);
        scaled.neg = !t1.neg && !scaled.mag.empty();
        Int t2 = AddSigned(t0, scaled);
        r0 = std::move(r1);
        r1 = std::move(remainder);
        t0 = std::move(t1);
        t1 = std::move(t2);
    }
    if (r0.size() != 1 || r0[0] != 1) return false;
    out = t0.neg ? SubMag(n, t0.mag) : t0.mag;
    return true;
}

Bignum* Checked(Bignum* value, const char* function) {
    if (!value) throw std::invalid_argument(std::string(function) + ": null BIGNUM");
    return value;
}

const Bignum* Checked(const Bignum* value, const char* function) {
    if (!value) throw std::invalid_argument(std::string(function) + ": null BIGNUM");
    return value;
}

bool CopyInFaulting(void* dst, const void* src, std::size_t bytes, const char* caller) {
    const int savedErrno = errno;
    const bool ok = GuestCopyIn_nid_no_patch(dst, src, bytes);
    errno = savedErrno;
    if (!ok) GuestFault_nid_no_patch(caller);
    return ok;
}

bool CopyOutFaulting(void* dst, const void* src, std::size_t bytes, const char* caller) {
    const int savedErrno = errno;
    const bool ok = GuestCopyOut_nid_no_patch(dst, src, bytes);
    errno = savedErrno;
    if (!ok) GuestFault_nid_no_patch(caller);
    return ok;
}

Int Load(const Bignum* bn, const char* caller) {
    Bignum local{};
    CopyInFaulting(&local, bn, sizeof(local), caller);
    Int r;
    if (local.top > 0) {
        if (!local.d) GuestFault_nid_no_patch(caller);
        const std::size_t count = static_cast<std::size_t>(local.top);
        r.mag.resize(count);
        CopyInFaulting(r.mag.data(), local.d, count * sizeof(std::uint64_t), caller);
    }
    Trim(r.mag);
    r.neg = local.neg && !r.mag.empty();
    return r;
}

bool Store(Bignum* bn, const Mag& m, bool neg) {
    Bignum local{};
    if (!GuestCopyIn_nid_no_patch(&local, bn, sizeof(local))) GuestFault_nid_no_patch(__func__);
    if (m.empty()) {
        local.top = 0;
        local.neg = 0;
        if (!GuestCopyOut_nid_no_patch(bn, &local, sizeof(local))) GuestFault_nid_no_patch(__func__);
        return true;
    }
    const std::size_t count = m.size();
    std::uint64_t* previous = nullptr;
    std::uint64_t* allocated = nullptr;
    if (!local.d || static_cast<std::size_t>(local.dmax) < count) {
        if (local.flags & FlagStaticData) return false;
        if (count > 0x7FFFFFFF) return false;
        allocated = static_cast<std::uint64_t*>(calloc_nid_postfix(count, sizeof(std::uint64_t)));
        if (!allocated) return false;
        previous = local.d;
        local.d = allocated;
        local.dmax = static_cast<int>(count);
    }
    std::vector<std::uint64_t> limbs(static_cast<std::size_t>(local.dmax), 0);
    for (std::size_t i = 0; i < count; i++) limbs[i] = m[i];
    if (!limbs.empty() && !GuestCopyOut_nid_no_patch(local.d, limbs.data(), limbs.size() * sizeof(std::uint64_t))) {
        if (allocated) free_nid_postfix(allocated);
        GuestFault_nid_no_patch(__func__);
    }
    local.top = static_cast<int>(count);
    local.neg = neg ? 1 : 0;
    if (!GuestCopyOut_nid_no_patch(bn, &local, sizeof(local))) {
        if (allocated) free_nid_postfix(allocated);
        GuestFault_nid_no_patch(__func__);
    }
    if (previous) free_nid_postfix(previous);
    return true;
}

Bignum* NewBignum() {
    auto* bn = static_cast<Bignum*>(calloc_nid_postfix(1, sizeof(Bignum)));
    if (bn) bn->flags = FlagMalloced;
    return bn;
}

void FreeBignum(Bignum* bn) {
    if (!bn) return;
    Bignum local{};
    CopyInFaulting(&local, bn, sizeof(local), "BN_free_nid_postfix");
    if (local.d && !(local.flags & FlagStaticData)) free_nid_postfix(local.d);
    if (local.flags & FlagMalloced) {
        free_nid_postfix(bn);
    } else {
        std::uint64_t* const nullLimbs = nullptr;
        CopyOutFaulting(&bn->d, &nullLimbs, sizeof(nullLimbs), "BN_free_nid_postfix");
    }
}

template <typename TAction>
bool FillBignum(Bignum* target, bool owned, TAction action) {
    try {
        return action();
    } catch (...) {
        if (owned) {
            try { FreeBignum(target); } catch (...) {}
        }
        throw;
    }
}

int HexValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

void CopyGuestInPreservingErrno(void* hostValue, const void* guestAddress, std::size_t bytes, const char* caller) {
    const int savedErrno = errno;
    const bool ok = GuestCopyIn_nid_no_patch(hostValue, guestAddress, bytes);
    errno = savedErrno;
    if (!ok) NotImplementedAt_nid_no_patch(caller, __FILE__, __LINE__);
}

void CopyGuestOutPreservingErrno(void* guestAddress, const void* hostValue, std::size_t bytes, const char* caller) {
    const int savedErrno = errno;
    const bool ok = GuestCopyOut_nid_no_patch(guestAddress, hostValue, bytes);
    errno = savedErrno;
    if (!ok) NotImplementedAt_nid_no_patch(caller, __FILE__, __LINE__);
}

void RequireGuestWritablePreservingErrno(void* guestAddress, std::size_t bytes, const char* caller) {
    const int savedErrno = errno;
    bool ok = false;
    {
        const GuestArena::HostWrite write(guestAddress, bytes);
        ok = write.Open() && GuestWritable_nid_no_patch(guestAddress, bytes);
    }
    errno = savedErrno;
    if (!ok) NotImplementedAt_nid_no_patch(caller, __FILE__, __LINE__);
}

std::string CopyGuestHexDigits(const char* guestAddress, std::size_t limit, const char* caller) {
    std::string digits;
    char chunk[GuestChunkBytes];
    auto address = reinterpret_cast<std::uintptr_t>(guestAddress);
    for (;;) {
        const std::size_t count = GuestChunkBytes - address % GuestChunkBytes;
        CopyGuestInPreservingErrno(chunk, reinterpret_cast<const void*>(address), count, caller);
        for (std::size_t i = 0; i < count; i++) {
            if (HexValue(chunk[i]) < 0 || digits.size() > limit) return digits;
            digits.push_back(chunk[i]);
        }
        if (count > UINTPTR_MAX - address) NotImplementedAt_nid_no_patch(caller, __FILE__, __LINE__);
        address += count;
    }
}

template <typename TVisit>
bool VisitGuestLimbsFromTop(const std::uint64_t* guestLimbs, std::size_t count, const char* caller, TVisit visit) {
    constexpr std::size_t chunkLimbs = GuestChunkBytes / sizeof(std::uint64_t);
    const auto base = reinterpret_cast<std::uintptr_t>(guestLimbs);
    if (count > (UINTPTR_MAX - base) / sizeof(std::uint64_t)) NotImplementedAt_nid_no_patch(caller, __FILE__, __LINE__);
    std::uint64_t chunk[chunkLimbs];
    for (std::size_t end = count; end > 0;) {
        const std::size_t n = end < chunkLimbs ? end : chunkLimbs;
        end -= n;
        CopyGuestInPreservingErrno(chunk, reinterpret_cast<const void*>(base + end * sizeof(std::uint64_t)), n * sizeof(std::uint64_t), caller);
        for (std::size_t i = n; i-- > 0;) {
            if (!visit(chunk[i])) return false;
        }
    }
    return true;
}

bool ApplyWord(Bignum* a, std::uint64_t w, bool subtract, const char* caller) {
    if (!w) return true;
    Int word;
    if (w) word.mag = {w};
    word.neg = subtract && w;
    const Int sum = AddSigned(Load(a, caller), word);
    return Store(a, sum.mag, sum.neg);
}
}

extern "C" {
Bignum* APS5_VABI BN_new_nid_postfix(void) {
    return NewBignum();
}

void APS5_VABI BN_free_nid_postfix(Bignum* a) {
    FreeBignum(a);
}

BignumContext* APS5_VABI BN_CTX_new_nid_postfix(void) {
    return new (std::nothrow) BignumContext();
}

void APS5_VABI BN_CTX_free_nid_postfix(BignumContext* ctx) {
    delete ctx;
}

void APS5_VABI BN_CTX_start_nid_postfix(BignumContext* ctx) {
    if (!ctx) GuestFault_nid_no_patch(__func__);
    ctx->marks.push_back(0);
}

void APS5_VABI BN_CTX_end_nid_postfix(BignumContext* ctx) {
    if (!ctx) GuestFault_nid_no_patch(__func__);
    if (!ctx->marks.empty()) ctx->marks.pop_back();
}

Bignum* LibreSslBinToBignum_nid_no_patch(const unsigned char* s, int len, Bignum* ret) {
    if (len < 0) return nullptr;
    if (len > 0 && !s) throw std::invalid_argument("BN_bin2bn_nid_postfix: null input");
    Bignum* target = ret ? ret : NewBignum();
    if (!target) return nullptr;
    if (len == 0) {
        const int zero = 0;
        CopyOutFaulting(&target->top, &zero, sizeof(zero), "BN_bin2bn_nid_postfix");
        return target;
    }
    const bool stored = FillBignum(target, ret == nullptr, [&] {
        std::vector<unsigned char> bytes(static_cast<std::size_t>(len));
        CopyGuestInPreservingErrno(bytes.data(), s, bytes.size(), "BN_bin2bn_nid_postfix");
        Mag m((static_cast<std::size_t>(len) + 7) / 8, 0);
        for (int i = 0; i < len; i++) {
            const std::size_t bit = static_cast<std::size_t>(len - 1 - i);
            m[bit / 8] |= static_cast<std::uint64_t>(bytes[i]) << (bit % 8 * 8);
        }
        Trim(m);
        return Store(target, m, false);
    });
    if (!stored) {
        if (!ret) FreeBignum(target);
        return nullptr;
    }
    return target;
}

Bignum* APS5_VABI BN_bin2bn_nid_postfix(const unsigned char* s, int len, Bignum* ret) {
    return LibreSslBinToBignum_nid_no_patch(s, len, ret);
}

int APS5_VABI BN_num_bits_nid_postfix(const Bignum* a) {
    return static_cast<int>(BitLength(Load(Checked(a, __func__), __func__).mag));
}

int APS5_VABI BN_bn2bin_nid_postfix(const Bignum* a, unsigned char* to) {
    const Mag m = Load(Checked(a, __func__), __func__).mag;
    const std::size_t length = (BitLength(m) + 7) / 8;
    if (length && !to) throw std::invalid_argument(std::string(__func__) + ": null output");
    std::vector<unsigned char> bytes(length);
    for (std::size_t i = 0; i < length; i++) {
        const std::size_t bit = length - 1 - i;
        bytes[i] = static_cast<unsigned char>(m[bit / 8] >> (bit % 8 * 8));
    }
    CopyGuestOutPreservingErrno(to, bytes.data(), length, __func__);
    return static_cast<int>(length);
}

int LibreSslHexToBignum_nid_no_patch(Bignum** a, const char* str) {
    if (!str) return 0;
    char first = 0;
    CopyGuestInPreservingErrno(&first, str, sizeof(first), "BN_hex2bn_nid_postfix");
    if (!first) return 0;
    const bool negative = first == '-';
    const std::string digits = CopyGuestHexDigits(str + negative, 0x7FFFFFFF / 4, "BN_hex2bn_nid_postfix");
    const std::size_t count = digits.size();
    if (count > 0x7FFFFFFF / 4) return 0;
    const int consumed = static_cast<int>(count + negative);
    if (!a) return consumed;
    Bignum* existing = nullptr;
    CopyGuestInPreservingErrno(&existing, a, sizeof(existing), "BN_hex2bn_nid_postfix");
    RequireGuestWritablePreservingErrno(a, sizeof(existing), "BN_hex2bn_nid_postfix");
    Mag m((count + 15) / 16, 0);
    for (std::size_t i = 0; i < count; i++) {
        const std::size_t nibble = count - 1 - i;
        m[nibble / 16] |= static_cast<std::uint64_t>(HexValue(digits[i])) << (nibble % 16 * 4);
    }
    Trim(m);
    const bool owned = existing == nullptr;
    Bignum* target = owned ? NewBignum() : existing;
    if (!target) return 0;
    if (!FillBignum(target, owned, [&] { return Store(target, m, negative); })) {
        if (owned) FreeBignum(target);
        return 0;
    }
    try {
        const int negValue = negative ? 1 : 0;
        CopyOutFaulting(&target->neg, &negValue, sizeof(negValue), "BN_hex2bn_nid_postfix");
        CopyGuestOutPreservingErrno(a, &target, sizeof(target), "BN_hex2bn_nid_postfix");
    } catch (...) {
        if (owned) FreeBignum(target);
        throw;
    }
    return consumed;
}

int APS5_VABI BN_hex2bn_nid_postfix(Bignum** a, const char* str) {
    return LibreSslHexToBignum_nid_no_patch(a, str);
}

int APS5_VABI BN_set_word_nid_postfix(Bignum* a, std::uint64_t w) {
    Checked(a, __func__);
    Mag m;
    if (w) m = {w};
    return Store(a, m, false);
}

int APS5_VABI BN_add_word_nid_postfix(Bignum* a, std::uint64_t w) {
    return ApplyWord(Checked(a, __func__), w, false, __func__);
}

int APS5_VABI BN_sub_word_nid_postfix(Bignum* a, std::uint64_t w) {
    return ApplyWord(Checked(a, __func__), w, true, __func__);
}

int APS5_VABI BN_mul_nid_postfix(Bignum* r, const Bignum* a, const Bignum* b, BignumContext*) {
    Checked(r, __func__);
    const Int x = Load(Checked(a, __func__), __func__);
    const Int y = Load(Checked(b, __func__), __func__);
    const Mag product = MulMag(x.mag, y.mag);
    return Store(r, product, x.neg != y.neg);
}

int APS5_VABI BN_print_nid_postfix(LibreSsl::Bio* bio, const Bignum* a) {
    static constexpr char digits[] = "0123456789ABCDEF";
    Checked(a, __func__);
    Bignum value{};
    CopyGuestInPreservingErrno(&value, a, sizeof(value), __func__);
    const std::size_t count = value.top > 0 ? static_cast<std::size_t>(value.top) : 0;
    VisitGuestLimbsFromTop(value.d, count, __func__, [](std::uint64_t) { return true; });
    if (value.neg && LibreSslBioWrite_nid_no_patch(bio, "-", 1) != 1) return 0;
    if (value.top == 0 && LibreSslBioWrite_nid_no_patch(bio, "0", 1) != 1) return 0;
    bool started = false;
    return VisitGuestLimbsFromTop(value.d, count, __func__, [&](std::uint64_t limb) {
        for (int shift = 60; shift >= 0; shift -= 4) {
            const int digit = static_cast<int>(limb >> shift) & 15;
            if (!started && digit == 0) continue;
            if (LibreSslBioWrite_nid_no_patch(bio, &digits[digit], 1) != 1) return false;
            started = true;
        }
        return true;
    }) ? 1 : 0;
}

Bignum* APS5_VABI BN_mod_inverse_nid_postfix(Bignum* r, const Bignum* a, const Bignum* n, BignumContext*) {
    const Int value = Load(Checked(a, __func__), __func__);
    const Int modulus = Load(Checked(n, __func__), __func__);
    if (modulus.mag.empty()) {
        LibreSslPutError_nid_no_patch(3, 0xfff, 103);
        return nullptr;
    }
    Mag inverse;
    if (!InverseMod(value, modulus.mag, inverse)) {
        LibreSslPutError_nid_no_patch(3, 0xfff, 108);
        return nullptr;
    }
    Bignum* target = r ? r : NewBignum();
    if (!target) return nullptr;
    if (!FillBignum(target, r == nullptr, [&] { return Store(target, inverse, false); })) {
        if (!r) FreeBignum(target);
        return nullptr;
    }
    return target;
}
}
