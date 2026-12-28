#pragma once

#include <mutex>

namespace Icu {

void ShareBorrowedCalendar(const void* calendar);
std::unique_lock<std::mutex> LockBorrowedCalendar(const void* calendar);
void RetireBorrowedCalendar(const void* calendar);

}
