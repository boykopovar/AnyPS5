#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/AppArchive.hpp"
#include "prx/libc/include/FilesystemError.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestFilesystemPrimitives.hpp"

#include <cerrno>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <system_error>

#ifdef _WIN32
#include "prx/libc/include/WindowsVerbatimPath.hpp"
#include "prx/libkernel/File/include/WindowsPermissions.hpp"
#endif

namespace {

GuestFilesystem::FileType FromNativeType(std::filesystem::file_type type) {
    switch (type) {
        case std::filesystem::file_type::none: return GuestFilesystem::TypeNone;
        case std::filesystem::file_type::not_found: return GuestFilesystem::TypeNotFound;
        case std::filesystem::file_type::regular: return GuestFilesystem::TypeRegular;
        case std::filesystem::file_type::directory: return GuestFilesystem::TypeDirectory;
        case std::filesystem::file_type::symlink: return GuestFilesystem::TypeSymlink;
        case std::filesystem::file_type::block: return GuestFilesystem::TypeBlock;
        case std::filesystem::file_type::character: return GuestFilesystem::TypeCharacter;
        case std::filesystem::file_type::fifo: return GuestFilesystem::TypeFifo;
        case std::filesystem::file_type::socket: return GuestFilesystem::TypeSocket;
        default: return GuestFilesystem::TypeUnknown;
    }
}

bool IsNotFound(int code) {
    return code == GuestFilesystem::NoSuchFile || code == GuestFilesystem::NotDirectory ||
           code == GuestFilesystem::Invalid || code == GuestFilesystem::NameTooLong;
}

#ifdef _WIN32
std::optional<std::uint16_t> KeptPermissions(const std::filesystem::path& path) {
    const HANDLE handle = ::CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return std::nullopt;
    const auto permissions = File::WindowsPermissions::Read(handle);
    ::CloseHandle(handle);
    return permissions;
}
#endif

int StatType(const char* path, int* perms, int* error) {
    errno = 0;
    std::string copy;
    int code = CopyGuestPath_nid_no_patch(path, copy);
    if (code == 0 && copy.empty()) code = GuestFilesystem::NoSuchFile;
    std::filesystem::path native;
    if (code == 0) code = ResolvePathError_nid_no_patch(copy.c_str(), native, false, true);
    int type;
    if (code != 0) {
        errno = code;
        type = IsNotFound(code) ? GuestFilesystem::TypeNotFound : GuestFilesystem::TypeNone;
    } else if (AppArchiveOnly_nid_no_patch(native)) {
        AppArchiveNode node{};
        if (!AppArchiveLookup_nid_no_patch(native, &node))
            throw std::logic_error("sce v2 filesystem: " + native.string() + " left app0.zar while reading its status");
        errno = 0;
        const int permissions = node.Directory ? 0555 : 0444;
        if (perms) GuestCopyOut_nid_no_patch(perms, &permissions, sizeof(permissions));
        type = node.Directory ? GuestFilesystem::TypeDirectory : GuestFilesystem::TypeRegular;
    } else {
        std::error_code failure;
#ifdef _WIN32
        std::error_code pathError;
        const auto verbatim = NativeVerbatimPath_nid_no_patch(native, pathError);
        const auto& target = pathError ? native : verbatim;
        const auto status = std::filesystem::status(target, failure);
#else
        const auto status = std::filesystem::status(native, failure);
#endif
        if (!failure && status.type() != std::filesystem::file_type::not_found) {
            errno = 0;
            int permissions = static_cast<int>(status.permissions()) & GuestFilesystem::PermissionBits;
#ifdef _WIN32
            if (perms && (status.type() == std::filesystem::file_type::regular || status.type() == std::filesystem::file_type::directory)) {
                if (const auto kept = KeptPermissions(target)) permissions = *kept;
            }
#endif
            if (perms) GuestCopyOut_nid_no_patch(perms, &permissions, sizeof(permissions));
            type = FromNativeType(status.type());
        } else {
            code = failure ? FilesystemError(failure) : GuestFilesystem::NoSuchFile;
            if (code == GuestFilesystem::NoSuchFile) code = NotFoundError_nid_no_patch(native);
            errno = code;
            type = IsNotFound(code) ? GuestFilesystem::TypeNotFound : GuestFilesystem::TypeNone;
        }
    }
    const int failure = errno;
    if (error) GuestCopyOut_nid_no_patch(error, &failure, sizeof(failure));
    return type;
}

}

extern "C" {

int APS5_VABI _ZNSt8__sce_v210filesystem5_StatEPKcPNS0_5permsEPi_nid_postfix(const char* path, int* perms, int* error) {
    return StatType(path, perms, error);
}

void* APS5_VABI _ZNSt8__sce_v210filesystem9_Open_dirERA260_cPKcRiRNS0_9file_typeE_nid_postfix(char* target, const char* path, int* error, int* type) {
    return GuestFilesystem::OpenDir(target, path, error, type, __func__);
}

char* APS5_VABI _ZNSt8__sce_v210filesystem9_Read_dirERA260_cPvRNS0_9file_typeE_nid_postfix(char* target, void* handle, int* type) {
    return GuestFilesystem::ReadDir(target, handle, type, __func__);
}

int APS5_VABI _ZNSt8__sce_v210filesystem10_Close_dirEPv_nid_postfix(void* handle) {
    return GuestFilesystem::CloseDir(handle);
}

bool APS5_VABI _ZNSt8__sce_v210filesystem12_Current_getERA260_c_nid_postfix(char* target) {
    constexpr char root[] = "/";
    const int savedErrno = errno;
    const bool written = GuestCopyOut_nid_no_patch(target, root, sizeof(root));
    errno = savedErrno;
    return written;
}

}
