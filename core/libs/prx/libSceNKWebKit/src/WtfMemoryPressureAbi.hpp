// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WTF/wtf/MemoryPressureHandler.h
/*
 * Copyright (C) 2011-2017 Apple Inc. All Rights Reserved.
 * Copyright (C) 2014 Raspberry Pi Foundation. All Rights Reserved.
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

#pragma once

#include "prx/libSceNKWebKit/src/WtfRunLoopAbi.hpp"

#include <cstddef>
#include <cstdint>

namespace NKWebKit::WtfAbi {

enum class MemoryPressureStatus : std::uint8_t { Normal, SystemWarning, SystemCritical, ProcessLimitWarning, ProcessLimitCritical };

enum class MemoryUsagePolicy : std::uint8_t { Unrestricted, Conservative, Strict };

enum class WebsamProcessState : std::uint8_t { Active, Inactive };

enum class Critical : bool { No, Yes };

enum class Synchronous : bool { No, Yes };

struct MemoryStatusCallable;

struct MemoryStatusCallableVtable {
    void (APS5_VABI* completeDestructor)(MemoryStatusCallable* self);
    void (APS5_VABI* deletingDestructor)(MemoryStatusCallable* self);
    void (APS5_VABI* call)(MemoryStatusCallable* self, std::uint32_t status);
};

struct MemoryStatusCallable {
    const MemoryStatusCallableVtable* vtable;
};

struct LowMemoryCallable;

struct LowMemoryCallableVtable {
    void (APS5_VABI* completeDestructor)(LowMemoryCallable* self);
    void (APS5_VABI* deletingDestructor)(LowMemoryCallable* self);
    void (APS5_VABI* call)(LowMemoryCallable* self, std::uint32_t critical, std::uint32_t synchronous);
};

struct LowMemoryCallable {
    const LowMemoryCallableVtable* vtable;
};

struct OptionalFraction {
    double value;
    bool hasValue;
};

struct MemoryPressureConfiguration {
    std::size_t baseThreshold;
    double conservativeThresholdFraction;
    double strictThresholdFraction;
    OptionalFraction killThresholdFraction;
    double pollInterval;
};

struct FunctionTimer {
    TimerBase base;
    VoidCallableWrapper* function;
};

struct MemberFunctionTimer {
    TimerBase base;
    void* function;
    std::ptrdiff_t adjustment;
    void* object;
};

struct MemoryPressureHandler;

struct MemoryPressureHandler610 {
    unsigned pageCount;
    bool isUnderMemoryPressure;
    bool isInstalled;
    bool isSimulatingMemoryPressure;
    bool shouldLogMemoryPressureEvents;
    bool hasReportedInactiveLimitExceededWhileActive;
    WebsamProcessState processState;
    MemoryUsagePolicy memoryUsagePolicy;
    FunctionTimer* measurementTimer;
    VoidCallableWrapper* memoryKillCallback;
    MemoryStatusCallable* memoryPressureStatusChangedCallback;
    VoidCallableWrapper* inactiveLimitExceededWhileActiveCallback;
    LowMemoryCallable* lowMemoryHandler;
    MemberFunctionTimer holdOffTimer;
};

struct MemoryPressureHandler613 {
    unsigned pageCount;
    MemoryPressureStatus memoryPressureStatus;
    bool isInstalled;
    bool isSimulatingMemoryPressure;
    bool shouldLogMemoryPressureEvents;
    bool hasReportedInactiveLimitExceededWhileActive;
    WebsamProcessState processState;
    MemoryUsagePolicy memoryUsagePolicy;
    FunctionTimer* measurementTimer;
    VoidCallableWrapper* memoryKillCallback;
    MemoryStatusCallable* memoryPressureStatusChangedCallback;
    VoidCallableWrapper* inactiveLimitExceededWhileActiveCallback;
    LowMemoryCallable* lowMemoryHandler;
    MemoryPressureConfiguration configuration;
    FunctionTimer holdOffTimer;
};

struct MemoryPressureHandler616 {
    unsigned pageCount;
    MemoryPressureStatus memoryPressureStatus;
    bool isInstalled;
    bool isSimulatingMemoryPressure;
    bool shouldLogMemoryPressureEvents;
    WebsamProcessState processState;
    MemoryUsagePolicy memoryUsagePolicy;
    FunctionTimer* measurementTimer;
    VoidCallableWrapper* memoryKillCallback;
    MemoryStatusCallable* memoryPressureStatusChangedCallback;
    LowMemoryCallable* lowMemoryHandler;
    MemoryPressureConfiguration configuration;
    FunctionTimer holdOffTimer;
};

static_assert(sizeof(FunctionTimer) == 32);
static_assert(offsetof(FunctionTimer, function) == 24);
static_assert(sizeof(MemoryPressureConfiguration) == 48);
static_assert(offsetof(MemoryPressureConfiguration, killThresholdFraction) == 24);
static_assert(offsetof(OptionalFraction, hasValue) == 8);
static_assert(offsetof(MemoryPressureConfiguration, pollInterval) == 40);
static_assert(sizeof(MemoryPressureHandler613) == 136);
static_assert(offsetof(MemoryPressureHandler613, memoryPressureStatus) == 4);
static_assert(offsetof(MemoryPressureHandler613, isInstalled) == 5);
static_assert(offsetof(MemoryPressureHandler613, isSimulatingMemoryPressure) == 6);
static_assert(offsetof(MemoryPressureHandler613, shouldLogMemoryPressureEvents) == 7);
static_assert(offsetof(MemoryPressureHandler613, hasReportedInactiveLimitExceededWhileActive) == 8);
static_assert(offsetof(MemoryPressureHandler613, processState) == 9);
static_assert(offsetof(MemoryPressureHandler613, memoryUsagePolicy) == 10);
static_assert(offsetof(MemoryPressureHandler613, measurementTimer) == 16);
static_assert(offsetof(MemoryPressureHandler613, memoryKillCallback) == 24);
static_assert(offsetof(MemoryPressureHandler613, memoryPressureStatusChangedCallback) == 32);
static_assert(offsetof(MemoryPressureHandler613, inactiveLimitExceededWhileActiveCallback) == 40);
static_assert(offsetof(MemoryPressureHandler613, lowMemoryHandler) == 48);
static_assert(offsetof(MemoryPressureHandler613, configuration) == 56);
static_assert(offsetof(MemoryPressureHandler613, holdOffTimer) == 104);
static_assert(sizeof(MemberFunctionTimer) == 48);
static_assert(sizeof(MemoryPressureHandler610) == 104);
static_assert(offsetof(MemoryPressureHandler610, isUnderMemoryPressure) == 4);
static_assert(offsetof(MemoryPressureHandler610, isInstalled) == 5);
static_assert(offsetof(MemoryPressureHandler610, isSimulatingMemoryPressure) == 6);
static_assert(offsetof(MemoryPressureHandler610, shouldLogMemoryPressureEvents) == 7);
static_assert(offsetof(MemoryPressureHandler610, hasReportedInactiveLimitExceededWhileActive) == 8);
static_assert(offsetof(MemoryPressureHandler610, processState) == 9);
static_assert(offsetof(MemoryPressureHandler610, memoryUsagePolicy) == 10);
static_assert(offsetof(MemoryPressureHandler610, measurementTimer) == 16);
static_assert(offsetof(MemoryPressureHandler610, memoryKillCallback) == 24);
static_assert(offsetof(MemoryPressureHandler610, memoryPressureStatusChangedCallback) == 32);
static_assert(offsetof(MemoryPressureHandler610, inactiveLimitExceededWhileActiveCallback) == 40);
static_assert(offsetof(MemoryPressureHandler610, lowMemoryHandler) == 48);
static_assert(offsetof(MemoryPressureHandler610, holdOffTimer) == 56);
static_assert(sizeof(MemoryPressureHandler616) == 128);
static_assert(offsetof(MemoryPressureHandler616, memoryPressureStatus) == 4);
static_assert(offsetof(MemoryPressureHandler616, isInstalled) == 5);
static_assert(offsetof(MemoryPressureHandler616, isSimulatingMemoryPressure) == 6);
static_assert(offsetof(MemoryPressureHandler616, shouldLogMemoryPressureEvents) == 7);
static_assert(offsetof(MemoryPressureHandler616, processState) == 8);
static_assert(offsetof(MemoryPressureHandler616, memoryUsagePolicy) == 9);
static_assert(offsetof(MemoryPressureHandler616, measurementTimer) == 16);
static_assert(offsetof(MemoryPressureHandler616, memoryKillCallback) == 24);
static_assert(offsetof(MemoryPressureHandler616, memoryPressureStatusChangedCallback) == 32);
static_assert(offsetof(MemoryPressureHandler616, lowMemoryHandler) == 40);
static_assert(offsetof(MemoryPressureHandler616, configuration) == 48);
static_assert(offsetof(MemoryPressureHandler616, holdOffTimer) == 96);

}  // namespace NKWebKit::WtfAbi
