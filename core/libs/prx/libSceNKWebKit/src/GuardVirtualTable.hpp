#pragma once

#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"

#include <array>
#include <cstddef>
#include <string>
#include <utility>

namespace NKWebKit::Dom {

using VirtualFunction = void (APS5_VABI*)();

[[noreturn]] inline void StopAtVirtualFunction(const char* className, std::size_t slot) {
    NotImplemented_nid_no_patch((std::string(className) + " virtual function " + std::to_string(slot)).c_str());
}

template <const auto& className, std::size_t slot>
void APS5_VABI MissingVirtualFunction() {
    StopAtVirtualFunction(className, slot);
}

template <const auto& className, std::size_t firstSlot, std::size_t... offsets>
constexpr std::array<VirtualFunction, sizeof...(offsets)> MissingVirtualFunctions(std::index_sequence<offsets...>) {
    return {MissingVirtualFunction<className, firstSlot + offsets>...};
}

template <const auto& className, std::size_t slotCount>
const void* GuardVirtualTable() {
    static constinit const auto table = MissingVirtualFunctions<className, 0>(std::make_index_sequence<slotCount>());
    return &table;
}

}
