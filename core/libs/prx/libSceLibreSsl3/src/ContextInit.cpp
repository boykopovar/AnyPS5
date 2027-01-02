#include "prx/libSceLibreSsl3/include/Api.hpp"
#include "prx/libc/libc.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <cerrno>
#include <stdexcept>
#include <string>

namespace {

template <typename T>
T CopyIn(const T* source, const char* function) {
    T value{};
    const int savedErrno = errno;
    const bool readable = GuestCopyIn_nid_no_patch(&value, source, sizeof(T));
    errno = savedErrno;
    if (!readable) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    return value;
}

void RequireWritable(void* destination, std::size_t size, const char* function) {
    const int savedErrno = errno;
    bool writable = false;
    {
        const GuestArena::HostWrite write(destination, size);
        writable = write.Open() && GuestWritable_nid_no_patch(destination, size);
    }
    errno = savedErrno;
    if (!writable) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
}

void Wipe(void* memory, int size, const char* function) {
    if (size < 0) throw std::invalid_argument(std::string(function) + ": cipher context size " + std::to_string(size) + " is negative");
    if (!size) return;
    const auto bytes = static_cast<std::size_t>(size);
    const int savedErrno = errno;
    bool writable = false;
    {
        const GuestArena::HostWrite write(memory, bytes);
        writable = write.Open() && GuestWritable_nid_no_patch(memory, bytes);
        if (writable) {
            auto* data = static_cast<volatile unsigned char*>(memory);
            for (std::size_t index = 0; index < bytes; ++index) data[index] = 0;
        }
    }
    errno = savedErrno;
    if (!writable) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
}

} // namespace

extern "C" int APS5_VABI EVP_CIPHER_CTX_init_nid_disambig1_nid_postfix(LibreSslEvpCipherCtx* context) {
    if (!context) return 1;
    const LibreSslEvpCipherCtx initial = CopyIn(context, __func__);
    if (initial.engine) NotImplementedAt_nid_no_patch("EVP_CIPHER_CTX_init: releasing an ENGINE", __FILE__, __LINE__);
    RequireWritable(context, sizeof(LibreSslEvpCipherCtx), __func__);
    if (initial.cipher) {
        const LibreSslEvpCipher cipher = CopyIn(initial.cipher, __func__);
        if (cipher.cleanup) cipher.cleanup(context);
        const LibreSslEvpCipherCtx current = CopyIn(context, __func__);
        if (current.cipherData) Wipe(current.cipherData, CopyIn(current.cipher, __func__).contextSize, __func__);
    }
    free_nid_postfix(CopyIn(context, __func__).cipherData);
    const LibreSslEvpCipherCtx cleared{};
    const int savedErrno = errno;
    const bool written = GuestCopyOut_nid_no_patch(context, &cleared, sizeof(cleared));
    errno = savedErrno;
    if (!written) NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
    return 1;
}
