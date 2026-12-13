#ifndef CORE_LIBS_PRX_LIBSCEAGC_INCLUDE_VSHTRAPS_HPP
#define CORE_LIBS_PRX_LIBSCEAGC_INCLUDE_VSHTRAPS_HPP

extern "C" [[noreturn]] void AgcVshTrap_nid_no_patch(const char* funcName);

#ifdef APS5_AGC_VSH
#define APS5_AGC_VSH_TRAP() AgcVshTrap_nid_no_patch(__func__)
#else
#define APS5_AGC_VSH_TRAP() ((void)0)
#endif

#endif
