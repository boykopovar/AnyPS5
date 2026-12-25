// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WTF/wtf/MemoryPressureHandler.cpp
// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/unix/MemoryPressureHandlerUnix.cpp
/*
 * Copyright (C) 2011-2017 Apple Inc. All Rights Reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

/*
 * Copyright (C) 2011, 2012 Apple Inc. All Rights Reserved.
 * Copyright (C) 2014 Raspberry Pi Foundation. All Rights Reserved.
 * Copyright (C) 2018 Igalia S.L.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/WtfMemoryPressureExports.hpp"
#include "prx/libSceNKWebKit/include/WtfRunLoopExports.hpp"
#include "prx/libSceNKWebKit/include/WtfSystemExports.hpp"
#include "prx/libSceNKWebKit/src/RunLoop.hpp"
#include "prx/libc/include/General.hpp"

#include <algorithm>
#include <atomic>
#include <new>
#include <optional>
#include <utility>

using namespace NKWebKit::WtfAbi;

namespace {

constexpr std::size_t MB = 1024 * 1024;
constexpr std::size_t GB = 1024 * MB;
constexpr double ConservativeThresholdFraction = 0.33;
constexpr double StrictThresholdFraction = 0.5;
constexpr double PollInterval = 30;
constexpr double MinimumHoldOffTime = 5;
constexpr double MaximumHoldOffTime = 30;
constexpr std::size_t MinimumBytesFreedToUseMinimumHoldOffTime = MB;
constexpr double HoldOffMultiplier = 20;

template<typename TObject>
TObject& Checked(TObject* object, const char* function) {
    if (!object) GuestFault_nid_no_patch(function);
    return *object;
}

void StatusChanged(MemoryPressureHandler& handler) {
    MemoryStatusCallable* callback = handler.memoryPressureStatusChangedCallback;
    if (callback) callback->vtable->call(callback, static_cast<std::uint32_t>(handler.memoryPressureStatus));
}

void SetStatus(MemoryPressureHandler& handler, MemoryPressureStatus status) {
    if (std::atomic_ref(handler.memoryPressureStatus).exchange(status) != status) StatusChanged(handler);
}

void ReleaseMemory(MemoryPressureHandler& handler, Critical critical, Synchronous synchronous) {
    if (LowMemoryCallable* callback = handler.lowMemoryHandler) callback->vtable->call(callback, static_cast<std::uint32_t>(critical), static_cast<std::uint32_t>(synchronous));
}

std::size_t InactiveProcessLimit(const MemoryPressureHandler& handler) {
    return std::min(3 * GB + handler.pageCount * GB, static_cast<std::size_t>(static_cast<double>(_ZN3WTF7ramSizeEv()) * 0.9));
}

std::optional<std::size_t> KillThreshold(const MemoryPressureHandler& handler) {
    const MemoryPressureConfiguration& configuration = handler.configuration;
    if (configuration.killThresholdFraction.hasValue) return static_cast<std::size_t>(static_cast<double>(configuration.baseThreshold) * configuration.killThresholdFraction.value);
    if (handler.processState == WebsamProcessState::Active) return std::nullopt;
    return InactiveProcessLimit(handler);
}

MemoryUsagePolicy PolicyForFootprint(const MemoryPressureHandler& handler, std::size_t footprint) {
    const auto threshold = [&](double fraction) { return static_cast<std::size_t>(static_cast<double>(handler.configuration.baseThreshold) * fraction); };
    if (footprint >= threshold(handler.configuration.strictThresholdFraction)) return MemoryUsagePolicy::Strict;
    if (footprint >= threshold(handler.configuration.conservativeThresholdFraction)) return MemoryUsagePolicy::Conservative;
    return MemoryUsagePolicy::Unrestricted;
}

void SetPolicyForFootprint(MemoryPressureHandler& handler, std::size_t footprint) {
    const MemoryUsagePolicy policy = PolicyForFootprint(handler, footprint);
    if (policy == handler.memoryUsagePolicy) return;
    handler.memoryUsagePolicy = policy;
    StatusChanged(handler);
}

void ShrinkOrDie(MemoryPressureHandler& handler, std::size_t killThreshold) {
    ReleaseMemory(handler, Critical::Yes, Synchronous::Yes);
    const std::size_t footprint = _ZN3WTF15memoryFootprintEv();
    if (footprint < killThreshold) {
        SetPolicyForFootprint(handler, footprint);
        return;
    }
    WTFLogAlways("Unable to shrink memory footprint of process (%zu MB) below the kill thresold (%zu MB). Killed\n", footprint / MB, killThreshold / MB);
    VoidCallableWrapper& kill = Checked(handler.memoryKillCallback, "WTF::MemoryPressureHandler::shrinkOrDie");
    kill.vtable->call(&kill);
}

void ReportInactiveLimitExceededWhileActive(MemoryPressureHandler& handler) {
    if (handler.hasReportedInactiveLimitExceededWhileActive) return;
    if (VoidCallableWrapper* callback = handler.inactiveLimitExceededWhileActiveCallback) callback->vtable->call(callback);
    handler.hasReportedInactiveLimitExceededWhileActive = true;
}

void MeasureMemory(MemoryPressureHandler& handler) {
    const std::size_t footprint = _ZN3WTF15memoryFootprintEv();
    const std::optional<std::size_t> killThreshold = KillThreshold(handler);
    if (killThreshold && footprint >= *killThreshold) {
        ShrinkOrDie(handler, *killThreshold);
        return;
    }
    SetPolicyForFootprint(handler, footprint);
    if (handler.memoryUsagePolicy != MemoryUsagePolicy::Unrestricted) ReleaseMemory(handler, handler.memoryUsagePolicy == MemoryUsagePolicy::Strict ? Critical::Yes : Critical::No, Synchronous::No);
    if (handler.processState == WebsamProcessState::Active && footprint > InactiveProcessLimit(handler)) ReportInactiveLimitExceededWhileActive(handler);
    else handler.hasReportedInactiveLimitExceededWhileActive = false;
}

void Uninstall(MemoryPressureHandler& handler) {
    if (!handler.isInstalled) return;
    _ZN3WTF7RunLoop9TimerBase4stopEv(&handler.holdOffTimer.base);
    handler.isInstalled = false;
}

void RespondToMemoryPressure(MemoryPressureHandler& handler, Critical critical, Synchronous synchronous) {
    Uninstall(handler);
    const double startTime = _ZN3WTF13MonotonicTime3nowEv().m_value;
    const std::size_t before = _ZN3WTF15memoryFootprintEv();
    ReleaseMemory(handler, critical, synchronous);
    const std::size_t after = _ZN3WTF15memoryFootprintEv();
    double holdOffTime = MaximumHoldOffTime;
    if (before > after && before - after >= MinimumBytesFreedToUseMinimumHoldOffTime) holdOffTime = (_ZN3WTF13MonotonicTime3nowEv().m_value - startTime) * HoldOffMultiplier;
    _ZN3WTF7RunLoop9TimerBase5startENS_7SecondsEb(&handler.holdOffTimer.base, std::max(holdOffTime, MinimumHoldOffTime), false);
}

void APS5_VABI CompleteTimerDestructor_nid_no_patch(TimerBase* self) {
    _ZN3WTF7RunLoop9TimerBaseD2Ev(self);
}

void APS5_VABI DeletingTimerDestructor_nid_no_patch(TimerBase* self) {
    _ZN3WTF7RunLoop9TimerBaseD2Ev(self);
    _ZN3WTF8fastFreeEPv(self);
}

void APS5_VABI MeasurementTimerFired_nid_no_patch(TimerBase*) {
    MeasureMemory(*_ZN3WTF21MemoryPressureHandler9singletonEv());
}

void APS5_VABI HoldOffTimerFired_nid_no_patch(TimerBase*) {
    _ZN3WTF21MemoryPressureHandler7installEv(_ZN3WTF21MemoryPressureHandler9singletonEv());
}

const TimerBaseVtable measurementTimerVtable = {
    &CompleteTimerDestructor_nid_no_patch,
    &DeletingTimerDestructor_nid_no_patch,
    &MeasurementTimerFired_nid_no_patch,
};

const TimerBaseVtable holdOffTimerVtable = {
    &CompleteTimerDestructor_nid_no_patch,
    &DeletingTimerDestructor_nid_no_patch,
    &HoldOffTimerFired_nid_no_patch,
};

void ConstructTimer(FunctionTimer& timer, const TimerBaseVtable& vtable) {
    _ZN3WTF7RunLoop9TimerBaseC2ERS0_(&timer.base, _ZN3WTF7RunLoop4mainEv());
    timer.base.vtable = &vtable;
}

struct HandlerSingleton {
    HandlerSingleton() {
        handler.shouldLogMemoryPressureEvents = true;
        handler.processState = WebsamProcessState::Inactive;
        handler.configuration = {std::min<std::size_t>(3 * GB, _ZN3WTF7ramSizeEv()), ConservativeThresholdFraction, StrictThresholdFraction, {}, PollInterval};
        ConstructTimer(handler.holdOffTimer, holdOffTimerVtable);
    }

    MemoryPressureHandler handler{};
};

void DestroyMeasurementTimer(MemoryPressureHandler& handler) {
    if (FunctionTimer* timer = std::exchange(handler.measurementTimer, nullptr)) timer->base.vtable->deletingDestructor(&timer->base);
}

}  // namespace

extern "C" {

MemoryPressureHandler* APS5_VABI _ZN3WTF21MemoryPressureHandler9singletonEv() {
    static HandlerSingleton singleton;
    return &singleton.handler;
}

void APS5_VABI _ZN3WTF21MemoryPressureHandler12setPageCountEj(unsigned pageCount) {
    _ZN3WTF21MemoryPressureHandler9singletonEv()->pageCount = pageCount;
}

void APS5_VABI _ZN3WTF21MemoryPressureHandler7installEv(MemoryPressureHandler* self) {
    MemoryPressureHandler& handler = Checked(self, __func__);
    if (handler.isInstalled || _ZNK3WTF7RunLoop9TimerBase8isActiveEv(&handler.holdOffTimer.base)) return;
    handler.isInstalled = true;
}

void APS5_VABI _ZN3WTF21MemoryPressureHandler33setShouldUsePeriodicMemoryMonitorEb(MemoryPressureHandler* self, bool use) {
    MemoryPressureHandler& handler = Checked(self, __func__);
    if (!_ZN3WTF19isFastMallocEnabledEv()) return;
    if (!use) {
        DestroyMeasurementTimer(handler);
        return;
    }
    auto* timer = new (_ZN3WTF10fastMallocEm(sizeof(FunctionTimer))) FunctionTimer{};
    ConstructTimer(*timer, measurementTimerVtable);
    DestroyMeasurementTimer(handler);
    handler.measurementTimer = timer;
    _ZN3WTF7RunLoop9TimerBase5startENS_7SecondsEb(&timer->base, std::max(handler.configuration.pollInterval, 0.0), true);
}

void APS5_VABI _ZN3WTF21MemoryPressureHandler26triggerMemoryPressureEventEb(MemoryPressureHandler* self, bool isCritical) {
    MemoryPressureHandler& handler = Checked(self, __func__);
    if (!handler.isInstalled) return;
    SetStatus(handler, MemoryPressureStatus::SystemCritical);
    const auto respond = [&handler, isCritical] { RespondToMemoryPressure(handler, isCritical ? Critical::Yes : Critical::No, Synchronous::No); };
    if (_ZN3WTF12isMainThreadEv()) respond();
    else NKWebKit::DispatchOnMainRunLoop(respond);
    SetStatus(handler, MemoryPressureStatus::Normal);
}

MemoryUsagePolicy APS5_VABI _ZN3WTF21MemoryPressureHandler24currentMemoryUsagePolicyEv(MemoryPressureHandler* self) {
    return PolicyForFootprint(Checked(self, __func__), _ZN3WTF15memoryFootprintEv());
}

void APS5_VABI _ZN3WTF21MemoryPressureHandler13releaseMemoryENS_8CriticalENS_11SynchronousE(MemoryPressureHandler* self, Critical critical, Synchronous synchronous) {
    ReleaseMemory(Checked(self, __func__), critical, synchronous);
}

void APS5_VABI _ZN3WTF21MemoryPressureHandler28beginSimulatedMemoryPressureEv(MemoryPressureHandler* self) {
    MemoryPressureHandler& handler = Checked(self, __func__);
    if (handler.isSimulatingMemoryPressure) return;
    handler.isSimulatingMemoryPressure = true;
    StatusChanged(handler);
    RespondToMemoryPressure(handler, Critical::Yes, Synchronous::Yes);
}

void APS5_VABI _ZN3WTF21MemoryPressureHandler26endSimulatedMemoryPressureEv(MemoryPressureHandler* self) {
    MemoryPressureHandler& handler = Checked(self, __func__);
    if (!handler.isSimulatingMemoryPressure) return;
    handler.isSimulatingMemoryPressure = false;
    StatusChanged(handler);
}

void APS5_VABI _ZN3WTF21MemoryPressureHandler15setProcessStateENS_18WebsamProcessStateE(MemoryPressureHandler* self, WebsamProcessState state) {
    Checked(self, __func__).processState = state;
}

}
