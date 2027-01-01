#ifndef CORE_LIBS_PRX_LIBKERNEL_FILE_RANDOMDEVICE_HPP
#define CORE_LIBS_PRX_LIBKERNEL_FILE_RANDOMDEVICE_HPP

#include <cstddef>
#include <string_view>

#include "SceTypes.hpp"

namespace File {

bool IsRandomDevicePath(std::string_view path);
bool IsDevicePath(std::string_view path);
bool FillDeviceStat(FileStat* sb);
int OpenRandomDevice(int flags);
int OpenNullDevice(int flags);
bool IsNullDevice(int fd);
bool IsRandomDevice(int fd);
bool ReadRandomDevice(int fd, void* buf, std::size_t nbytes);
void RememberRandomDevice(int fd, int source);
int LockDevice(int fd, int operation);
void RememberNullDevice(int fd, int source);
void ForgetRandomDevice(int fd);

}

#endif
