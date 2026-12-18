/*
 * Copyright (C) 2015-2019 Apple Inc. All rights reserved.
 *
 * Derived from Source/WTF/wtf/LockAlgorithm.h@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
 * Derived from Source/WTF/wtf/LockAlgorithmInlines.h@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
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

#include "prx/libSceNKWebKit/src/WtfParkingLotAbi.hpp"

#include <atomic>
#include <cstdint>
#include <stdexcept>
#include <thread>

namespace NKWebKit::WtfAbi {

ParkResult ParkInfinite(const void* address, bool (*validate)(void*), void* context);
void UnparkOne(const void* address, std::intptr_t (*callback)(void*, UnparkResult), void* context);

template<typename LockType>
struct EmptyLockHooks {
    static LockType LockHook(LockType value) { return value; }
    static LockType UnlockHook(LockType value) { return value; }
    static LockType ParkHook(LockType value) { return value; }
    static LockType HandoffHook(LockType value) { return value; }
};

template<typename Word, Word IsHeldBit, Word HasParkedBit, typename Hooks = EmptyLockHooks<Word>>
struct LockAlgorithm {
    static constexpr Word Mask = IsHeldBit | HasParkedBit;
    static constexpr unsigned SpinLimit = 40;
    static constexpr std::intptr_t BargingOpportunity = 0;
    static constexpr std::intptr_t DirectHandoff = 1;

    static void LockSlow(Word& word) {
        std::atomic_ref<Word> lock(word);
        unsigned spinCount = 0;
        for (;;) {
            Word currentValue = lock.load();
            if (!(currentValue & IsHeldBit)) {
                if (lock.compare_exchange_weak(currentValue, Hooks::LockHook(static_cast<Word>(currentValue | IsHeldBit)))) return;
                continue;
            }
            if (!(currentValue & HasParkedBit) && spinCount < SpinLimit) {
                ++spinCount;
                std::this_thread::yield();
                continue;
            }
            if (!(currentValue & HasParkedBit)) {
                const Word newValue = Hooks::ParkHook(static_cast<Word>(currentValue | HasParkedBit));
                if (!lock.compare_exchange_weak(currentValue, newValue)) continue;
                currentValue = newValue;
            }
            if (!(currentValue & IsHeldBit) || !(currentValue & HasParkedBit)) {
                throw std::logic_error("WTF::LockAlgorithm: invalid parked lock state");
            }
            struct ValidationContext {
                std::atomic_ref<Word>* lock;
                Word expected;
            };
            struct ValidationThunk {
                static bool Run(void* context) {
                    const auto* state = static_cast<const ValidationContext*>(context);
                    return state->lock->load() == state->expected;
                }
            };
            ValidationContext validationContext{&lock, currentValue};
            const ParkResult parkResult = ParkInfinite(&word, &ValidationThunk::Run, &validationContext);
            if (parkResult.wasUnparked && parkResult.token == DirectHandoff) {
                if (!(lock.load() & IsHeldBit)) throw std::logic_error("WTF::Lock: direct handoff of a lock that is not held");
                return;
            }
        }
    }

    static void UnlockSlow(Word& word, bool fair) {
        std::atomic_ref<Word> lock(word);
        for (;;) {
            Word oldValue = lock.load();
            if ((oldValue & Mask) != IsHeldBit && (oldValue & Mask) != Mask) {
                throw std::logic_error("WTF::Lock: invalid value for lock");
            }
            if ((oldValue & Mask) == IsHeldBit) {
                if (lock.compare_exchange_weak(oldValue, Hooks::UnlockHook(static_cast<Word>(oldValue & ~IsHeldBit)))) return;
                continue;
            }
            struct CallbackContext {
                std::atomic_ref<Word>* lock;
                bool fair;
            };
            struct CallbackThunk {
                static std::intptr_t Run(void* context, UnparkResult result) {
                    const auto* state = static_cast<const CallbackContext*>(context);
                    if (result.didUnparkThread && (state->fair || result.timeToBeFair)) {
                        Word value = state->lock->load();
                        for (;;) {
                            const Word newValue = Hooks::HandoffHook(value);
                            if (newValue == value || state->lock->compare_exchange_weak(value, newValue)) break;
                        }
                        return DirectHandoff;
                    }
                    Word value = state->lock->load();
                    Word newValue;
                    do {
                        newValue = Hooks::UnlockHook(static_cast<Word>(value & ~Mask));
                        if (result.mayHaveMoreThreads) newValue |= HasParkedBit;
                    } while (!state->lock->compare_exchange_weak(value, newValue));
                    return BargingOpportunity;
                }
            };
            CallbackContext callbackContext{&lock, fair};
            UnparkOne(&word, &CallbackThunk::Run, &callbackContext);
            return;
        }
    }

    static void LockWord(Word& word) {
        Word expected = 0;
        if (std::atomic_ref<Word>(word).compare_exchange_weak(expected, IsHeldBit, std::memory_order_acquire)) return;
        LockSlow(word);
    }

    static void UnlockWord(Word& word, bool fair) {
        Word expected = IsHeldBit;
        if (std::atomic_ref<Word>(word).compare_exchange_weak(expected, 0, std::memory_order_release)) return;
        UnlockSlow(word, fair);
    }
};

}  // namespace NKWebKit::WtfAbi
