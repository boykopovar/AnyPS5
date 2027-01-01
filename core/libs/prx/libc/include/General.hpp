#ifndef CORE_LIBS_PRX_LIBC_INCLUDE_GENERAL_HPP
#define CORE_LIBS_PRX_LIBC_INCLUDE_GENERAL_HPP

#include <stdexcept>
#include <string>
#include <filesystem>
#include <vector>
#include <cstdio>
#include <cstdint>

#include "general/LogMacros.hpp"
#include "general/VabiMacros.hpp"
#include "general/ExportMacros.hpp"

extern "C" [[noreturn]] void NotImplemented_nid_no_patch(const char* funcName);
extern "C" [[noreturn]] void NotImplementedAt_nid_no_patch(const char* funcName, const char* file, int line);
#define NotImplemented_nid_no_patch(name) NotImplementedAt_nid_no_patch(name, __FILE__, __LINE__)
extern "C" std::uint64_t NotImplementedCalls_nid_no_patch();
class GuestFaultError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};
class GuestPathAmbiguityError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};
extern "C" [[noreturn]] void GuestFault_nid_no_patch(const char* funcName);
extern "C" [[noreturn]] void GuestFaultAt_nid_no_patch(const char* funcName, const char* file, int line);
#define GuestFault_nid_no_patch(name) GuestFaultAt_nid_no_patch(name, __FILE__, __LINE__)
extern "C" void CxaFinalize_nid_no_patch(void* dsoHandle);
extern "C" bool StopAtRejectedSign_nid_no_patch(const char* str, char** endptr);
extern "C" bool StopAtPrefixLetter_nid_no_patch(const char* str, char** endptr, int base);
extern "C" const char* NanSubjectEnd_nid_no_patch(const char* text);
extern "C" bool RejectIntegerBase_nid_no_patch(const char* str, char** endptr, int base, bool setError);
double SonyStrtodHost_nid_no_patch(const char* str, char** end);
float SonyStrtofHost_nid_no_patch(const char* str, char** end);
float SonyWideStofHost_nid_no_patch(const char* text, char** end, std::int64_t pten);
long double SonyStrtoldHost_nid_no_patch(const char* str, char** end);
long long SonyStrtollHost_nid_no_patch(const char* str, char** end, int base);
unsigned long long SonyStrtoullHost_nid_no_patch(const char* str, char** end, int base);
extern "C" void SincosHost_nid_no_patch(double x, double* sine, double* cosine);
extern "C" int KeepHostStandardError_nid_no_patch();
extern "C" int KeepHostStandardOutput_nid_no_patch();
extern "C" int WideToMultibyteChecked_nid_no_patch(std::size_t* result, char* destination, std::size_t capacity, const std::uint16_t* source, std::size_t limit);
extern "C" void* AlignedArrayNewNothrow_nid_no_patch(std::size_t size, std::size_t alignment, const void* tag) noexcept;
extern "C" void AlignedArrayDelete_nid_no_patch(void* pointer, std::size_t alignment);
#ifndef _WIN32
extern "C" int HostStandardError_nid_no_patch();
#else
extern "C" bool AdoptHostStandardStream_nid_no_patch(int standard, int saved);
extern "C" void WriteUnbufferedStreamWhole_nid_no_patch(std::FILE* stream);
extern "C" std::FILE* HostStandardOutputFile_nid_no_patch();
extern "C" std::FILE* HostStandardErrorFile_nid_no_patch();
#endif

extern "C" bool CopyGuestEnvironment_nid_no_patch(const char* name, std::string& value);
extern "C" void LibcRegisterProgramName_nid_no_patch(const char* const* name);
extern "C" void BindGuestEnvironment_nid_no_patch(char*** storage);
extern "C" int CopyGuestString_nid_no_patch(const char* source, std::size_t maximum, std::string& destination);
extern "C" int CopyGuestPath_nid_no_patch(const char* source, std::string& destination);

