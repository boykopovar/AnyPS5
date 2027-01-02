# libc

## add Unknown function info

- [monitorx::EmulateRip](../../../core/libs/prx/libc/include/MonitorxEmulation.hpp) (libc) treats MONITORX (`0F 01 FA`) as a no-op and MWAITX (`0F 01 FB`) as `pause` plus advancing RIP on Windows and Linux x86-64 hosts whose CPUs raise an illegal-instruction fault; this host fallback covers code that static `--to-intel` conversion cannot rewrite, matching its lowering without modeling console `#GP(0)` checks on reserved ECX bits or power-saving wait states. It intentionally runs before registered `SIGILL` and host fault handlers (matching console hardware where valid encodings do not fault, while illegal prefixes still reach handlers); set `APS5_NO_MONITORX_EMULATION=1` to restore pre-emulation fault delivery.
