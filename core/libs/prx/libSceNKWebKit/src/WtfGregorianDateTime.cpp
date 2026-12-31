// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WTF/wtf/GregorianDateTime.cpp
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WTF/wtf/DateMath.h
/*
 * Copyright (C) 2012, 2014 Patrick Gansterer <paroga@paroga.com>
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

/*
 * Copyright (C) 1999-2000 Harri Porten (porten@kde.org)
 * Copyright (C) 2006-2020 Apple Inc. All rights reserved.
 * Copyright (C) 2009 Google Inc. All rights reserved.
 * Copyright (C) 2010 Research In Motion Limited. All rights reserved.
 *
 * Version: MPL 1.1/GPL 2.0/LGPL 2.1
 *
 * The contents of this file are subject to the Mozilla Public License Version
 * 1.1 (the "License"); you may not use this file except in compliance with
 * the License. You may obtain a copy of the License at
 * http://www.mozilla.org/MPL/
 *
 * Software distributed under the License is distributed on an "AS IS" basis,
 * WITHOUT WARRANTY OF ANY KIND, either express or implied. See the License
 * for the specific language governing rights and limitations under the
 * License.
 *
 * The Original Code is Mozilla Communicator client code, released
 * March 31, 1998.
 *
 * The Initial Developer of the Original Code is
 * Netscape Communications Corporation.
 * Portions created by the Initial Developer are Copyright (C) 1998
 * the Initial Developer. All Rights Reserved.
 *
 * Contributor(s):
 *
 * Alternatively, the contents of this file may be used under the terms of
 * either of the GNU General Public License Version 2 or later (the "GPL"),
 * or the GNU Lesser General Public License Version 2.1 or later (the "LGPL"),
 * in which case the provisions of the GPL or the LGPL are applicable instead
 * of those above. If you wish to allow use of your version of this file only
 * under the terms of either the GPL or the LGPL, and not to allow others to
 * use your version of this file under the terms of the MPL, indicate your
 * decision by deleting the provisions above and replace them with the notice
 * and other provisions required by the GPL or the LGPL. If you do not delete
 * the provisions above, a recipient may use your version of this file under
 * the terms of any one of the MPL, the GPL or the LGPL.
 *
 */

#include "prx/libSceNKWebKit/include/WtfObjectDumpExports.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <cerrno>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>

