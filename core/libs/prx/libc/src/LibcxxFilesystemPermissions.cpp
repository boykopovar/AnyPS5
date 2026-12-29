//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
// https://github.com/llvm/llvm-project/blob/6009708b4367171ccdbf4b5905cb6a803753fe18/libcxx/src/filesystem/operations.cpp

#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/LibcxxFilesystem.hpp"

#include <cstdint>

namespace {

using LibcxxFilesystem::ErrorReporter;
using LibcxxFilesystem::FileType;
using LibcxxFilesystem::Kernel;

constexpr std::uint32_t KernelErrnoMask = 0xffffu;
constexpr std::uint32_t PermissionMask = 07777;
constexpr std::uint8_t OptionAdd = 2;
constexpr std::uint8_t OptionRemove = 4;
constexpr std::uint8_t OptionNoFollow = 8;

}

extern "C" {

void APS5_VABI _ZNSt3__14__fs10filesystem13__permissionsERKNS1_4pathENS1_5permsENS1_12perm_optionsEPNS_10error_codeE_nid_postfix(const void* path, std::uint32_t permissions, std::uint8_t options, void* error) {
    const auto target = LibcxxFilesystem::ReadPath(path, __func__).text;
    const ErrorReporter reporter(__func__, "permissions", error, &target);
    const bool follow = (options & OptionNoFollow) == 0;
    const bool add = (options & OptionAdd) != 0;
    const bool remove = (options & OptionRemove) != 0;
    std::uint32_t mode = permissions & PermissionMask;
    if (!follow || add || remove) {
        const auto attributes = follow ? LibcxxFilesystem::Inspect(target) : LibcxxFilesystem::InspectLink(target);
        if (attributes.error != 0) {
            reporter.Report(attributes.error);
            return;
        }
        if (attributes.type == FileType::Symlink) NotImplemented_nid_no_patch("std::filesystem::permissions: changing a symbolic link");
        const std::uint32_t current = attributes.stat.st_mode & PermissionMask;
        if (add) mode |= current;
        else if (remove) mode = current & ~mode;
    }
    const int result = Kernel().chmod(target.c_str(), static_cast<std::uint16_t>(mode));
    if (result == 0) return;
    const int failure = static_cast<int>(static_cast<std::uint32_t>(result) & KernelErrnoMask);
    *__error_nid_postfix() = failure;
    reporter.Report(failure);
}

}
