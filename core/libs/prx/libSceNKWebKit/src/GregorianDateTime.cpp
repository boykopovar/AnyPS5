/*
 * Copyright (C) 2012, 2014 Patrick Gansterer <paroga@paroga.com>
 * Copyright (C) 2012 the V8 project authors. All rights reserved.
 *
 * Derived from Source/WTF/wtf/GregorianDateTime.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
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
 * THIS SOFTWARE IS PROVIDED BY APPLE AND ITS CONTRIBUTORS "AS IS" AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL APPLE OR ITS CONTRIBUTORS BE LIABLE FOR ANY
 * DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
 * (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
 * ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/WtfTimeTypes.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <tuple>

static_assert(sizeof(WTF::GregorianDateTime) == 40);
static_assert(offsetof(WTF::GregorianDateTime, m_year) == 0);
static_assert(offsetof(WTF::GregorianDateTime, m_month) == 4);
static_assert(offsetof(WTF::GregorianDateTime, m_yearDay) == 8);
static_assert(offsetof(WTF::GregorianDateTime, m_monthDay) == 12);
static_assert(offsetof(WTF::GregorianDateTime, m_weekDay) == 16);
static_assert(offsetof(WTF::GregorianDateTime, m_hour) == 20);
static_assert(offsetof(WTF::GregorianDateTime, m_minute) == 24);
static_assert(offsetof(WTF::GregorianDateTime, m_second) == 28);
static_assert(offsetof(WTF::GregorianDateTime, m_utcOffsetInMinute) == 32);
static_assert(offsetof(WTF::GregorianDateTime, m_isDST) == 36);

static_assert(sizeof(WTF::LocalTimeOffset) == 8);
static_assert(offsetof(WTF::LocalTimeOffset, isDST) == 0);
static_assert(offsetof(WTF::LocalTimeOffset, offset) == 4);

namespace {

constexpr std::int64_t msPerMinute = 60000;
constexpr std::int64_t msPerDay = 86400000;
constexpr std::int64_t daysIn4Years = 4 * 365 + 1;
constexpr std::int64_t daysIn100Years = 25 * daysIn4Years - 1;
constexpr std::int64_t daysIn400Years = 4 * daysIn100Years + 1;
constexpr std::int64_t days1970to2000 = 30 * 365 + 7;
constexpr std::int32_t daysOffset = static_cast<std::int32_t>(1000 * daysIn400Years + 5 * daysIn400Years - days1970to2000);
constexpr std::int32_t yearsOffset = 400000;
constexpr double minSupportedMs = -static_cast<double>(daysOffset) * static_cast<double>(msPerDay);
constexpr double maxSupportedMs = static_cast<double>(daysOffset) * static_cast<double>(msPerDay);

constexpr std::int8_t daysInMonths[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
constexpr int firstDayOfMonth[2][12] = {
    {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334},
    {0, 31, 60, 91, 121, 152, 182, 213, 244, 274, 305, 335},
};

bool IsLeapYear(int year) {
    if (year % 4 != 0) return false;
    if (year % 400 == 0) return true;
    if (year % 100 == 0) return false;
    return true;
}

int DayInYear(int year, int month, int day) {
    return firstDayOfMonth[IsLeapYear(year) ? 1 : 0][month] + day - 1;
}

int WeekDay(std::int32_t days) {
    const std::int32_t result = (days + 4) % 7;
    return result >= 0 ? result : result + 7;
}

std::int32_t MsToDays(std::int64_t time) {
    if (time < 0) time -= (msPerDay - 1);
    return static_cast<std::int32_t>(time / msPerDay);
}

std::int32_t TimeInDay(std::int64_t time, std::int32_t days) {
    return static_cast<std::int32_t>(time - static_cast<std::int64_t>(days) * msPerDay);
}

std::tuple<std::int32_t, std::int32_t, std::int32_t> YearMonthDayFromDays(std::int32_t passedDays) {
    std::int32_t days = passedDays + daysOffset;
    std::int32_t year = static_cast<std::int32_t>(400 * (days / daysIn400Years) - yearsOffset);
    days = static_cast<std::int32_t>(days % daysIn400Years);

    --days;
    const std::int32_t yd1 = static_cast<std::int32_t>(days / daysIn100Years);
    days = static_cast<std::int32_t>(days % daysIn100Years);
    year += 100 * yd1;

    ++days;

    const std::int32_t yd2 = static_cast<std::int32_t>(days / daysIn4Years);
    days = static_cast<std::int32_t>(days % daysIn4Years);
    year += 4 * yd2;

    --days;
    const std::int32_t yd3 = days / 365;
    days %= 365;
    year += yd3;

    const bool isLeap = (!yd1 || yd2) && !yd3;
    days += isLeap ? 1 : 0;

    std::int32_t month = 0;
    std::int32_t day = 0;
    if (days >= 31 + 28 + (isLeap ? 1 : 0)) {
        days -= 31 + 28 + (isLeap ? 1 : 0);
        for (int i = 2; i < 12; ++i) {
            if (days < daysInMonths[i]) {
                month = i;
                day = days + 1;
                break;
            }
            days -= daysInMonths[i];
        }
    } else if (days < 31) {
        month = 0;
        day = days + 1;
    } else {
        month = 1;
        day = days - 31 + 1;
    }

    return {year, month, day};
}

void ConstructGregorianDateTime(WTF::GregorianDateTime* self, double ms, WTF::LocalTimeOffset localTime, const char* function, int line) {
    WTF::GregorianDateTime date{};
    if (std::isfinite(ms)) {
        if (ms < minSupportedMs || ms > maxSupportedMs) {
            throw std::overflow_error("WTF::GregorianDateTime: timestamp out of representable range");
        }
        const auto timeClipped = static_cast<std::int64_t>(ms);
        const std::int32_t days = MsToDays(timeClipped);
        const std::int32_t timeInDayMS = TimeInDay(timeClipped, days);
        const auto [year, month, day] = YearMonthDayFromDays(days);
        const std::int32_t hour = timeInDayMS / (60 * 60 * 1000);
        const std::int32_t minute = (timeInDayMS / (60 * 1000)) % 60;
        const std::int32_t second = (timeInDayMS / 1000) % 60;
        date.m_second = second;
        date.m_minute = minute;
        date.m_hour = hour;
        date.m_weekDay = WeekDay(days);
        date.m_yearDay = DayInYear(year, month, day);
        date.m_monthDay = day;
        date.m_month = month;
        date.m_year = year;
    }
    date.m_isDST = localTime.isDST ? 1 : 0;
    date.m_utcOffsetInMinute = static_cast<int>(localTime.offset / msPerMinute);
    if (!GuestCopyOut_nid_no_patch(self, &date, sizeof(date))) NotImplementedAt_nid_no_patch(function, __FILE__, line);
}

}  // namespace

extern "C" {

void APS5_VABI _ZN3WTF17GregorianDateTimeC1EdNS_15LocalTimeOffsetE(WTF::GregorianDateTime* self, double ms, WTF::LocalTimeOffset localTime) {
    ConstructGregorianDateTime(self, ms, localTime, __func__, __LINE__);
}

void APS5_VABI _ZN3WTF17GregorianDateTimeC2EdNS_15LocalTimeOffsetE(WTF::GregorianDateTime* self, double ms, WTF::LocalTimeOffset localTime) {
    ConstructGregorianDateTime(self, ms, localTime, __func__, __LINE__);
}

}
