#pragma once

#include "prx/libSceNKWebKit/include/WtfParkingLotExports.hpp"

namespace NKWebKit::WtfAbi {

void AcquireLock(Lock& lock);
void ReleaseLock(Lock& lock);
void AcquireWordLock(WordLock& lock);
void ReleaseWordLock(WordLock& lock);
bool ConditionWaitUntil(Condition& condition, Lock& lock, const WTF::TimeWithDynamicClockType& timeout);
bool ConditionWaitFor(Condition& condition, Lock& lock, double seconds);
void ConditionWait(Condition& condition, Lock& lock);
bool ConditionNotifyOne(Condition& condition);
void ConditionNotifyAll(Condition& condition);

struct LockHolder {
    explicit LockHolder(Lock& held) : lock(held) { AcquireLock(lock); }
    ~LockHolder() { ReleaseLock(lock); }
    LockHolder(const LockHolder&) = delete;
    LockHolder& operator=(const LockHolder&) = delete;
    Lock& lock;
};

struct WordLockHolder {
    explicit WordLockHolder(WordLock& held) : lock(held) { AcquireWordLock(lock); }
    ~WordLockHolder() { ReleaseWordLock(lock); }
    WordLockHolder(const WordLockHolder&) = delete;
    WordLockHolder& operator=(const WordLockHolder&) = delete;
    WordLock& lock;
};

}  // namespace NKWebKit::WtfAbi
