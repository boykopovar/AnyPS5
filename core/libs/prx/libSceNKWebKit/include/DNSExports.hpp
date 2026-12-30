#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/DNSAbi.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

#include <cstdint>

extern "C" {

void APS5_VABI _ZN7WebCore10resolveDNSERKN3WTF6StringEmONS0_17CompletionHandlerIFvONSt12experimental15fundamentals_v38expectedINS0_6VectorINS_9IPAddressELm0ENS0_15CrashOnOverflowELm16ENS0_10FastMallocEEENS_8DNSErrorEEEEEE(
    const NKWebKit::WtfAbi::String* hostname, std::uint64_t identifier, NKWebKit::NetworkAbi::DNSCompletionHandler* completionHandler);

}
