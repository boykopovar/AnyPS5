//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
// https://github.com/llvm/llvm-project/blob/6009708b4367171ccdbf4b5905cb6a803753fe18/libcxx/src/filesystem/file_status.h

#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/LibcxxFilesystem.hpp"

#include <stdexcept>

namespace LibcxxFilesystem {

FileType TypeOfMode(std::uint16_t mode) {
    switch (mode & 0170000) {
        case 0010000: return FileType::Fifo;
        case 0020000: return FileType::Character;
        case 0040000: return FileType::Directory;
        case 0060000: return FileType::Block;
        case 0100000: return FileType::Regular;
        case 0120000: return FileType::Symlink;
        case 0140000: return FileType::Socket;
        default: return FileType::Unknown;
    }
}

}

namespace {

using LibcxxFilesystem::Attributes;
using LibcxxFilesystem::FileType;

constexpr int NoSuchFile = 2;
constexpr int NotDirectory = 20;

Attributes InspectWith(int (APS5_VABI* status)(const char*, FileStat*), const std::string& path) {
    Attributes attributes;
    if (status(path.c_str(), &attributes.stat) == 0) {
        attributes.type = LibcxxFilesystem::TypeOfMode(attributes.stat.st_mode);
        return attributes;
    }
    attributes.error = *__error_nid_postfix();
    if (attributes.error == NoSuchFile || attributes.error == NotDirectory) attributes.type = FileType::NotFound;
    return attributes;
}

}

namespace LibcxxFilesystem {

const FilesystemForwards_nid_no_patch& Kernel() {
    const auto* forwards = RegisteredFilesystemForwards_nid_no_patch();
    if (forwards == nullptr) throw std::runtime_error("libc++ filesystem: libkernel filesystem calls are not registered");
    return *forwards;
}

Attributes Inspect(const std::string& path) {
    return InspectWith(Kernel().posixStat, path);
}

Attributes InspectLink(const std::string& path) {
    return InspectWith(Kernel().posixLstat, path);
}

}
