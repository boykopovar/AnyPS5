#include "prx/libSceLibreSsl3/include/Api.hpp"
#include "prx/libc/include/General.hpp"

#include <cerrno>
#include <cstddef>
#include <stdexcept>

namespace {

void CopyIn(void* destination, const void* source, std::size_t bytes) {
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    if (!copied) throw std::invalid_argument("BN_hex2bn: unreadable guest memory");
}

void StoreZero(int* field) {
    const int zero = 0;
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(field, &zero, sizeof(zero));
    errno = savedErrno;
    if (!copied) throw std::invalid_argument("BN_hex2bn: unwritable BIGNUM");
}

Bignum* Target(Bignum** number) {
    Bignum* target = nullptr;
    CopyIn(&target, number, sizeof(target));
    return target;
}

}

extern "C" int APS5_VABI BN_hex2bn_nid_disambig1_nid_postfix(Bignum** number, const char* text) {
    if (number) {
        if (Bignum* const existing = Target(number)) {
            StoreZero(&existing->neg);
            StoreZero(&existing->top);
        }
    }
    const int consumed = LibreSslHexToBignum_nid_no_patch(number, text);
    if (number) {
        if (Bignum* const result = Target(number)) {
            int top = 0;
            CopyIn(&top, &result->top, sizeof(top));
            if (top == 0) StoreZero(&result->neg);
        }
    }
    return consumed;
}