extern "C" std::filesystem::path ResolvePath_nid_no_patch(const char* path);
extern "C" int ResolvePathInDirectory_nid_no_patch(const std::filesystem::path& directory, const char* path, std::filesystem::path& resolved, bool followFinal = true);
extern "C" const char* SetResolutionBase_nid_no_patch(const char* base) noexcept;
extern "C" bool GuestReadable_nid_no_patch(const void* source, std::size_t bytes);
extern "C" bool GuestWritable_nid_no_patch(void* destination, std::size_t bytes);
#ifdef _WIN32
extern "C" bool ReadableForHostTransfer_nid_no_patch(const void* pointer, std::size_t bytes);
#endif
extern "C" bool GuestExecutableAddress_nid_no_patch(std::uintptr_t address);
extern "C" bool GuestCopyOut_nid_no_patch(void* destination, const void* source, std::size_t bytes);
extern "C" long double PowerScaled_nid_no_patch(long double base, long double exp, short* scale);
extern "C" short ScaleDouble_nid_no_patch(double* value, std::int64_t exponent);
extern "C" short ScaleFloat_nid_no_patch(float* value, std::int64_t exponent);
extern "C" short UnscaleDouble_nid_no_patch(short* exponent, double* value);
extern "C" short UnscaleFloat_nid_no_patch(short* exponent, float* value);
extern "C" short UnscaleDoubleBits_nid_no_patch(short* exponent, double* value);
extern "C" short UnscaleFloatBits_nid_no_patch(short* exponent, float* value);
extern "C" short TruncateDouble_nid_no_patch(double* value, short scale);
extern "C" short TruncateFloat_nid_no_patch(float* value, short scale);
extern "C" bool GuestCopyOutRows_nid_no_patch(void* destination, std::size_t destinationPitch, const void* source, std::size_t sourcePitch, std::size_t rowBytes, std::size_t rows);
extern "C" bool GuestCopyIn_nid_no_patch(void* destination, const void* source, std::size_t bytes);
extern "C" void GuestFaultCopyReinstall_nid_no_patch();
extern "C" bool GuestCopyInUnsynced_nid_no_patch(void* destination, const void* source, std::size_t bytes);
extern "C" std::filesystem::path ResolvePathOrRelinkedModule_nid_no_patch(const char* path);
extern "C" std::filesystem::path ResolveModuleSourcePath_nid_no_patch(const char* path);
extern "C" std::filesystem::path ResolvePreferredModulePath_nid_no_patch(const char* path);
extern "C" std::filesystem::path ResolveArchivedPath_nid_no_patch(const char* path, bool module = false);
extern "C" std::filesystem::path ResolveDiskPath_nid_no_patch(const char* path);
extern "C" std::filesystem::path ResolveLinkPath_nid_no_patch(const char* path, bool module, bool archived);
extern "C" bool HoldsApp0_nid_no_patch(const std::filesystem::path& directory);
#ifndef _WIN32
extern "C" bool InsideApp0_nid_no_patch(const std::filesystem::path& directory);
#endif
extern "C" std::filesystem::path RelinkedModulePath_nid_no_patch(const std::filesystem::path& path);
extern "C" int SetWorkingDirectory_nid_no_patch(const char* resolved);
extern "C" bool FinalPathComponentIsDot_nid_no_patch(const char* path);
extern "C" int RenameGuestPath_nid_no_patch(const char* from, const char* to);
extern "C" int LinkTargetError_nid_no_patch(const std::filesystem::path& link, const std::filesystem::path& target);
extern "C" int ReadLinkTargetError_nid_no_patch(const std::filesystem::path& link, const std::filesystem::path& target);
extern "C" int MovedLinksError_nid_no_patch(const std::filesystem::path& source, const std::filesystem::path& destination);
extern "C" void InvalidateLinkCache_nid_no_patch() noexcept;
extern "C" bool SetTreeWalk_nid_no_patch(bool walking) noexcept;
// Guest path aliases: a guest prefix such as "/savedata0" (a save-data mount point) resolves to a host
// directory instead of the run directory; the prefix matches whole path components only.
extern "C" void AddPathAlias_nid_no_patch(const char* guestPrefix, const char* hostPath);
extern "C" void RemovePathAlias_nid_no_patch(const char* guestPrefix);
extern "C" std::uint64_t PathAliasGeneration_nid_no_patch();
using PathProvider = std::filesystem::path (*)(const std::filesystem::path& root);
extern "C" void AddPathProvider_nid_no_patch(const char* guestPath, PathProvider provide);
extern "C" void RecordWrittenPath_nid_no_patch(const std::filesystem::path& path);
extern "C" std::vector<std::filesystem::path> WrittenPaths_nid_no_patch();
extern "C" void SyncWrittenPaths_nid_no_patch();
extern "C" void BlockPathAlias_nid_no_patch(const char* guestPrefix);
extern "C" int DuplicateHostDescriptor_nid_no_patch(int descriptor);
#ifdef _WIN32
extern "C" int WindowsOpenError_nid_no_patch(unsigned long error);
extern "C" void* HostStandardHandle_nid_no_patch(int descriptor);
extern "C" void KeepStandardHandle_nid_no_patch(int descriptor, void* handle);
#endif

struct KernelTimespec;
using ClockGetresFn_nid_no_patch = int (APS5_VABI*)(std::int32_t, KernelTimespec*);
extern "C" void RegisterClockGetres_nid_no_patch(ClockGetresFn_nid_no_patch fn);