namespace {

constexpr std::int64_t MsPerSecond = 1000;
constexpr std::int64_t MsPerMinute = 60 * MsPerSecond;
constexpr std::int64_t MsPerHour = 60 * MsPerMinute;
constexpr std::int64_t MsPerDay = 24 * MsPerHour;

constexpr int FirstDayOfMonth[2][12] = {
    {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334},
    {0, 31, 60, 91, 121, 152, 182, 213, 244, 274, 305, 335}
};

bool IsLeapYear(int year) {
    if (year % 4 != 0) return false;
    if (year % 400 == 0) return true;
    return year % 100 != 0;
}

int ToInt(double value) {
    if (std::isnan(value)) return 0;
    if (value >= 2147483647.0) return std::numeric_limits<int>::max();
    return value <= -2147483648.0 ? std::numeric_limits<int>::min() : static_cast<int>(value);
}

int WrappingAdd(int left, int right) {
    return static_cast<int>(static_cast<unsigned>(left) + static_cast<unsigned>(right));
}

double DaysFrom1970ToYear(int year) {
    const double yearMinusOne = static_cast<double>(year) - 1;
    const double yearsToAddBy4Rule = std::floor(yearMinusOne / 4.0) - 1970 / 4;
    const double yearsToExcludeBy100Rule = std::floor(yearMinusOne / 100.0) - 1970 / 100;
    const double yearsToAddBy400Rule = std::floor(yearMinusOne / 400.0) - 1970 / 400;
    return 365.0 * (year - 1970.0) + yearsToAddBy4Rule - yearsToExcludeBy100Rule + yearsToAddBy400Rule;
}

int MsToYear(double ms) {
    double msAsYears = std::floor(ms / (MsPerDay * 365.2425));
    if (std::isnan(msAsYears)) msAsYears = 0;
    const int approxYear = ToInt(msAsYears + 1970);
    const double msFromApproxYearTo1970 = MsPerDay * DaysFrom1970ToYear(approxYear);
    if (msFromApproxYearTo1970 > ms) return WrappingAdd(approxYear, -1);
    if (msFromApproxYearTo1970 + static_cast<double>(MsPerDay) * (365 + IsLeapYear(approxYear)) <= ms) return WrappingAdd(approxYear, 1);
    return approxYear;
}

int FloorModulo(double ms, std::int64_t unit, double modulus) {
    double result = std::fmod(std::floor(ms / static_cast<double>(unit)), modulus);
    if (result < 0) result += modulus;
    return ToInt(result);
}

int WeekDay(int days) {
    const int result = WrappingAdd(days, 4) % 7;
    return result < 0 ? result + 7 : result;
}

int DayInYear(double ms, int year) {
    return ToInt(std::floor(ms / static_cast<double>(MsPerDay)) - DaysFrom1970ToYear(year));
}

void SetDate(WTF::GregorianDateTime& result, int year, int yearDay) {
    const auto& firstDayOfMonth = FirstDayOfMonth[IsLeapYear(year)];
    int month = 11;
    while (month > 0 && yearDay < firstDayOfMonth[month]) --month;
    result.m_year = year;
    result.m_month = month;
    result.m_yearDay = yearDay;
    result.m_monthDay = WrappingAdd(yearDay, 1 - firstDayOfMonth[month]);
}

void SetDateAndTime(WTF::GregorianDateTime& result, double ms) {
    result.m_second = FloorModulo(ms, MsPerSecond, 60);
    result.m_minute = FloorModulo(ms, MsPerMinute, 60);
    result.m_hour = FloorModulo(ms, MsPerHour, 24);
    result.m_weekDay = WeekDay(ToInt(std::floor(ms / static_cast<double>(MsPerDay))));
    const int year = MsToYear(ms);
    SetDate(result, year, DayInYear(ms, year));
}

WTF::GregorianDateTime Make(double ms, WTF::LocalTimeOffset localTime) {
    WTF::GregorianDateTime result{};
    if (NKWebKit::ProgramWebKitVersion() != NKWebKit::WebKitVersion::V616) SetDateAndTime(result, ms);
    else if (std::isfinite(ms)) SetDateAndTime(result, std::trunc(ms));
    result.m_isDST = localTime.isDST;
    result.m_utcOffsetInMinute = static_cast<int>(localTime.offset / MsPerMinute);
    return result;
}

void CopyOutDate(WTF::GregorianDateTime* self, const WTF::GregorianDateTime& date, const char* function) {
    const int savedErrno = errno;
    const GuestArena::HostWrite guard(self, sizeof(date));
    const bool copied = guard.Open() && GuestWritable_nid_no_patch(self, sizeof(date)) && GuestCopyOut_nid_no_patch(self, &date, sizeof(date));
    errno = savedErrno;
    if (!copied) GuestFault_nid_no_patch(function);
}

void Construct(WTF::GregorianDateTime* self, double ms, WTF::LocalTimeOffset localTime, const char* function) {
    if (!self) throw std::invalid_argument("null WTF::GregorianDateTime");
    CopyOutDate(self, Make(ms, localTime), function);
}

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

}  // namespace

extern "C" {

void APS5_VABI _ZN3WTF17GregorianDateTimeC1EdNS_15LocalTimeOffsetE(WTF::GregorianDateTime* self, double ms, WTF::LocalTimeOffset localTime) {
    Construct(self, ms, localTime, __func__);
}

void APS5_VABI _ZN3WTF17GregorianDateTimeC2EdNS_15LocalTimeOffsetE(WTF::GregorianDateTime* self, double ms, WTF::LocalTimeOffset localTime) {
    Construct(self, ms, localTime, __func__);
}

}
