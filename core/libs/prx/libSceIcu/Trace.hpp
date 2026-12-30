#pragma once

#include "SceTypes.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdint>

namespace Icu {
using TraceEntry = void (APS5_VABI*)(const void* context, std::int32_t function);
using TraceExit = void (APS5_VABI*)(const void* context, std::int32_t function, const char* format, VaList* arguments);
using TraceData = void (APS5_VABI*)(const void* context, std::int32_t function, std::int32_t level, const char* format, VaList* arguments);
} // namespace Icu

extern "C" {
void IcuTraceCleanup_nid_no_patch();
void APS5_VABI utrace_entry_nid_postfix(std::int32_t function);
void APS5_VABI utrace_exit_nid_postfix(std::int32_t function, std::int32_t returnType, ...);
void APS5_VABI utrace_data_nid_postfix(std::int32_t function, std::int32_t level, const char* format, ...);
std::int32_t APS5_VABI utrace_vformat_nid_postfix(char* buffer, std::int32_t capacity, std::int32_t indent, const char* format, VaList* arguments);
std::int32_t APS5_VABI utrace_format_nid_postfix(char* buffer, std::int32_t capacity, std::int32_t indent, const char* format, ...);
void APS5_VABI utrace_setFunctions_nid_postfix(const void* context, Icu::TraceEntry entry, Icu::TraceExit exit, Icu::TraceData data);
void APS5_VABI utrace_getFunctions_nid_postfix(const void** context, Icu::TraceEntry* entry, Icu::TraceExit* exit, Icu::TraceData* data);
void APS5_VABI utrace_setLevel_nid_postfix(std::int32_t level);
std::int32_t APS5_VABI utrace_getLevel_nid_postfix();
const char* APS5_VABI utrace_functionName_nid_postfix(std::int32_t function);
}
