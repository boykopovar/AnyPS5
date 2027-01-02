#ifndef CORE_LIBS_PRX_LIBKERNEL_FILE_SHAREDMEMORY_HPP
#define CORE_LIBS_PRX_LIBKERNEL_FILE_SHAREDMEMORY_HPP

#include <cstddef>
#include <cstdint>
#ifdef _WIN32
#include <string>
#include <string_view>
#endif
#ifndef _WIN32
#include <sys/uio.h>
#endif

namespace File {

extern "C" bool IsSharedMemoryDescriptor_nid_no_patch(int descriptor);
bool IsPhysicalSharedMemoryDescriptor_nid_no_patch(int descriptor);
bool IsAnonymousPhysicalSharedMemoryDescriptor_nid_no_patch(int descriptor);
std::int64_t WriteSharedMemory_nid_no_patch(int descriptor, const void* buffer, std::size_t size);
std::int64_t PwriteSharedMemory_nid_no_patch(int descriptor, const void* buffer, std::size_t size, std::int64_t offset);
std::int64_t SeekSharedMemory_nid_no_patch(int descriptor, std::int64_t offset, int whence);
int TruncateSharedMemory_nid_no_patch(int descriptor, std::int64_t length);
#ifdef _WIN32
std::wstring WindowsSharedMemoryNamespaceDirectoryName_nid_no_patch(std::wstring_view userSid, bool elevated);
std::wstring WindowsSharedMemoryNamespaceDirectoryNameForCurrentProcess_nid_no_patch();
bool LimitSharedMemoryWrite_nid_no_patch(int descriptor, std::size_t& size, std::int64_t offset);
int SetSharedMemoryMode_nid_no_patch(int descriptor, int mode);
int SharedMemoryDescriptorWritable_nid_no_patch(int descriptor);
void TrackSharedMemoryDescriptor_nid_no_patch(int descriptor, bool writable);
void TrackPhysicalSharedMemoryDescriptor_nid_no_patch(int descriptor, bool writable, bool anonymous);
void ForgetSharedMemoryDescriptor_nid_no_patch(int descriptor);
void DuplicateSharedMemoryDescriptor_nid_no_patch(int source, int destination);
int CloseSharedMemoryDescriptor_nid_no_patch(int descriptor);
int ReplaceSharedMemoryDescriptor_nid_no_patch(int source, int destination);
#endif
#ifndef _WIN32
std::int64_t WritevSharedMemory_nid_no_patch(int descriptor, const struct iovec* vectors, int count);
std::int64_t PwritevSharedMemory_nid_no_patch(int descriptor, const struct iovec* vectors, int count, std::int64_t offset);
#endif

}

#endif
