#pragma once
#include <cstdint>

#include "prx/libSceLibcInternal/include/Statvfs.hpp"
#include "prx/libSceLibcInternal/include/Spawn.hpp"
#include "prx/libkernel/System/include/UserContext.hpp"
#include "prx/libc/include/FileStream.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "prx/libc/include/LegacySignals.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "SceTypes.hpp"
#include <cstddef>
#include <system_error>

using ErrExit = void (APS5_VABI*)(int);

struct GuestOption {
    const char* name;
    int hasArgument;
    int* flag;
    int value;
};

struct GuestEui64 {
    std::uint8_t octet[8];
};

struct EtherAddress {
    std::uint8_t octet[6];
};

struct GuestCmsghdr {
    std::uint32_t cmsg_len;
    std::int32_t cmsg_level;
    std::int32_t cmsg_type;
};

struct GuestIp6Ext {
    std::uint8_t ip6e_nxt;
    std::uint8_t ip6e_len;
};

struct GuestRthdr {
    std::uint8_t ip6r_nxt;
    std::uint8_t ip6r_len;
    std::uint8_t ip6r_type;
    std::uint8_t ip6r_segleft;
};

struct GuestRthdr0 {
    std::uint8_t ip6r0_nxt;
    std::uint8_t ip6r0_len;
    std::uint8_t ip6r0_type;
    std::uint8_t ip6r0_segleft;
    std::uint32_t ip6r0_reserved;
};

struct GuestInAddr6 {
    std::uint8_t s6_addr[16];
};

struct GuestDirectoryEntry;
struct GuestLocaleFacade;

struct LibcUtimbuf {
    std::int64_t actime;
    std::int64_t modtime;
};

using ThreadDestructorFunction = void (APS5_VABI*)(void*);

