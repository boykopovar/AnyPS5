#ifndef CORE_LIBS_PRX_LIBC_INCLUDE_SHUTDOWN_HPP
#define CORE_LIBS_PRX_LIBC_INCLUDE_SHUTDOWN_HPP

#include <stop_token>

class ProcessShutdown final {};

extern "C" void LibcRegisterShutdown_nid_postfix(void (*callback)());
extern "C" bool LibcTryRegisterShutdownWithWaitHooks_nid_no_patch(void (*callback)(), void (*beforeWait)(), void (*afterWait)());
extern "C" void LibcRunShutdown_nid_postfix();
extern "C" std::stop_token LibcShutdownToken_nid_postfix();
extern "C" void LibcRequestShutdown_nid_postfix();
extern "C" void LibcRequestExit_nid_postfix(int code);
extern "C" [[noreturn]] void LibcAwaitExit_nid_postfix();
extern "C" void LibcStartExit_nid_postfix();
extern "C" bool LibcExitStarted_nid_no_patch();
extern "C" [[noreturn]] void LibcExit_nid_no_patch(int code);
extern "C" [[noreturn]] void LibcExitWithoutHandlers_nid_no_patch(int code);
extern "C" [[noreturn]] void LibcTerminate_nid_no_patch(int code);
extern "C" [[noreturn]] void LibcExitFrom_nid_no_patch(int code, void* caller);
extern "C" [[noreturn]] void LibcTerminateFrom_nid_no_patch(int code, void* caller);
extern "C" [[noreturn]] void LibcAbortFrom_nid_no_patch(void* caller);
extern "C" void LibcSetEndFlush_nid_no_patch(void (*flush)());
extern "C" void LibcRunEndFlush_nid_no_patch();
extern "C" void LibcSetCrashHint_nid_no_patch(const char* text);
extern "C" const char* LibcCrashHint_nid_no_patch();
extern "C" void LibcSetExitDrain_nid_no_patch(void (*drain)());
extern "C" void LogFileFlush_nid_no_patch();
extern "C" void LogFileRelease_nid_no_patch();

#endif
