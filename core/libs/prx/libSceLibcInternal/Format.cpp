#include "prx/libSceLibcInternal/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/FileStream.hpp"
#include "SceTypes.hpp"
#include <cerrno>

extern "C" {

int APS5_VABI __vfprintf_nid_postfix(FileStream* stream, const char* format, VaList* args) {
    if (!stream) GuestFault_nid_no_patch(__func__);
    const int savedErrno = errno;
    const FileStreamOperation_nid_no_patch operation(stream);
    const bool valid = operation.Valid();
    const bool open = valid && operation.Open();
    errno = savedErrno;
    if (valid && !open) return -1;
    return vfprintf_nid_postfix(stream, format, args);
}

}