struct GuestUuid;
using UuidgenFn_nid_no_patch = int (APS5_VABI*)(GuestUuid*, int);
extern "C" void RegisterUuidgen_nid_no_patch(UuidgenFn_nid_no_patch fn);

using PthreadCreateFn_nid_no_patch = int (APS5_VABI*)(void**, const void*, void* (APS5_VABI*)(void*), void*, const char*);
using PthreadJoinFn_nid_no_patch = int (APS5_VABI*)(void*, void**);
using PthreadDetachFn_nid_no_patch = int (APS5_VABI*)(void*);
extern "C" void RegisterPthreadCreate_nid_no_patch(PthreadCreateFn_nid_no_patch fn);
extern "C" void RegisterPthreadJoin_nid_no_patch(PthreadJoinFn_nid_no_patch fn);
using GuestWriteHook_nid_no_patch = std::int64_t (APS5_VABI *)(int descriptor, const void* buffer, std::size_t count);
extern "C" void LibcSetGuestWriteHook_nid_no_patch(GuestWriteHook_nid_no_patch hook);
extern "C" GuestWriteHook_nid_no_patch LibcGetGuestWriteHook_nid_no_patch();
extern "C" void RegisterPthreadDetach_nid_no_patch(PthreadDetachFn_nid_no_patch fn);
extern "C" void RegisterProcessorCount_nid_no_patch(unsigned count);
struct ThreadForwards_nid_no_patch {
    int (APS5_VABI* once)(std::int32_t*, void (APS5_VABI*)(void));
    int (APS5_VABI* keyCreate)(int*, void (APS5_VABI*)(void*));
    int (APS5_VABI* keyDelete)(int);
    void* (APS5_VABI* getSpecific)(int);
    int (APS5_VABI* setSpecific)(int, void*);
    int (APS5_VABI* equal)(void*, void*);
    void* (APS5_VABI* self)();
    void (APS5_VABI* exit)(void*);
    int (APS5_VABI* attrDetachState)(const void*, int*);
};
extern "C" void RegisterThreadForwards_nid_no_patch(const ThreadForwards_nid_no_patch* forwards);
struct PthreadSyncForwards_nid_no_patch {
    int (APS5_VABI* mutexattrInit)(void**);
    int (APS5_VABI* mutexattrSettype)(void**, int);
    int (APS5_VABI* mutexattrDestroy)(void**);
    int (APS5_VABI* mutexInit)(void**, void* const*, const char*);
    int (APS5_VABI* mutexDestroy)(void**);
    int (APS5_VABI* mutexLock)(void**);
    int (APS5_VABI* mutexTrylock)(void**);
    int (APS5_VABI* mutexUnlock)(void**);
    int (APS5_VABI* condInit)(void**, void* const*, const char*);
    int (APS5_VABI* condDestroy)(void**);
    int (APS5_VABI* condWait)(void**, void**);
    int (APS5_VABI* condSignal)(void**);
    int (APS5_VABI* condBroadcast)(void**);
    int (APS5_VABI* rwlockInit)(void**, void* const*, const char*);
    int (APS5_VABI* rwlockDestroy)(void**);
    int (APS5_VABI* rwlockRdlock)(void**);
    int (APS5_VABI* rwlockWrlock)(void**);
    int (APS5_VABI* rwlockTryrdlock)(void**);
    int (APS5_VABI* rwlockTrywrlock)(void**);
    int (APS5_VABI* rwlockTimedrdlock)(void**, unsigned int);
    int (APS5_VABI* rwlockTimedwrlock)(void**, unsigned int);
    int (APS5_VABI* rwlockUnlock)(void**);
    int (APS5_VABI* detach)(void*);
    int (APS5_VABI* join)(void*, void**);
    void (APS5_VABI* yield)();
    int (APS5_VABI* mutexTimedlock)(void**, unsigned int);
    int (APS5_VABI* condTimedwait)(void**, void**, unsigned int);
    void (APS5_VABI* cleanupPush)(void (APS5_VABI*)(void*), void*, void*);
    void (APS5_VABI* cleanupPop)(int);
    bool (*reapRaised)();
};
extern "C" void RegisterPthreadSyncForwards_nid_no_patch(const PthreadSyncForwards_nid_no_patch* forwards);
extern "C" void ReapRaisedDeliveries_nid_no_patch();

#define APS5_INVALID_ARG_EX throw std::invalid_argument(std::string(__func__) + ": invalid argument")

#define APS5_DUMMY_FUN \
int DummyFunction_nid_no_patch() { \
    NotImplemented_nid_no_patch(__func__); \
    return 0; \
}

#endif
