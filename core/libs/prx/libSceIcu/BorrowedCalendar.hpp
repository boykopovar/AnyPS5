#pragma once

#include <memory>
#include <mutex>

namespace Icu {

struct BorrowedCalendarPair {
    void* first = nullptr;
    void* second = nullptr;
    std::shared_ptr<void> firstOwner;
    std::shared_ptr<void> secondOwner;
    std::unique_lock<std::mutex> firstLock;
    std::unique_lock<std::mutex> secondLock;
};

void ShareBorrowedCalendar(const void* calendar);
std::unique_lock<std::mutex> LockBorrowedCalendar(const void* calendar);
void RetireBorrowedCalendar(const void* calendar);
BorrowedCalendarPair AcquireCalendarPair(const void* first, const void* second, const char* caller);
void RequireHostZone(const char* caller);

}
