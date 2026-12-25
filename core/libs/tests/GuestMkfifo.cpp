#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/File/include/File.hpp"
#include "prx/libkernel/File/include/FileFlags.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <filesystem>
#include <source_location>
#include <string>
#include <sys/stat.h>
#ifndef _WIN32
#include <fcntl.h>
#include <unistd.h>
#endif

static void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "GuestMkfifo.cpp:%u: requirement failed\n", location.line());
    std::abort();
}

int main(int argc, char** argv) {
    Require(argc == 2);
    const std::filesystem::path base = argv[1];
    std::filesystem::remove_all(base);
    Require(std::filesystem::create_directory(base));
#ifdef _WIN32
    bool notImplemented = false;
    try {
        mkfifo_nid_postfix((base / "pipe").string().c_str(), 0600);
    } catch (const std::runtime_error&) {
        notImplemented = true;
    }
    Require(notImplemented);
    std::filesystem::remove_all(base);
    return 0;
#else

    const std::string fifo = (base / "pipe").string();
    Require(mkfifo_nid_postfix(fifo.c_str(), 0600) == 0);
    struct stat status{};
    Require(::stat(fifo.c_str(), &status) == 0 && S_ISFIFO(status.st_mode));

    *__error_nid_postfix() = 0;
    Require(mkfifo_nid_postfix(fifo.c_str(), 0600) != 0 && *__error_nid_postfix() == 17);

    const std::string missing = (base / "absent" / "pipe").string();
    *__error_nid_postfix() = 0;
    Require(mkfifo_nid_postfix(missing.c_str(), 0600) != 0 && *__error_nid_postfix() == 2);

    const int hostReader = ::open(fifo.c_str(), O_RDONLY | O_NONBLOCK);
    Require(hostReader >= 0);
    const int writer = sceKernelOpen(fifo.c_str(), SCE_KERNEL_O_WRONLY | SCE_KERNEL_O_NONBLOCK, 0);
    Require(writer >= 0);
    const int flags = ::fcntl(writer, F_GETFL);
    Require(flags >= 0 && (flags & O_NONBLOCK) != 0);
    Require(sceKernelClose(writer) == 0);
    Require(::close(hostReader) == 0);

    Require(sceKernelOpen(fifo.c_str(), SCE_KERNEL_O_WRONLY | SCE_KERNEL_O_NONBLOCK, 0) == SCE_KERNEL_ERROR_ENXIO);
    Require(open_nid_postfix(fifo.c_str(), SCE_KERNEL_O_WRONLY | SCE_KERNEL_O_NONBLOCK, 0) == -1 &&
            *__error_nid_postfix() == (SCE_KERNEL_ERROR_ENXIO & 0xffff));
    const int reader = sceKernelOpen(fifo.c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_NONBLOCK, 0);
    Require(reader >= 0);
    char byte = 0;
    Require(sceKernelRead(reader, &byte, 1) == 0);
    const int peer = sceKernelOpen(fifo.c_str(), SCE_KERNEL_O_WRONLY | SCE_KERNEL_O_NONBLOCK, 0);
    Require(peer >= 0);
    Require(sceKernelRead(reader, &byte, 1) == SCE_KERNEL_ERROR_EAGAIN);
    Require(sceKernelWrite(peer, "x", 1) == 1);
    Require(sceKernelRead(reader, &byte, 1) == 1 && byte == 'x');
    Require(sceKernelClose(peer) == 0);
    Require(sceKernelRead(reader, &byte, 1) == 0);
    Require(sceKernelClose(reader) == 0);

    std::filesystem::remove_all(base);
    return 0;
#endif
}
