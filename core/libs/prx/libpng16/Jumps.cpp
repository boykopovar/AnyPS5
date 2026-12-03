#include "prx/libpng16/include/Exports.hpp"
#include <map>
#include <mutex>

namespace {

std::mutex jumpsLock;
std::map<const void*, GuestPngLongjmp> guestJumps;

void ForwardLongjmp(jmp_buf environment, int value) {
    GuestPngLongjmp guestLongjmp;
    {
        const std::lock_guard<std::mutex> guard(jumpsLock);
        guestLongjmp = guestJumps.at(static_cast<const void*>(environment));
    }
    guestLongjmp(environment, value);
}

}

extern "C" {

jmp_buf* APS5_VABI png_set_longjmp_fn_nid_postfix(png_structrp png_ptr, GuestPngLongjmp longjmpFn, size_t jmpBufSize) {
    jmp_buf* environment = png_set_longjmp_fn(png_ptr, longjmpFn == nullptr ? nullptr : ForwardLongjmp, jmpBufSize);
    if (environment != nullptr && longjmpFn != nullptr) {
        const std::lock_guard<std::mutex> guard(jumpsLock);
        guestJumps[static_cast<const void*>(*environment)] = longjmpFn;
    }
    return environment;
}

}
