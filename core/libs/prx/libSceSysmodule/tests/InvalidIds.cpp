#include "prx/libSceSysmodule/include/Api.hpp"
#include "prx/libSceSysmodule/include/InventoryExports.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdint>
#include <cstdlib>
#include <initializer_list>
#include <stdexcept>

namespace {

constexpr int kInvalidValue = static_cast<int>(0x805A1000);
constexpr int kUnloaded = static_cast<int>(0x805A1001);

void Require(bool value) { if (!value) std::abort(); }

void CheckInternalIdRejected(std::uint32_t id) {
    Require(sceSysmoduleIsLoadedInternal(id) == kInvalidValue);
    Require(sceSysmoduleLoadModuleInternal(id) == kInvalidValue);
    Require(sceSysmoduleIsLoadedInternal(id) == kInvalidValue);
    Require(sceSysmoduleUnloadModuleInternal(id) == kInvalidValue);
}

void CheckWithArgInventory() {
    int res = -1;
    Require(libSceSysmoduleUnknown_kMn8gDsKp9Y_nid_no_patch(0u, 0u, nullptr, 0u, &res) == kInvalidValue);
    Require(libSceSysmoduleUnknown_6XFxHG0KhBg_nid_no_patch(0u, 0u, nullptr, 0u, &res) == kInvalidValue);
    Require(libSceSysmoduleUnknown_kMn8gDsKp9Y_nid_no_patch(0x80000000u, 0u, nullptr, 0u, &res) == kInvalidValue);
    Require(libSceSysmoduleUnknown_6XFxHG0KhBg_nid_no_patch(0x80000000u, 0u, nullptr, 0u, &res) == kInvalidValue);
    Require(libSceSysmoduleUnknown_kMn8gDsKp9Y_nid_no_patch(0x80000001u, 0u, nullptr, 1u, &res) == kInvalidValue);
    Require(libSceSysmoduleUnknown_6XFxHG0KhBg_nid_no_patch(0x80000001u, 0u, nullptr, 1u, &res) == kInvalidValue);
    Require(libSceSysmoduleUnknown_kMn8gDsKp9Y_nid_no_patch(0x8000ffffu, 0u, nullptr, 0u, &res) == kInvalidValue);
    Require(libSceSysmoduleUnknown_6XFxHG0KhBg_nid_no_patch(0x8000ffffu, 0u, nullptr, 0u, &res) == kInvalidValue);
    Require(libSceSysmoduleUnknown_kMn8gDsKp9Y_nid_no_patch(0x80ffff00u, 0u, nullptr, 0u, &res) == kInvalidValue);
    Require(libSceSysmoduleUnknown_6XFxHG0KhBg_nid_no_patch(0x80ffff00u, 0u, nullptr, 0u, &res) == kInvalidValue);
    Require(res == -1);
    Require(libSceSysmoduleUnknown_6XFxHG0KhBg_nid_no_patch(0x80000001u, 0u, nullptr, 0u, &res) == kUnloaded);
    Require(libSceSysmoduleUnknown_kMn8gDsKp9Y_nid_no_patch(0x80000001u, 0u, nullptr, 0u, &res) == 0);
    Require(res == 0);
    Require(sceSysmoduleIsLoadedInternal(0x80000001u) == 0);
    res = -1;
    Require(libSceSysmoduleUnknown_6XFxHG0KhBg_nid_no_patch(0x80000001u, 0u, nullptr, 0u, &res) == 0);
    Require(res == 0);
    Require(sceSysmoduleIsLoadedInternal(0x80000001u) == kUnloaded);
    res = -1;
    Require(libSceSysmoduleUnknown_kMn8gDsKp9Y_nid_no_patch(0x800000c4u, 0u, nullptr, 0u, &res) == kInvalidValue);
    Require(libSceSysmoduleUnknown_6XFxHG0KhBg_nid_no_patch(0x800000c4u, 0u, nullptr, 0u, &res) == kInvalidValue);
    Require(res == -1);
    Require(libSceSysmoduleUnknown_kMn8gDsKp9Y_nid_no_patch(0x80000003u, 0u, nullptr, 0u, &res) == 0);
    Require(res == 0);
    res = -1;
    Require(libSceSysmoduleUnknown_6XFxHG0KhBg_nid_no_patch(0x80000003u, 0u, nullptr, 0u, &res) == 0);
    Require(res == 0);
}

void CheckMeasuredIsLoadedInternalIds() {
    for (const std::uint32_t id : {0x80000081u, 0x800000ffu, 0x80000100u, 0x80000200u, 0x80001000u}) {
        Require(sceSysmoduleIsLoadedInternal(id) == kInvalidValue);
    }
    for (const std::uint32_t id : {0x800000c2u, 0x800000c5u}) {
        Require(sceSysmoduleIsLoadedInternal(id) == kUnloaded);
    }
    for (const std::uint32_t id : {0x80000300u, 0x800010c3u}) {
        bool threw = false;
        try {
            sceSysmoduleIsLoadedInternal(id);
        } catch (const std::runtime_error&) {
            threw = true;
        }
        Require(threw);
    }
}

} // namespace

int main() {
    CheckMeasuredIsLoadedInternalIds();
    CheckInternalIdRejected(0x80ffff00);
    CheckInternalIdRejected(0x8000ffff);
    Require(sceSysmoduleIsLoadedInternal(0x00ffffff) == kInvalidValue);

    CheckWithArgInventory();
}