extern "C" {

bool APS5_VABI sceLibcInternalWideCtypeDoIs_nid_no_patch(const GuestLocale::Facet* self, short mask, char16_t character);
const char16_t* APS5_VABI sceLibcInternalWideCtypeDoIsRange_nid_no_patch(const GuestLocale::Facet* self, const char16_t* first, const char16_t* last, short* destination);
const char16_t* APS5_VABI sceLibcInternalWideCtypeDoScanIs_nid_no_patch(const GuestLocale::Facet* self, short mask, const char16_t* first, const char16_t* last);
const char16_t* APS5_VABI sceLibcInternalWideCtypeDoScanNot_nid_no_patch(const GuestLocale::Facet* self, short mask, const char16_t* first, const char16_t* last);
char16_t APS5_VABI sceLibcInternalWideCtypeDoToupper_nid_no_patch(const GuestLocale::Facet* self, char16_t character);
const char16_t* APS5_VABI sceLibcInternalWideCtypeDoToupperRange_nid_no_patch(const GuestLocale::Facet* self, char16_t* first, const char16_t* last);
int APS5_VABI sigblock_nid_postfix(int mask);
int APS5_VABI sigsetmask_nid_postfix(int mask);

void* APS5_VABI fdopendir_nid_postfix(int fd);
void* APS5_VABI __opendir2_nid_postfix(const char* name, int flags);
GuestDirectoryEntry* APS5_VABI _readdir_unlocked_nid_postfix(void* handle, int skip);
void APS5_VABI _seekdir_nid_postfix(void* handle, std::int64_t location);
void APS5_VABI _reclaim_telldir_nid_postfix(void* handle);
int APS5_VABI __fflush_nid_postfix(FileStream* stream);
int APS5_VABI __vfprintf_nid_postfix(FileStream* stream, const char* format, VaList* args);
void APS5_VABI err_set_file_nid_postfix(FileStream* stream);
void APS5_VABI err_set_exit_nid_postfix(ErrExit function);
void APS5_VABI vwarnc_nid_postfix(int code, const char* format, VaList* args);
void APS5_VABI vwarn_nid_postfix(const char* format, VaList* args);
void APS5_VABI vwarnx_nid_postfix(const char* format, VaList* args);
void APS5_VABI warnc_nid_postfix(int code, const char* format, ...);
void APS5_VABI warn_nid_postfix(const char* format, ...);
void APS5_VABI _warn_nid_postfix(const char* format, ...);
void APS5_VABI warnx_nid_postfix(const char* format, ...);
char* APS5_VABI getbsize_nid_postfix(int* headerlenp, std::int64_t* blocksizep);
const char* APS5_VABI getprogname_nid_postfix();
const char* APS5_VABI _getprogname_nid_postfix();
void APS5_VABI setprogname_nid_postfix(const char* name);
void APS5_VABI __cxa_finalize_nid_postfix(void* dsoHandle);
void APS5_VABI sceLibcHeapGetTraceInfo_nid_postfix(Info* info);
void* APS5_VABI sceLibcInternalPmrNewDeleteResource_nid_no_patch() noexcept;
void* APS5_VABI sceLibcInternalPmrGetDefaultResource_nid_no_patch() noexcept;
void* APS5_VABI sceLibcInternalPmrNullMemoryResource_nid_no_patch() noexcept;
void* APS5_VABI sceLibcInternalPmrSetDefaultResource_nid_no_patch(void* resource) noexcept;
int APS5_VABI _sceLibcInternalThreadAtexit_nid_postfix(ThreadDestructorFunction destructor, void* object, void* dsoSymbol);
void APS5_VABI _sceLibcInternalThreadDtors_nid_postfix();
int APS5_VABI _sceLibcInternalForceTlsDestructor_nid_postfix(KernelModule handle);
unsigned int APS5_VABI alarm_nid_postfix(unsigned int seconds);
int APS5_VABI fstatvfs_nid_postfix(int descriptor, LibcStatvfs* output);
int APS5_VABI utime_nid_postfix(const char* path, const LibcUtimbuf* times);
int APS5_VABI getopt_nid_postfix(int count, char* const* arguments, const char* options);
int APS5_VABI getopt_long_nid_postfix(int count, char* const* arguments, const char* options, const GuestOption* longOptions, int* index);
int APS5_VABI getopt_long_only_nid_postfix(int count, char* const* arguments, const char* options, const GuestOption* longOptions, int* index);
std::uint16_t APS5_VABI __truncdfhf2_nid_postfix(double value);
int APS5_VABI inet_aton_nid_postfix(const char* text, std::uint32_t* address);
std::uint32_t APS5_VABI inet_addr_nid_postfix(const char* text);
char* APS5_VABI inet_ntoa_r_nid_postfix(std::uint32_t address, char* buffer, std::uint32_t size);
char* APS5_VABI __inet_ntoa_r_nid_postfix(std::uint32_t address, char* buffer, std::uint32_t size);
char* APS5_VABI inet_ntoa_nid_postfix(std::uint32_t address);
std::uint32_t APS5_VABI inet_netof_nid_postfix(std::uint32_t address);
std::uint32_t APS5_VABI __inet_netof_nid_postfix(std::uint32_t address);
std::uint32_t APS5_VABI inet_lnaof_nid_postfix(std::uint32_t address);
std::uint32_t APS5_VABI __inet_lnaof_nid_postfix(std::uint32_t address);
std::uint32_t APS5_VABI inet_makeaddr_nid_postfix(std::uint32_t net, std::uint32_t host);
std::uint32_t APS5_VABI __inet_makeaddr_nid_postfix(std::uint32_t net, std::uint32_t host);
std::uint32_t APS5_VABI inet_network_nid_postfix(const char* text);
int APS5_VABI eui64_aton_nid_postfix(const char* text, GuestEui64* id);
int APS5_VABI eui64_ntoa_nid_postfix(const GuestEui64* id, char* text, std::size_t length);
EtherAddress* APS5_VABI ether_aton_nid_postfix(const char* text);
char* APS5_VABI ether_ntoa_nid_postfix(const EtherAddress* address);
int APS5_VABI inet6_option_space_nid_postfix(int nbytes);
int APS5_VABI inet6_option_init_nid_postfix(void* bp, GuestCmsghdr** cmsgp, int type);
int APS5_VABI inet6_option_append_nid_postfix(GuestCmsghdr* cmsg, const std::uint8_t* typep, int multx, int plusy);
std::uint8_t* APS5_VABI inet6_option_alloc_nid_postfix(GuestCmsghdr* cmsg, int datalen, int multx, int plusy);
int APS5_VABI inet6_option_next_nid_postfix(const GuestCmsghdr* cmsg, std::uint8_t** tptrp);
int APS5_VABI inet6_option_find_nid_postfix(const GuestCmsghdr* cmsg, std::uint8_t** tptrp, int type);
int APS5_VABI inet6_opt_init_nid_postfix(void* extbuf, std::uint32_t extlen);
int APS5_VABI inet6_opt_append_nid_postfix(void* extbuf, std::uint32_t extlen, int offset, std::uint8_t type, std::uint32_t len, std::uint8_t align, void** databufp);
int APS5_VABI inet6_opt_finish_nid_postfix(void* extbuf, std::uint32_t extlen, int offset);
int APS5_VABI inet6_opt_set_val_nid_postfix(void* databuf, int offset, void* val, std::uint32_t vallen);
int APS5_VABI inet6_opt_next_nid_postfix(void* extbuf, std::uint32_t extlen, int offset, std::uint8_t* typep, std::uint32_t* lenp, void** databufp);
int APS5_VABI inet6_opt_find_nid_postfix(void* extbuf, std::uint32_t extlen, int offset, std::uint8_t type, std::uint32_t* lenp, void** databufp);
int APS5_VABI inet6_opt_get_val_nid_postfix(void* databuf, int offset, void* val, std::uint32_t vallen);
std::size_t APS5_VABI inet6_rthdr_space_nid_postfix(int type, int seg);
GuestCmsghdr* APS5_VABI inet6_rthdr_init_nid_postfix(void* bp, int type);
int APS5_VABI inet6_rthdr_add_nid_postfix(GuestCmsghdr* cmsg, const GuestInAddr6* addr, unsigned int flags);
int APS5_VABI inet6_rthdr_lasthop_nid_postfix(GuestCmsghdr* cmsg, unsigned int flags);
int APS5_VABI inet6_rthdr_segments_nid_postfix(const GuestCmsghdr* cmsg);
GuestInAddr6* APS5_VABI inet6_rthdr_getaddr_nid_postfix(GuestCmsghdr* cmsg, int idx);
int APS5_VABI inet6_rthdr_getflags_nid_postfix(const GuestCmsghdr* cmsg, int idx);
std::uint32_t APS5_VABI inet6_rth_space_nid_postfix(int type, int segments);
void* APS5_VABI inet6_rth_init_nid_postfix(void* bp, std::uint32_t bp_len, int type, int segments);
int APS5_VABI inet6_rth_add_nid_postfix(void* bp, const GuestInAddr6* addr);
int APS5_VABI inet6_rth_reverse_nid_postfix(const void* in, void* out);
int APS5_VABI inet6_rth_segments_nid_postfix(const void* bp);
GuestInAddr6* APS5_VABI inet6_rth_getaddr_nid_postfix(const void* bp, int idx);
std::uint32_t APS5_VABI __inet_network_nid_postfix(const char* text);
char* APS5_VABI inet_neta_nid_postfix(std::uint32_t source, char* destination, std::size_t size);
int APS5_VABI statvfs_nid_postfix(const char* path, LibcStatvfs* output);
void APS5_VABI psignal_nid_postfix(unsigned int signal, const char* prefix);
int APS5_VABI siginterrupt_nid_postfix(int guest, int flag);
int APS5_VABI posix_spawnattr_init_nid_postfix(PosixSpawnAttributes** attributes);
int APS5_VABI posix_spawnattr_destroy_nid_postfix(PosixSpawnAttributes** attributes);
int APS5_VABI posix_spawnattr_setflags_nid_postfix(PosixSpawnAttributes** attributes, std::int16_t flags);
int APS5_VABI posix_spawnattr_setsigdefault_nid_postfix(PosixSpawnAttributes** attributes, const GuestSignalSet* signalDefault);
int APS5_VABI posix_spawnattr_getflags_nid_postfix(PosixSpawnAttributes* const* attributes, std::int16_t* flags);
int APS5_VABI posix_spawnattr_getpgroup_nid_postfix(PosixSpawnAttributes* const* attributes, std::int32_t* processGroup);
int APS5_VABI posix_spawnattr_getschedparam_nid_postfix(PosixSpawnAttributes* const* attributes, std::int32_t* schedulingParameter);
int APS5_VABI posix_spawnattr_getschedpolicy_nid_postfix(PosixSpawnAttributes* const* attributes, std::int32_t* schedulingPolicy);
int APS5_VABI posix_spawnattr_getsigdefault_nid_postfix(PosixSpawnAttributes* const* attributes, GuestSignalSet* signalDefault);
int APS5_VABI posix_spawnattr_getsigmask_nid_postfix(PosixSpawnAttributes* const* attributes, GuestSignalSet* signalMask);
int APS5_VABI posix_spawnattr_setpgroup_nid_postfix(PosixSpawnAttributes** attributes, std::int32_t processGroup);
int APS5_VABI posix_spawnattr_setschedparam_nid_postfix(PosixSpawnAttributes** attributes, const std::int32_t* schedulingParameter);
int APS5_VABI posix_spawnattr_setschedpolicy_nid_postfix(PosixSpawnAttributes** attributes, std::int32_t schedulingPolicy);
int APS5_VABI posix_spawnattr_setsigmask_nid_postfix(PosixSpawnAttributes** attributes, const GuestSignalSet* signalMask);
int APS5_VABI posix_spawn_file_actions_init_nid_postfix(PosixSpawnFileActions** actions);
int APS5_VABI posix_spawn_file_actions_destroy_nid_postfix(PosixSpawnFileActions** actions);
int APS5_VABI posix_spawn_file_actions_addopen_nid_postfix(PosixSpawnFileActions** actions, int descriptor, const char* path, int openFlags, std::uint16_t mode);
int APS5_VABI posix_spawn_file_actions_adddup2_nid_postfix(PosixSpawnFileActions** actions, int descriptor, int newDescriptor);
int APS5_VABI posix_spawn_file_actions_addclose_nid_postfix(PosixSpawnFileActions** actions, int descriptor);
int APS5_VABI posix_spawn_nid_postfix(std::int32_t* processId, const char* path, PosixSpawnFileActions* const* actions, PosixSpawnAttributes* const* attributes, char* const* arguments, char* const* environment);
int APS5_VABI posix_spawnp_nid_postfix(std::int32_t* processId, const char* file, PosixSpawnFileActions* const* actions, PosixSpawnAttributes* const* attributes, char* const* arguments, char* const* environment);
void APS5_VABI makecontext_nid_postfix(UserUcontext* context, void (APS5_VABI* start)(), int count, ...);
int APS5_VABI signalcontext_nid_postfix(UserUcontext* context, int signal, void (APS5_VABI* handler)(std::uint64_t, std::uint64_t, std::uint64_t, std::uint64_t, std::uint64_t, std::uint64_t));
int APS5_VABI __kernel_rem_pio2_nid_postfix(double* x, double* y, int e0, int nx, int prec);

[[noreturn]] void APS5_VABI verrc_nid_postfix(int status, int code, const char* format, VaList* args);
[[noreturn]] void APS5_VABI verr_nid_postfix(int status, const char* format, VaList* args);
[[noreturn]] void APS5_VABI verrx_nid_postfix(int status, const char* format, VaList* args);
[[noreturn]] void APS5_VABI errc_nid_postfix(int status, int code, const char* format, ...);
[[noreturn]] void APS5_VABI err_nid_postfix(int status, const char* format, ...);
[[noreturn]] void APS5_VABI _err_nid_postfix(int status, const char* format, ...);
[[noreturn]] void APS5_VABI errx_nid_postfix(int status, const char* format, ...);

int APS5_VABI _ZNSt10filesystem5_StatEPKcPNS_5permsEPi_nid_postfix(const char* path, int* perms, int* error);
int APS5_VABI _ZNSt10filesystem6_LstatEPKcPNS_5permsEPi_nid_postfix(const char* path, int* perms, int* error);
std::uint64_t APS5_VABI _ZNSt10filesystem10_File_sizeEPKcPi_nid_postfix(const char* path, int* error);
int APS5_VABI _ZNSt10filesystem16_Last_write_timeEPKcPlS2__nid_postfix(const char* path, std::int64_t* seconds, std::int64_t* nanoseconds);
int APS5_VABI _ZNSt10filesystem5_StatEPKcPNS_5permsE_nid_postfix(const char* path, int* perms);
int APS5_VABI _ZNSt10filesystem6_LstatEPKcPNS_5permsE_nid_postfix(const char* path, int* perms);
std::uint64_t APS5_VABI _ZNSt10filesystem10_File_sizeEPKc_nid_postfix(const char* path);
std::int64_t APS5_VABI _ZNSt10filesystem16_Last_write_timeEPKc_nid_postfix(const char* path);
bool APS5_VABI _ZNSt10filesystem20_Set_last_write_timeEPKcl_nid_postfix(const char* path, std::int64_t microseconds);
int APS5_VABI _ZNSt10filesystem7_RenameEPKcS1__nid_postfix(const char* from, const char* to);
int APS5_VABI _ZNSt10filesystem7_ResizeEPKcm_nid_postfix(const char* path, std::uint64_t size);
int APS5_VABI _ZNSt10filesystem10_Copy_fileEPKcS1__nid_postfix(const char* from, const char* to);
int APS5_VABI _ZNSt10filesystem8_StatvfsEPKcRNS_10space_infoE_nid_postfix(const char* path, std::uint64_t* space);
bool APS5_VABI _ZNSt10filesystem12_Current_setEPKc_nid_postfix(const char* path);
int APS5_VABI _ZNSt10filesystem13_Current_set2EPKc_nid_postfix(const char* path);
int APS5_VABI _ZNSt10filesystem9_Make_dirEPKcS1__nid_postfix(const char* path, const char* existing);
bool APS5_VABI _ZNSt10filesystem11_Remove_dirEPKc_nid_postfix(const char* path);
void APS5_VABI sceLibcInternalPadCompleteDestructor_nid_no_patch(void* self);
void APS5_VABI sceLibcInternalPadConstructorWithName_nid_no_patch(void* self, const char* name);
void APS5_VABI sceLibcInternalPadLaunchWithName_nid_no_patch(void* self, const char* name, void** thread);
void APS5_VABI sceLibcInternalPadLaunchWithNameAttr_nid_no_patch(void* self, const char* name, void** attrSlot, void** thread);
int APS5_VABI sceLibcInternalCollateDoCompare_nid_no_patch(const GuestLocale::CollateFacet* self, const char* first1, const char* last1, const char* first2, const char* last2);
GuestLocale::String* APS5_VABI sceLibcInternalCollateDoTransform_nid_no_patch(GuestLocale::String* result, const GuestLocale::CollateFacet* self, const char* first, const char* last);
std::int64_t APS5_VABI sceLibcInternalCollateDoHash_nid_no_patch(const GuestLocale::CollateFacet* self, const char* first, const char* last);
int APS5_VABI sceLibcInternalCollateCompare_nid_no_patch(const GuestLocale::CollateFacet* self, const char* first1, const char* last1, const char* first2, const char* last2);
std::int64_t APS5_VABI sceLibcInternalCollateHash_nid_no_patch(const GuestLocale::CollateFacet* self, const char* first, const char* last);
void APS5_VABI _ZNSt7collateIcEC1Em_nid_postfix(GuestLocale::CollateFacet* self, std::size_t references);
void APS5_VABI _ZNSt7collateIcEC1EPKcm_nid_postfix(GuestLocale::CollateFacet* self, const char* localeName, std::size_t references);
void APS5_VABI _ZNSt7collateIcEC1ERKSt8_Locinfom_nid_postfix(GuestLocale::CollateFacet* self, const GuestLocale::LocinfoStorage* locinfo, std::size_t references);
void APS5_VABI _ZNSt7collateIcEC2EPKcm_nid_postfix(GuestLocale::CollateFacet* self, const char* localeName, std::size_t references);
void APS5_VABI _ZNSt7collateIcEC2Em_nid_postfix(GuestLocale::CollateFacet* self, std::size_t references);
void APS5_VABI _ZNSt7collateIcEC2ERKSt8_Locinfom_nid_postfix(GuestLocale::CollateFacet* self, const GuestLocale::LocinfoStorage* locinfo, std::size_t references);
void APS5_VABI _ZNSt7collateIcED0Ev_nid_postfix(GuestLocale::CollateFacet* self);
int APS5_VABI _ZNSt10filesystem7_UnlinkEPKc_nid_postfix(const char* path);
int APS5_VABI _ZNSt10filesystem6_ChmodEPKcNS_5permsE_nid_postfix(const char* path, int perms);
bool APS5_VABI _ZNSt10filesystem12_Current_getERA260_c_nid_postfix(char* target);
char* APS5_VABI _ZNSt10filesystem9_Read_dirERA260_cPvRNS_9file_typeE_nid_postfix(char* target, void* handle, int* type);
void* APS5_VABI _ZNSt10filesystem9_Open_dirERA260_cPKcRiRNS_9file_typeE_nid_postfix(char* target, const char* path, int* error, int* type);
int APS5_VABI _ZNSt10filesystem10_Close_dirEPv_nid_postfix(void* handle);
void APS5_VABI sceLibcInternalIosBaseCompleteDestructor_nid_no_patch(void* self);
void APS5_VABI sceLibcInternalIosBaseDeletingDestructor_nid_no_patch(void* self);
int APS5_VABI __std_init_once_begin_initialize_clr_nid_postfix(void** once, unsigned long flags, int* pending, void** context);
int APS5_VABI __std_init_once_complete_clr_nid_postfix(void** once, unsigned long flags, void* context);
[[noreturn]] void APS5_VABI __std_init_once_link_alternate_names_and_abort_nid_postfix();
void APS5_VABI sceLibcInternalLocinfoBaseConstructor_nid_no_patch(void* self, const char* localeName);
void APS5_VABI sceLibcInternalLocinfoBaseDestructor_nid_no_patch(void* self);
void APS5_VABI sceLibcInternalLocimpBaseCopyConstructor_nid_no_patch(void* self, const void* source);
int APS5_VABI _Mtxinit_nid_postfix(PthreadMutex* mutex, const char* name);
int APS5_VABI _ZNSt8__sce_v236_Mtx_init_with_default_name_overrideEPP13pthread_mutexiPKc_nid_postfix(void** mutex, int type, const char* name);
int APS5_VABI _Mtxlock_nid_postfix(PthreadMutex* mutex);
int APS5_VABI _Mtxunlock_nid_postfix(PthreadMutex* mutex);
int APS5_VABI _Mtxdst_nid_postfix(PthreadMutex* mutex);
void APS5_VABI sceLibcInternalPlacementDelete_nid_no_patch(void* pointer, void* placement) noexcept;
void APS5_VABI sceLibcInternalPlacementArrayDelete_nid_no_patch(void* pointer, void* placement) noexcept;
void* APS5_VABI sceLibcInternalAlignedArrayNewNothrow_nid_no_patch(std::size_t size, std::size_t alignment, const void* tag) noexcept;
void APS5_VABI sceLibcInternalAlignedArrayDelete_nid_no_patch(void* pointer, std::size_t alignment);
void APS5_VABI sceLibcInternalSizedNothrowDelete_nid_no_patch(void* pointer, std::size_t size, const void* tag) noexcept;
void APS5_VABI sceLibcInternalSizedNothrowArrayDelete_nid_no_patch(void* pointer, std::size_t size, const void* tag) noexcept;
const std::error_category* APS5_VABI sceLibcInternalIostreamCategory_nid_no_patch();
void APS5_VABI sceLibcInternalFutureErrorBaseDestructor_nid_no_patch(void* self);
void APS5_VABI sceLibcInternalOverflowErrorBaseDestructor_nid_no_patch(void* self);
void APS5_VABI sceLibcInternalUnderflowErrorBaseDestructor_nid_no_patch(void* self);
void APS5_VABI sceLibcInternalFutureErrorCategoryDeletingDestructor_nid_no_patch(void* self);
void APS5_VABI sceLibcInternalSystemErrorCategoryDeletingDestructor_nid_no_patch(void* self);
void APS5_VABI sceLibcInternalSystemErrorCategoryDestructor_nid_no_patch(void* self);
void APS5_VABI sceLibcInternalGenericErrorCategoryDestructor_nid_no_patch(void* self);
void APS5_VABI _ZNSt22_Future_error_categoryD1Ev_nid_postfix(void* self);
void APS5_VABI _ZNSt23_Generic_error_categoryD0Ev_nid_postfix(void* self);
void APS5_VABI _ZNSt18bad_variant_accessD1Ev_nid_postfix(void* self);
void APS5_VABI _ZNSt18bad_variant_accessD0Ev_nid_postfix(void* self);
void APS5_VABI _ZNSt13bad_exceptionD0Ev_nid_postfix(void* self);
[[noreturn]] void APS5_VABI sceLibcInternalXoverflowError_nid_no_patch(const char* message);
[[noreturn]] void APS5_VABI _ZNKSs5_XranEv_nid_postfix(const GuestLocale::String* self);
[[noreturn]] void APS5_VABI _ZNKSs5_XlenEv_nid_postfix(const GuestLocale::String* self);
[[noreturn]] void APS5_VABI _ZNKSbIwSt11char_traitsIwESaIwEE5_XranEv_nid_postfix(const GuestLocale::String* self);
[[noreturn]] void APS5_VABI _ZNKSbIwSt11char_traitsIwESaIwEE5_XlenEv_nid_postfix(const GuestLocale::String* self);
GuestLocale::String* APS5_VABI _ZNSs5eraseEmm_nid_postfix(GuestLocale::String* self, std::size_t position, std::size_t count);
GuestLocale::String* APS5_VABI _ZNSs6appendERKSsmm_nid_postfix(GuestLocale::String* self, const GuestLocale::String* source, std::size_t position, std::size_t count);
GuestLocale::String* APS5_VABI _ZNSs6appendEmc_nid_postfix(GuestLocale::String* self, std::size_t count, char character);
GuestLocale::String* APS5_VABI _ZNSs6assignEPKcm_nid_postfix(GuestLocale::String* self, const char* source, std::size_t count);
GuestLocale::String* APS5_VABI _ZNSs6assignERKSsmm_nid_postfix(GuestLocale::String* self, const GuestLocale::String* source, std::size_t position, std::size_t count);
GuestLocale::String* APS5_VABI _ZNSs6assignEmc_nid_postfix(GuestLocale::String* self, std::size_t count, char character);
GuestLocale::String* APS5_VABI _ZNSbIwSt11char_traitsIwESaIwEE5eraseEmm_nid_postfix(GuestLocale::String* self, std::size_t position, std::size_t count);
GuestLocale::String* APS5_VABI _ZNSbIwSt11char_traitsIwESaIwEE6appendERKS2_mm_nid_postfix(GuestLocale::String* self, const GuestLocale::String* source, std::size_t position, std::size_t count);
GuestLocale::String* APS5_VABI _ZNSbIwSt11char_traitsIwESaIwEE6appendEmw_nid_postfix(GuestLocale::String* self, std::size_t count, std::uint16_t character);
GuestLocale::String* APS5_VABI _ZNSbIwSt11char_traitsIwESaIwEE6assignEPKwm_nid_postfix(GuestLocale::String* self, const std::uint16_t* source, std::size_t count);
GuestLocale::String* APS5_VABI _ZNSbIwSt11char_traitsIwESaIwEE6assignERKS2_mm_nid_postfix(GuestLocale::String* self, const GuestLocale::String* source, std::size_t position, std::size_t count);
GuestLocale::String* APS5_VABI _ZNSbIwSt11char_traitsIwESaIwEE6assignEmw_nid_postfix(GuestLocale::String* self, std::size_t count, std::uint16_t character);
GuestLocale::String* APS5_VABI _ZNSbIwSt11char_traitsIwESaIwEE6insertEmmw_nid_postfix(GuestLocale::String* self, std::size_t position, std::size_t count, std::uint16_t character);
void APS5_VABI _ZNSbIwSt11char_traitsIwESaIwEE5_CopyEmm_nid_postfix(GuestLocale::String* self, std::size_t newSize, std::size_t oldLength);
GuestLocale::String* APS5_VABI _ZNSs6insertEmmc_nid_postfix(GuestLocale::String* self, std::size_t position, std::size_t count, char character);
void APS5_VABI sceLibcInternalFundamentalTypeInfoBaseDestructor_nid_no_patch(void* self);
void APS5_VABI sceLibcInternalFundamentalTypeInfoCompleteDestructor_nid_no_patch(void* self);
void APS5_VABI sceLibcInternalFundamentalTypeInfoDeletingDestructor_nid_no_patch(void* self);
void APS5_VABI sceLibcInternalArrayTypeInfoBaseDestructor_nid_no_patch(void* self);
void APS5_VABI sceLibcInternalArrayTypeInfoCompleteDestructor_nid_no_patch(void* self);
void APS5_VABI sceLibcInternalArrayTypeInfoDeletingDestructor_nid_no_patch(void* self);
void APS5_VABI sceLibcInternalFunctionTypeInfoBaseDestructor_nid_no_patch(void* self);
void APS5_VABI sceLibcInternalFunctionTypeInfoCompleteDestructor_nid_no_patch(void* self);
void APS5_VABI sceLibcInternalFunctionTypeInfoDeletingDestructor_nid_no_patch(void* self);
void APS5_VABI sceLibcInternalEnumTypeInfoBaseDestructor_nid_no_patch(void* self);
void APS5_VABI sceLibcInternalEnumTypeInfoCompleteDestructor_nid_no_patch(void* self);
void APS5_VABI sceLibcInternalEnumTypeInfoDeletingDestructor_nid_no_patch(void* self);
void APS5_VABI sceLibcInternalClassTypeInfoBaseDestructor_nid_no_patch(void* self);
void APS5_VABI sceLibcInternalClassTypeInfoCompleteDestructor_nid_no_patch(void* self);
void APS5_VABI sceLibcInternalClassTypeInfoDeletingDestructor_nid_no_patch(void* self);
void APS5_VABI sceLibcInternalSiClassTypeInfoBaseDestructor_nid_no_patch(void* self);
void APS5_VABI sceLibcInternalSiClassTypeInfoCompleteDestructor_nid_no_patch(void* self);
void APS5_VABI sceLibcInternalSiClassTypeInfoDeletingDestructor_nid_no_patch(void* self);
void APS5_VABI sceLibcInternalVmiClassTypeInfoBaseDestructor_nid_no_patch(void* self);
void APS5_VABI sceLibcInternalVmiClassTypeInfoCompleteDestructor_nid_no_patch(void* self);
void APS5_VABI sceLibcInternalVmiClassTypeInfoDeletingDestructor_nid_no_patch(void* self);
void APS5_VABI sceLibcInternalPbaseTypeInfoBaseDestructor_nid_no_patch(void* self);
void APS5_VABI sceLibcInternalPbaseTypeInfoCompleteDestructor_nid_no_patch(void* self);
void APS5_VABI sceLibcInternalPbaseTypeInfoDeletingDestructor_nid_no_patch(void* self);
void APS5_VABI sceLibcInternalPointerTypeInfoBaseDestructor_nid_no_patch(void* self);
void APS5_VABI sceLibcInternalPointerTypeInfoCompleteDestructor_nid_no_patch(void* self);
void APS5_VABI sceLibcInternalPointerTypeInfoDeletingDestructor_nid_no_patch(void* self);
void APS5_VABI sceLibcInternalPointerToMemberTypeInfoBaseDestructor_nid_no_patch(void* self);
void APS5_VABI sceLibcInternalPointerToMemberTypeInfoCompleteDestructor_nid_no_patch(void* self);
void APS5_VABI sceLibcInternalPointerToMemberTypeInfoDeletingDestructor_nid_no_patch(void* self);
const char* APS5_VABI sceLibcInternalSystemErrorCategoryName_nid_no_patch(const void* self) noexcept;
const char* APS5_VABI sceLibcInternalGenericErrorCategoryName_nid_no_patch(const void* self) noexcept;
const char* APS5_VABI sceLibcInternalIostreamErrorCategoryName_nid_no_patch(const void* self) noexcept;
const char* APS5_VABI sceLibcInternalFutureErrorCategoryName_nid_no_patch(const void* self) noexcept;
int* APS5_VABI _Geterrno_nid_postfix();
int APS5_VABI sceLibcInternalCodecvtBaseMaxLength_nid_no_patch(const void* self) noexcept;
int APS5_VABI sceLibcInternalCodecvtBaseEncoding_nid_no_patch(const void* self) noexcept;
bool APS5_VABI _ZNKSt7codecvtIcc9_MbstatetE16do_always_noconvEv_nid_postfix(const GuestLocale::Facet* self);
int APS5_VABI _ZNKSt7codecvtIcc9_MbstatetE5do_inERS0_PKcS4_RS4_PcS6_RS6__nid_postfix(GuestLocale::Facet* self, std::uint64_t* state, const char* first1, const char* last1, const char** next1, char* first2, char* last2, char** next2);
int APS5_VABI _ZNKSt7codecvtIcc9_MbstatetE6do_outERS0_PKcS4_RS4_PcS6_RS6__nid_postfix(GuestLocale::Facet* self, std::uint64_t* state, const char* first1, const char* last1, const char** next1, char* first2, char* last2, char** next2);
int APS5_VABI _ZNKSt7codecvtIcc9_MbstatetE10do_unshiftERS0_PcS3_RS3__nid_postfix(GuestLocale::Facet* self, std::uint64_t* state, char* first2, char* last2, char** next2);
std::size_t APS5_VABI sceLibcInternalCodecvtCharDoLength_nid_no_patch(GuestLocale::Facet* self, std::uint64_t* state, const char* first1, const char* last1, std::size_t count);
int APS5_VABI _ZNKSt7codecvtIcc9_MbstatetE2inERS0_PKcS4_RS4_PcS6_RS6__nid_postfix(GuestLocale::Facet* self, std::uint64_t* state, const char* first1, const char* last1, const char** next1, char* first2, char* last2, char** next2);
int APS5_VABI _ZNKSt7codecvtIcc9_MbstatetE3outERS0_PKcS4_RS4_PcS6_RS6__nid_postfix(GuestLocale::Facet* self, std::uint64_t* state, const char* first1, const char* last1, const char** next1, char* first2, char* last2, char** next2);
int APS5_VABI _ZNKSt7codecvtIcc9_MbstatetE7unshiftERS0_PcS3_RS3__nid_postfix(GuestLocale::Facet* self, std::uint64_t* state, char* first2, char* last2, char** next2);
std::size_t APS5_VABI _ZNKSt7codecvtIcc9_MbstatetE6lengthERS0_PKcS4_m_nid_postfix(GuestLocale::Facet* self, std::uint64_t* state, const char* first1, const char* last1, std::size_t count);
void APS5_VABI _ZNSt7codecvtIcc9_MbstatetEC1Em_nid_postfix(GuestLocale::Facet* self, std::size_t refs);
void APS5_VABI _ZNSt7codecvtIcc9_MbstatetEC2Em_nid_postfix(GuestLocale::Facet* self, std::size_t refs);
void APS5_VABI _ZNSt7codecvtIcc9_MbstatetEC1ERKSt8_Locinfom_nid_postfix(GuestLocale::Facet* self, const GuestLocale::LocinfoStorage* info, std::size_t refs);
void APS5_VABI _ZNSt7codecvtIcc9_MbstatetEC2ERKSt8_Locinfom_nid_postfix(GuestLocale::Facet* self, const GuestLocale::LocinfoStorage* info, std::size_t refs);
void APS5_VABI _ZNSt7codecvtIcc9_MbstatetED0Ev_nid_postfix(GuestLocale::Facet* self);
const char* APS5_VABI _ZSt22_Get_future_error_whati_nid_postfix(int code) noexcept;
const char* APS5_VABI sceLibcInternalFutureErrorMap_nid_no_patch(int code) noexcept;
char APS5_VABI _ZNKSt7_MpunctIcE16do_decimal_pointEv_nid_postfix(const GuestLocale::MpunctFacet<char>* self);
char APS5_VABI _ZNKSt7_MpunctIcE16do_thousands_sepEv_nid_postfix(const GuestLocale::MpunctFacet<char>* self);
GuestLocale::String* APS5_VABI _ZNKSt7_MpunctIcE11do_groupingEv_nid_postfix(GuestLocale::String* result, const GuestLocale::MpunctFacet<char>* self);
GuestLocale::String* APS5_VABI _ZNKSt7_MpunctIcE14do_curr_symbolEv_nid_postfix(GuestLocale::String* result, const GuestLocale::MpunctFacet<char>* self);
GuestLocale::String* APS5_VABI _ZNKSt7_MpunctIcE16do_positive_signEv_nid_postfix(GuestLocale::String* result, const GuestLocale::MpunctFacet<char>* self);
GuestLocale::String* APS5_VABI _ZNKSt7_MpunctIcE16do_negative_signEv_nid_postfix(GuestLocale::String* result, const GuestLocale::MpunctFacet<char>* self);
int APS5_VABI _ZNKSt7_MpunctIcE14do_frac_digitsEv_nid_postfix(const GuestLocale::MpunctFacet<char>* self);
GuestLocale::MoneyPattern APS5_VABI _ZNKSt7_MpunctIcE13do_pos_formatEv_nid_postfix(const GuestLocale::MpunctFacet<char>* self);
GuestLocale::MoneyPattern APS5_VABI _ZNKSt7_MpunctIcE13do_neg_formatEv_nid_postfix(const GuestLocale::MpunctFacet<char>* self);
std::uint16_t APS5_VABI _ZNKSt7_MpunctIwE16do_decimal_pointEv_nid_postfix(const GuestLocale::MpunctFacet<std::uint16_t>* self);
std::uint16_t APS5_VABI _ZNKSt7_MpunctIwE16do_thousands_sepEv_nid_postfix(const GuestLocale::MpunctFacet<std::uint16_t>* self);
GuestLocale::String* APS5_VABI _ZNKSt7_MpunctIwE11do_groupingEv_nid_postfix(GuestLocale::String* result, const GuestLocale::MpunctFacet<std::uint16_t>* self);
GuestLocale::String* APS5_VABI _ZNKSt7_MpunctIwE14do_curr_symbolEv_nid_postfix(GuestLocale::String* result, const GuestLocale::MpunctFacet<std::uint16_t>* self);
GuestLocale::String* APS5_VABI _ZNKSt7_MpunctIwE16do_positive_signEv_nid_postfix(GuestLocale::String* result, const GuestLocale::MpunctFacet<std::uint16_t>* self);
GuestLocale::String* APS5_VABI _ZNKSt7_MpunctIwE16do_negative_signEv_nid_postfix(GuestLocale::String* result, const GuestLocale::MpunctFacet<std::uint16_t>* self);
int APS5_VABI _ZNKSt7_MpunctIwE14do_frac_digitsEv_nid_postfix(const GuestLocale::MpunctFacet<std::uint16_t>* self);
GuestLocale::MoneyPattern APS5_VABI _ZNKSt7_MpunctIwE13do_pos_formatEv_nid_postfix(const GuestLocale::MpunctFacet<std::uint16_t>* self);
GuestLocale::MoneyPattern APS5_VABI _ZNKSt7_MpunctIwE13do_neg_formatEv_nid_postfix(const GuestLocale::MpunctFacet<std::uint16_t>* self);
char APS5_VABI sceLibcInternalNumpunctDoDecimalPoint_nid_no_patch(const GuestLocale::NumpunctFacet* self);
char APS5_VABI sceLibcInternalNumpunctDoThousandsSep_nid_no_patch(const GuestLocale::NumpunctFacet* self);
GuestLocale::String* APS5_VABI sceLibcInternalNumpunctDoGrouping_nid_no_patch(GuestLocale::String* result, const GuestLocale::NumpunctFacet* self);
GuestLocale::String* APS5_VABI sceLibcInternalNumpunctDoFalsename_nid_no_patch(GuestLocale::String* result, const GuestLocale::NumpunctFacet* self);
GuestLocale::String* APS5_VABI sceLibcInternalNumpunctDoTruename_nid_no_patch(GuestLocale::String* result, const GuestLocale::NumpunctFacet* self);
char APS5_VABI sceLibcInternalNumpunctDecimalPoint_nid_no_patch(const GuestLocale::NumpunctFacet* self);
char APS5_VABI sceLibcInternalNumpunctThousandsSep_nid_no_patch(const GuestLocale::NumpunctFacet* self);
GuestLocale::String* APS5_VABI sceLibcInternalNumpunctGrouping_nid_no_patch(GuestLocale::String* result, const GuestLocale::NumpunctFacet* self);
GuestLocale::String* APS5_VABI sceLibcInternalNumpunctFalsename_nid_no_patch(GuestLocale::String* result, const GuestLocale::NumpunctFacet* self);
GuestLocale::String* APS5_VABI sceLibcInternalNumpunctTruename_nid_no_patch(GuestLocale::String* result, const GuestLocale::NumpunctFacet* self);
std::uint16_t APS5_VABI sceLibcInternalWideNumpunctDoDecimalPoint_nid_no_patch(const GuestLocale::WideNumpunctFacet* self);
std::uint16_t APS5_VABI sceLibcInternalWideNumpunctDoThousandsSep_nid_no_patch(const GuestLocale::WideNumpunctFacet* self);
GuestLocale::String* APS5_VABI sceLibcInternalWideNumpunctDoGrouping_nid_no_patch(GuestLocale::String* result, const GuestLocale::WideNumpunctFacet* self);
GuestLocale::String* APS5_VABI sceLibcInternalWideNumpunctDoFalsename_nid_no_patch(GuestLocale::String* result, const GuestLocale::WideNumpunctFacet* self);
GuestLocale::String* APS5_VABI sceLibcInternalWideNumpunctDoTruename_nid_no_patch(GuestLocale::String* result, const GuestLocale::WideNumpunctFacet* self);
std::uint16_t APS5_VABI sceLibcInternalWideNumpunctDecimalPoint_nid_no_patch(const GuestLocale::WideNumpunctFacet* self);
std::uint16_t APS5_VABI sceLibcInternalWideNumpunctThousandsSep_nid_no_patch(const GuestLocale::WideNumpunctFacet* self);
GuestLocale::String* APS5_VABI sceLibcInternalWideNumpunctGrouping_nid_no_patch(GuestLocale::String* result, const GuestLocale::WideNumpunctFacet* self);
GuestLocale::String* APS5_VABI sceLibcInternalWideNumpunctFalsename_nid_no_patch(GuestLocale::String* result, const GuestLocale::WideNumpunctFacet* self);
GuestLocale::String* APS5_VABI sceLibcInternalWideNumpunctTruename_nid_no_patch(GuestLocale::String* result, const GuestLocale::WideNumpunctFacet* self);
GuestLocale::InputIterator APS5_VABI _ZNKSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE3getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERe_nid_postfix(const GuestLocale::Facet* self, GuestLocale::InputIterator first, GuestLocale::InputIterator last, bool international, GuestLocale::IosBase* stream, std::int32_t* state, long double* value);
GuestLocale::InputIterator APS5_VABI _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE3getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERe_nid_postfix(const GuestLocale::Facet* self, GuestLocale::InputIterator first, GuestLocale::InputIterator last, bool international, GuestLocale::IosBase* stream, std::int32_t* state, long double* value);
GuestLocale::InputIterator APS5_VABI _ZNKSt9money_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE3getES3_S3_bRSt8ios_baseRNSt5_IosbIiE8_IostateERSbIwS2_SaIwEE_nid_postfix(const GuestLocale::Facet* self, GuestLocale::InputIterator first, GuestLocale::InputIterator last, bool international, GuestLocale::IosBase* stream, std::int32_t* state, void* value);
void APS5_VABI _ZNSt8messagesIcEC1EPKcm_nid_postfix(void* self, const char* localeName, std::size_t references);
void APS5_VABI _ZNSt8messagesIcEC1ERKSt8_Locinfom_nid_postfix(void* self, const GuestLocale::LocinfoStorage* locinfo, std::size_t references);
void APS5_VABI _ZNSt8messagesIcEC2ERKSt8_Locinfom_nid_postfix(void* self, const GuestLocale::LocinfoStorage* locinfo, std::size_t references);
void APS5_VABI _ZNSt8messagesIcEC2Em_nid_postfix(void* self, std::size_t references);
void APS5_VABI _ZNSt8messagesIwEC1EPKcm_nid_postfix(void* self, const char* localeName, std::size_t references);
void APS5_VABI _ZNSt8messagesIwEC1ERKSt8_Locinfom_nid_postfix(void* self, const GuestLocale::LocinfoStorage* locinfo, std::size_t references);
void APS5_VABI _ZNSt8messagesIwEC2Em_nid_postfix(void* self, std::size_t references);
void APS5_VABI _ZNSt8messagesIcEC1Em_nid_postfix(void* self, std::size_t references);
void APS5_VABI _ZNSt8messagesIcEC2EPKcm_nid_postfix(void* self, const char* localeName, std::size_t references);
void APS5_VABI _ZNSt8messagesIwEC1Em_nid_postfix(void* self, std::size_t references);
void APS5_VABI _ZNSt8messagesIwEC2EPKcm_nid_postfix(void* self, const char* localeName, std::size_t references);
void APS5_VABI _ZNSt8messagesIwEC2ERKSt8_Locinfom_nid_postfix(void* self, const GuestLocale::LocinfoStorage* locinfo, std::size_t references);
std::size_t APS5_VABI _ZNSt8messagesIcE7_GetcatEPPKNSt6locale5facetEPKS1__nid_postfix(GuestLocale::Facet** facet, const GuestLocale::Implementation* const* locale);
std::size_t APS5_VABI _ZNSt8messagesIwE7_GetcatEPPKNSt6locale5facetEPKS1__nid_postfix(GuestLocale::Facet** facet, const GuestLocale::Implementation* const* locale);
GuestLocale::OutputIterator APS5_VABI _ZNKSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE3putES3_bRSt8ios_basece_nid_postfix(const GuestLocale::Facet* self, GuestLocale::OutputIterator out, bool international, GuestLocale::IosBase* stream, char fill, long double units);
GuestLocale::OutputIterator APS5_VABI _ZNKSt9money_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE3putES3_bRSt8ios_basecRKSs_nid_postfix(const GuestLocale::Facet* self, GuestLocale::OutputIterator out, bool international, GuestLocale::IosBase* stream, char fill, const GuestLocale::String* digits);
GuestLocale::OutputIterator APS5_VABI _ZNKSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE3putES3_bRSt8ios_basewe_nid_postfix(const GuestLocale::Facet* self, GuestLocale::OutputIterator out, bool international, GuestLocale::IosBase* stream, std::uint16_t fill, long double units);
GuestLocale::OutputIterator APS5_VABI _ZNKSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE3putES3_bRSt8ios_basewRKSbIwS2_SaIwEE_nid_postfix(const GuestLocale::Facet* self, GuestLocale::OutputIterator out, bool international, GuestLocale::IosBase* stream, std::uint16_t fill, const void* digits);

int APS5_VABI sceLibcMspaceSetMallocCallback();
int APS5_VABI sceLibcPafMspaceReportMemoryBlocks();
int APS5_VABI sceLibcHeapSetAddressRangeCallback();
int APS5_VABI sceLibcPafMspaceTrim();
int APS5_VABI sceLibcHeapMutexCalloc();
int APS5_VABI sceLibcInternalSetMallocCallback();
int APS5_VABI sceLibcHeapSetTraceMarker();
int APS5_VABI sceLibcPafMspaceCheckMemoryBounds();
int APS5_VABI sceLibcHeapUnsetTraceMarker();
int APS5_VABI sceLibcHeapGetAddressRanges();
int APS5_VABI sceLibcHeapMutexFree();
[[noreturn]] void APS5_VABI __longjmp_nid_postfix(std::uint64_t* buffer, int value);
void APS5_VABI _thread_init_nid_postfix(void);
void APS5_VABI _thread_init_stub_nid_postfix(void);
void APS5_VABI _malloc_thread_cleanup_nid_postfix(void);
void APS5_VABI _rtld_atfork_post_nid_postfix(int* locks);
int APS5_VABI _rtld_addr_phdr_nid_postfix(const void* address, void* info);
void APS5_VABI _ZNSt7num_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE5_InitERKSt8_Locinfo_nid_postfix(void* self, const void* locinfo);
void APS5_VABI _ZNSt9money_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEED1Ev_nid_postfix(void* self);
void APS5_VABI _ZNSt7num_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEED2Ev_nid_postfix(void* self);
void APS5_VABI _ZNSt8messagesIwE5_InitERKSt8_Locinfo_nid_postfix(void* self, const void* locinfo);
void APS5_VABI _ZNSt8time_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEED2Ev_nid_postfix(void* self);
void APS5_VABI _ZNSt7codecvtIcc9_MbstatetED2Ev_nid_postfix(void* self);
void APS5_VABI _ZNSt8time_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEED2Ev_nid_postfix(void* self);
void APS5_VABI _ZNSt8time_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEED1Ev_nid_postfix(void* self);
void APS5_VABI _ZNSt8time_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEED1Ev_nid_postfix(void* self);
void APS5_VABI _ZNSt7codecvtIDsc9_MbstatetED1Ev_nid_postfix(void* self);
void APS5_VABI _ZNSt7codecvtIcc9_MbstatetE5_InitERKSt8_Locinfo_nid_postfix(void* self, const void* locinfo);
void APS5_VABI _ZNSt9money_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEED1Ev_nid_postfix(void* self);
void APS5_VABI _ZNSt7num_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE5_InitERKSt8_Locinfo_nid_postfix(void* self, const void* locinfo);
bool APS5_VABI sceLibcInternalPending3_016_nid_no_patch(const void* self);
int APS5_VABI sceLibcInternalPending3_017_nid_no_patch(const void* self, void* state, const char* first1, const char* last1, const char** mid1, char32_t* first2, char32_t* last2, char32_t** mid2);
int APS5_VABI sceLibcInternalPending3_018_nid_no_patch(const void* self, void* state, const char32_t* first1, const char32_t* last1, const char32_t** mid1, char* first2, char* last2, char** mid2);
int APS5_VABI sceLibcInternalPending3_019_nid_no_patch(const void* self, void* state, const char* first, const char* last, std::size_t count);
int APS5_VABI sceLibcInternalPending3_021_nid_no_patch(const void* self);
bool APS5_VABI sceLibcInternalPending3_023_nid_no_patch(const void* self);
int APS5_VABI sceLibcInternalPending3_024_nid_no_patch(const void* self, void* state, const char* first1, const char* last1, const char** mid1, char16_t* first2, char16_t* last2, char16_t** mid2);
int APS5_VABI sceLibcInternalPending3_025_nid_no_patch(const void* self, void* state, const char16_t* first1, const char16_t* last1, const char16_t** mid1, char* first2, char* last2, char** mid2);
int APS5_VABI _ZNKSt7codecvtIDsc9_MbstatetE9do_lengthERS0_PKcS4_m_nid_postfix(const void* self, void* state, const char* first, const char* last, std::size_t count);
int APS5_VABI sceLibcInternalPending3_037_nid_no_patch(const void* self);
int APS5_VABI sceLibcInternalPending3_038_nid_no_patch(const void* self);
bool APS5_VABI sceLibcInternalPending3_039_nid_no_patch(const void* self);
void APS5_VABI sceLibcInternalPending4_005_nid_no_patch(const void* self, int catalog);
void* APS5_VABI sceLibcInternalPending4_006_nid_no_patch(void* result, const void* self, int catalog, int set, int message, const void* fallback);
int APS5_VABI sceLibcInternalPending4_007_nid_no_patch(const void* self, const void* name, const void* locale);
void APS5_VABI sceLibcInternalPending4_008_nid_no_patch(const void* self, int catalog);
void* APS5_VABI sceLibcInternalPending4_009_nid_no_patch(void* result, const void* self, int catalog, int set, int message, const void* fallback);
int APS5_VABI sceLibcInternalPending4_010_nid_no_patch(const void* self, const void* name, const void* locale);
void APS5_VABI sceLibcInternalPending4_011_nid_no_patch(const void* self, int catalog);
void* APS5_VABI sceLibcInternalPending4_012_nid_no_patch(void* result, const void* self, int catalog, int set, int message, const void* fallback);
int APS5_VABI sceLibcInternalPending4_013_nid_no_patch(const void* self, const void* name, const void* locale);
void APS5_VABI sceLibcInternalPending4_014_nid_no_patch(const void* self, int catalog);

using LibcUnexpectedHandler = void (*)();

LibcUnexpectedHandler APS5_VABI _ZSt14set_unexpectedPFvvE_nid_postfix(LibcUnexpectedHandler handler);
LibcUnexpectedHandler APS5_VABI _ZSt14get_unexpectedv_nid_postfix();
[[noreturn]] void APS5_VABI _ZSt10unexpectedv_nid_postfix();
void APS5_VABI _ZNSt16nested_exceptionD0Ev_nid_postfix(void* self);
void APS5_VABI _ZNSt16nested_exceptionD1Ev_nid_postfix(void* self);
void APS5_VABI _ZNSt16nested_exceptionD2Ev_nid_postfix(void* self);
GuestLocaleFacade* APS5_VABI _ZNSt6locale6globalERKS__nid_postfix(GuestLocaleFacade* result, const GuestLocaleFacade* locale);
void APS5_VABI _ZNSt6locale7_LocimpC2Eb_nid_postfix(GuestLocale::Implementation* self, bool transparent);
void APS5_VABI _ZNSt8_LocinfoC1EiPKc_nid_postfix(GuestLocale::LocinfoStorage* self, int category, const char* localeName);


}
