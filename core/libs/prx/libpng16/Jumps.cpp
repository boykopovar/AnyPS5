#include "prx/libpng16/include/Exports.hpp"
#include <cstdint>
#include <cstdlib>
#include <map>
#include <mutex>
#include <new>
#include <png.h>

namespace {

struct GuestJump {
    const void* environment;
    GuestPngLongjmp function;
    std::size_t size;
    std::uint64_t generation;
};

using GuestJumps = std::map<png_const_structp, GuestJump>;

std::mutex jumpsLock;
GuestJumps guestJumps;
std::uint64_t jumpGenerations = 0;

void ForwardLongjmp(jmp_buf environment, int value) {
    GuestPngLongjmp guestLongjmp = nullptr;
    {
        const std::lock_guard<std::mutex> guard(jumpsLock);
        for (const auto& entry : guestJumps)
            if (entry.second.environment == static_cast<const void*>(environment)) guestLongjmp = entry.second.function;
    }
    if (guestLongjmp == nullptr) std::abort();
    guestLongjmp(environment, value);
}

std::uint64_t Generation(png_structpp png) {
    if (png == nullptr) return 0;
    const std::lock_guard<std::mutex> guard(jumpsLock);
    const auto entry = guestJumps.find(*png);
    return entry == guestJumps.end() ? 0 : entry->second.generation;
}

void Release(png_const_structp png, std::uint64_t generation) {
    const std::lock_guard<std::mutex> guard(jumpsLock);
    const auto entry = guestJumps.find(png);
    if (entry != guestJumps.end() && entry->second.generation == generation) guestJumps.erase(entry);
}

}

void GuestPngForgetJump_nid_no_patch(const void* png) {
    const std::lock_guard<std::mutex> guard(jumpsLock);
    guestJumps.erase(static_cast<png_const_structp>(png));
}

std::size_t GuestPngJumpCount_nid_no_patch() {
    const std::lock_guard<std::mutex> guard(jumpsLock);
    return guestJumps.size();
}

extern "C" {

jmp_buf* APS5_VABI png_set_longjmp_fn_nid_postfix(png_structp png_ptr, GuestPngLongjmp longjmpFn, std::size_t jmpBufSize) {
    if (png_ptr == nullptr) return nullptr;
    bool repeated = false;
    bool sizeChanged = false;
    try {
        const std::lock_guard<std::mutex> guard(jumpsLock);
        const auto [entry, inserted] = guestJumps.try_emplace(png_ptr, GuestJump{nullptr, nullptr, jmpBufSize, 0});
        if (inserted) entry->second.generation = ++jumpGenerations;
        repeated = !inserted && entry->second.environment != nullptr;
        if (!repeated) entry->second.size = jmpBufSize;
        sizeChanged = entry->second.size != jmpBufSize;
    } catch (const std::bad_alloc&) {
        return nullptr;
    }
    if (sizeChanged) {
        png_warning(png_ptr, "Application jmp_buf size changed");
        return nullptr;
    }
    const std::size_t libpngSize = repeated && jmpBufSize <= sizeof(jmp_buf) ? sizeof(jmp_buf) : jmpBufSize;
    jmp_buf* environment = png_set_longjmp_fn(png_ptr, longjmpFn == nullptr ? nullptr : ForwardLongjmp, libpngSize);
    const std::lock_guard<std::mutex> guard(jumpsLock);
    if (environment != nullptr) {
        GuestJump& jump = guestJumps.at(png_ptr);
        jump.environment = static_cast<const void*>(*environment);
        jump.function = longjmpFn;
    } else if (!repeated) {
        guestJumps.erase(png_ptr);
    }
    return environment;
}

void APS5_VABI png_destroy_read_struct_nid_postfix(png_structpp png_ptr_ptr, png_infopp info_ptr_ptr, png_infopp end_info_ptr_ptr) {
    const png_const_structp png = png_ptr_ptr == nullptr ? nullptr : *png_ptr_ptr;
    const std::uint64_t generation = Generation(png_ptr_ptr);
    png_destroy_read_struct(png_ptr_ptr, info_ptr_ptr, end_info_ptr_ptr);
    Release(png, generation);
}

void APS5_VABI png_destroy_write_struct_nid_postfix(png_structpp png_ptr_ptr, png_infopp info_ptr_ptr) {
    const png_const_structp png = png_ptr_ptr == nullptr ? nullptr : *png_ptr_ptr;
    const std::uint64_t generation = Generation(png_ptr_ptr);
    png_destroy_write_struct(png_ptr_ptr, info_ptr_ptr);
    Release(png, generation);
}

}
