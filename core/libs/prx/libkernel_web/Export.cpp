#include <cstdint>
#include <cstddef>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libkernel_web/include/Api.hpp"
#include "prx/libkernel/include/LibKernelSysProviders.hpp"
#include "prx/libkernel_sys/include/AdditionalExports.hpp"
#include "prx/libkernel_sys/include/Api.hpp"
#include "prx/libkernel/include/Api.hpp"

extern "C" {

APS5_DUMMY_FUN

int APS5_VABI __freeze_nid_disambig1_nid_postfix() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

std::uint64_t APS5_VABI __sceKernelGetGPI_nid_disambig1_nid_postfix() {
    return sceKernelGetGPI_nid_no_patch();
}

int APS5_VABI __sys_debug_init_nid_disambig1_nid_postfix() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI __sys_dl_get_info_nid_disambig1_nid_postfix() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI __sys_dl_get_info_2_nid_disambig1_nid_postfix() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI __sys_dl_get_list_nid_disambig1_nid_postfix() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI __sys_dl_get_metadata_nid_disambig1_nid_postfix() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI __sys_dynlib_get_info2_nid_disambig1_nid_postfix() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI __sys_dynlib_get_info_for_libdbg_nid_disambig1_nid_postfix() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI __sys_dynlib_get_list2_nid_disambig1_nid_postfix() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI __sys_dynlib_get_list_for_libdbg_nid_disambig1_nid_postfix() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI __sys_dynlib_load_prx_nid_disambig1_nid_postfix() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI __sys_get_proc_type_info_nid_disambig1_nid_postfix() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

std::uint64_t APS5_VABI __sys_is_development_mode_nid_disambig1_nid_postfix() {
    return GuestIsDevelopmentMode_nid_no_patch();
}

int APS5_VABI __sys_kqueueex_nid_disambig1_nid_postfix() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI __sys_namedobj_create_nid_disambig1_nid_postfix(const char* name, void* object, std::uint32_t type) {
    return GuestNamedObjectCreate_nid_no_patch(name, object, type);
}

int APS5_VABI __sys_namedobj_delete_nid_disambig1_nid_postfix(std::uint32_t id, std::uint32_t type) {
    return GuestNamedObjectDelete_nid_no_patch(id, type);
}

int APS5_VABI __sys_netabort_nid_disambig1_nid_postfix() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI __sys_netcontrol_nid_disambig1_nid_postfix() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI __sys_netgetiflist_nid_disambig1_nid_postfix() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI __sys_netgetsockinfo_nid_disambig1_nid_postfix() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI __sys_opmc_disable_nid_disambig1_nid_postfix() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI __sys_opmc_enable_nid_disambig1_nid_postfix() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI __sys_opmc_get_ctr_nid_disambig1_nid_postfix() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI __sys_opmc_get_hw_nid_disambig1_nid_postfix() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI __sys_opmc_set_ctl_nid_disambig1_nid_postfix() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI __sys_opmc_set_ctr_nid_disambig1_nid_postfix() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI __sys_opmc_set_hw_nid_disambig1_nid_postfix() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI __sys_osem_close_nid_disambig1_nid_postfix() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI __sys_osem_open_nid_disambig1_nid_postfix() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI __sys_randomized_path_nid_disambig1_nid_postfix(const char* set, char* get, std::size_t* length) {
    return GuestRandomizedPath_nid_no_patch(set, get, length);
}

int APS5_VABI __sys_rdup_nid_disambig1_nid_postfix(int pid, int fd) {
    return GuestRdup_nid_no_patch(pid, fd);
}

int APS5_VABI __sys_regmgr_call_nid_disambig1_nid_postfix() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI __sys_set_uevt_nid_disambig1_nid_postfix() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI __sys_socketclose_nid_disambig1_nid_postfix(int s) {
    return GuestSocketClose_nid_no_patch(s);
}

int APS5_VABI __sys_test_debug_rwmem_nid_disambig1_nid_postfix() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI __sys_workaround8849_nid_disambig1_nid_postfix() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI _dup2_nid_disambig1_nid_postfix(int from, int to) {
    return GuestDup2_nid_no_patch(from, to);
}

int APS5_VABI _execve_nid_disambig1_nid_postfix(const char* path, char* const* argv, char* const* envp) {
    return GuestExecve_nid_no_patch(path, argv, envp);
}

int APS5_VABI _execvpe_nid_disambig1_nid_postfix(const char* name, char* const* argv, char* const* envp) {
    return GuestExecvpe_nid_no_patch(name, argv, envp);
}

int APS5_VABI _wait4_nid_disambig1_nid_postfix(int pid, int* status, int options, void* usage) {
    return wait4_nid_postfix(pid, status, options, usage);
}

extern GuestSignalSet _sigintr_nid_postfix;

GuestSignalSet _sigintr_nid_disambig1_nid_postfix{};

std::uintptr_t __stack_chk_guard_nid_disambig1_nid_postfix = 0xDEADBEEFCAFEBABEull;

int APS5_VABI sceKernelGetPrefixVersion() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceKernelIccGetThermalAlert() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

}
