#include "prx/libSceFont/include/Api.hpp"
// SPDX-FileCopyrightText: Copyright 2024 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "prx/libc/include/General.hpp"

#include <cstdint>

#pragma GCC visibility push(default)

extern "C" {

int APS5_VABI sceFontControl(std::int32_t command, void* object, std::uintptr_t argument) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

}

#pragma GCC visibility pop
