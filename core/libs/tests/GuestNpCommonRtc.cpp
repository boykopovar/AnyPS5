#include "prx/libSceNpCommon/include/Api.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libSceRtc/include/Rtc.hpp"
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <stdexcept>
#include <string>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif

static void Require(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "NP common RTC check failed at line %d\n", line);
    std::abort();
}
#define CHECK(value) Require((value), __LINE__)

template <typename Function> static bool Throws(Function function) {
    try {
        function();
    } catch (...) {
        return true;
    }
    return false;
}

template <typename Function> static bool RaisesGuestFault(Function function) {
    try {
        function();
    } catch (const GuestFaultError&) {
        return true;
    } catch (...) {
        return false;
    }
    return false;
}

template <typename Function> static bool RaisesNotImplemented(Function function, const char* name) {
    try {
        function();
    } catch (const std::runtime_error& error) {
        return std::string(error.what()) == std::string(name) + " not implemented";
    } catch (...) {
        return false;
    }
    return false;
}

struct RecordingStreamCtx {
    NpStreamCtx base;
    std::size_t notifyCount;
    std::size_t totalBytes;
    std::size_t lastSize;
    std::uint8_t lastBytes[16];
};

int APS5_VABI RecordStreamNotify(NpStreamCtx* self, const void* data, std::size_t size) {
    auto* ctx = reinterpret_cast<RecordingStreamCtx*>(self);
    ++ctx->notifyCount;
    ctx->totalBytes += size;
    ctx->lastSize = size;
    const std::size_t copySize = size < sizeof(ctx->lastBytes) ? size : sizeof(ctx->lastBytes);
    if (copySize != 0) std::memcpy(ctx->lastBytes, data, copySize);
    return 0;
}

struct MockStreamReader {
    NpStreamReader base;
    std::size_t firstReport;
    std::size_t secondReport;
    std::size_t calls;
    std::uint8_t payload[4];
};

int APS5_VABI MockStreamRead(NpStreamReader* self, void*, void* out, std::size_t size, std::size_t* read) {
    auto* reader = reinterpret_cast<MockStreamReader*>(self);
    const std::size_t report = reader->calls++ == 0 ? reader->firstReport : reader->secondReport;
    const std::size_t copySize = report < size ? report : size;
    if (copySize != 0 && copySize <= sizeof(reader->payload)) std::memcpy(out, reader->payload, copySize);
    *read = report;
    return 0;
}

struct MockStreamWriter {
    NpStreamWriter base;
    std::size_t report;
};

int APS5_VABI MockStreamWrite(NpStreamWriter* self, void*, const void*, std::size_t, std::size_t* written) {
    *written = reinterpret_cast<MockStreamWriter*>(self)->report;
    return 0;
}

const void* const RecordingStreamCtxVtable[] = {
    nullptr, nullptr, reinterpret_cast<const void*>(&RecordStreamNotify),
};

const void* const MockStreamReaderVtable[] = {
    nullptr, nullptr, reinterpret_cast<const void*>(&MockStreamRead),
};

const void* const MockStreamWriterVtable[] = {
    nullptr, nullptr, reinterpret_cast<const void*>(&MockStreamWrite),
};

static void TestStreamNotifyBounds() {
    constexpr int streamBufferTooSmall = static_cast<int>(0x80559E0Du);

    {
        MockStreamReader reader{{MockStreamReaderVtable}, 4, 16, 0, {0x11, 0x22, 0x33, 0x44}};
        RecordingStreamCtx ctx{{RecordingStreamCtxVtable}, 0, 0, 0, {}};
        std::uint8_t out[4]{};
        std::size_t readCount = 0xAA;
        CHECK(_ZN3sce2np12StreamReader7ReadAllEPNS0_6HandleEPNS0_9StreamCtxEPvmPm(
                  &reader.base, nullptr, &ctx.base, out, sizeof(out), &readCount) == streamBufferTooSmall);
        CHECK(reader.calls == 2);
        CHECK(ctx.notifyCount == 1 && ctx.totalBytes == 4 && ctx.lastSize == 4);
        CHECK(std::memcmp(ctx.lastBytes, reader.payload, 4) == 0);
    }

    {
        MockStreamReader reader{{MockStreamReaderVtable}, 4, 0, 0, {0x11, 0x22, 0x33, 0x44}};
        RecordingStreamCtx ctx{{RecordingStreamCtxVtable}, 0, 0, 0, {}};
        std::uint8_t out[4]{};
        std::size_t readCount = 0;
        CHECK(_ZN3sce2np12StreamReader7ReadAllEPNS0_6HandleEPNS0_9StreamCtxEPvmPm(
                  &reader.base, nullptr, &ctx.base, out, sizeof(out), &readCount) == 0);
        CHECK(reader.calls == 2 && readCount == 4);
        CHECK(ctx.totalBytes == 4 && std::memcmp(out, reader.payload, 4) == 0);
    }

    {
        MockStreamReader reader{{MockStreamReaderVtable}, 8, 0, 0, {0x10, 0x20, 0x30, 0x40}};
        RecordingStreamCtx ctx{{RecordingStreamCtxVtable}, 0, 0, 0, {}};
        std::uint8_t out[4]{};
        std::size_t readCount = 0;
        CHECK(_ZN3sce2np12StreamReader4ReadEPNS0_6HandleEPNS0_9StreamCtxEPvmPm(
                  &reader.base, nullptr, &ctx.base, out, sizeof(out), &readCount) == streamBufferTooSmall);
        CHECK(ctx.notifyCount == 0 && ctx.totalBytes == 0);
    }

    {
        MockStreamReader reader{{MockStreamReaderVtable}, 3, 0, 0, {0x51, 0x62, 0x73, 0x84}};
        RecordingStreamCtx ctx{{RecordingStreamCtxVtable}, 0, 0, 0, {}};
        std::uint8_t out[4]{};
        std::size_t readCount = 0;
        CHECK(_ZN3sce2np12StreamReader4ReadEPNS0_6HandleEPNS0_9StreamCtxEPvmPm(
                  &reader.base, nullptr, &ctx.base, out, sizeof(out), &readCount) == 0);
        CHECK(readCount == 3 && ctx.notifyCount == 1 && ctx.totalBytes == 3 && ctx.lastSize == 3);
        CHECK(std::memcmp(ctx.lastBytes, reader.payload, 3) == 0);
    }

    {
        MockStreamWriter writer{{MockStreamWriterVtable}, 8};
        RecordingStreamCtx ctx{{RecordingStreamCtxVtable}, 0, 0, 0, {}};
        const std::uint8_t data[4]{0xA1, 0xB2, 0xC3, 0xD4};
        std::size_t writtenCount = 0;
        CHECK(_ZN3sce2np12StreamWriter5WriteEPNS0_6HandleEPNS0_9StreamCtxEPKvmPm(
                  &writer.base, nullptr, &ctx.base, data, sizeof(data), &writtenCount) == streamBufferTooSmall);
        CHECK(ctx.notifyCount == 0 && ctx.totalBytes == 0);
    }

    {
        MockStreamWriter writer{{MockStreamWriterVtable}, 3};
        RecordingStreamCtx ctx{{RecordingStreamCtxVtable}, 0, 0, 0, {}};
        const std::uint8_t data[4]{0xA1, 0xB2, 0xC3, 0xD4};
        std::size_t writtenCount = 0;
        CHECK(_ZN3sce2np12StreamWriter5WriteEPNS0_6HandleEPNS0_9StreamCtxEPKvmPm(
                  &writer.base, nullptr, &ctx.base, data, sizeof(data), &writtenCount) == 0);
        CHECK(writtenCount == 3 && ctx.notifyCount == 1 && ctx.totalBytes == 3 && ctx.lastSize == 3);
        CHECK(std::memcmp(ctx.lastBytes, data, 3) == 0);
    }
}

int main() {
    constexpr int invalidArgument = static_cast<int>(0x80558009u);
    constexpr int bufferTooSmall = static_cast<int>(0x80558008u);
    constexpr std::uint64_t unixEpochTick = 62135596800000000ull;
    std::int64_t seconds = -1;
    const RtcTick zero{0};
    CHECK(sceNpRtcConvertToPosixTime(&zero, &seconds) == invalidArgument && seconds == -1);
    errno = 71;
    CHECK(sceNpRtcConvertToPosixTime(nullptr, &seconds) == invalidArgument);
    CHECK(sceNpRtcConvertToPosixTime(&zero, nullptr) == invalidArgument);
    CHECK(sceNpRtcConvertToPosixTime(reinterpret_cast<const RtcTick*>(0x10), &seconds) == invalidArgument);
    CHECK(sceNpRtcConvertToPosixTime(reinterpret_cast<const RtcTick*>(0x10), reinterpret_cast<std::int64_t*>(0x10)) == invalidArgument);
    CHECK(errno == 71);
    const RtcTick epoch{unixEpochTick};
    CHECK(sceNpRtcConvertToPosixTime(&epoch, &seconds) == 0 && seconds == 0);
    const RtcTick dayLater{unixEpochTick + 86400000000ull + 1500000ull};
    CHECK(sceNpRtcConvertToPosixTime(&dayLater, &seconds) == 0 && seconds == 86401);

    char text[0x80];
    std::memset(text, 'x', sizeof(text));
    for (std::size_t sz : {std::size_t{0}, std::size_t{1}, std::size_t{0x7f}, sizeof(text) - 1}) {
        CHECK(sceNpRtcFormatRFC3339(text, sz, &epoch, 0) == bufferTooSmall && text[0] == 'x');
    }
    CHECK(sceNpRtcFormatRFC3339(text, sizeof(text), &epoch, 0) == 0 && std::strcmp(text, "1970-01-01T00:00:00.00Z") == 0);
    CHECK(sceNpRtcFormatRFC3339(text, sizeof(text), &epoch, 90) == 0 && std::strcmp(text, "1970-01-01T01:30:00.00+01:30") == 0);
    CHECK(sceNpRtcFormatRFC3339(text, sizeof(text), &epoch, -300) == 0 && std::strcmp(text, "1969-12-31T19:00:00.00-05:00") == 0);
    {
        constexpr std::size_t page = 0x10000;
#ifdef _WIN32
        auto* pages = static_cast<char*>(VirtualAlloc(nullptr, 2 * page, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        DWORD previous = 0;
        CHECK(pages != nullptr && VirtualProtect(pages + page, page, PAGE_READONLY, &previous) != 0);
#else
        auto* pages = static_cast<char*>(mmap(nullptr, 2 * page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        CHECK(pages != MAP_FAILED && mprotect(pages + page, page, PROT_READ) == 0);
#endif
        constexpr int invalidPointer = static_cast<int>(0x80B50002u);
        errno = 71;
        CHECK(sceNpRtcFormatRFC3339(pages, page + 0x80, &epoch, 0) == invalidPointer && errno == 71 && std::strcmp(pages, "1970-01-01T00:00:00.00Z") == 0);
#ifdef _WIN32
        VirtualFree(pages, 0, MEM_RELEASE);
#else
        munmap(pages, 2 * page);
#endif
    }

    NpTime now{0};
    CHECK(_ZN3sce2np4Time12GetUserClockEPS1_(&now) == 0 && now.tick > unixEpochTick);
    NpTime time{0};
    const RtcDateTime secondDay{1970, 1, 2, 3, 4, 5, 6};
    CHECK(_ZN3sce2np4Time11SetDateTimeERKNS0_8DateTimeE(&time, &secondDay) == 0 && time.tick == unixEpochTick + 97445000006ull);
    RtcDateTime dateTime{};
    CHECK(_ZN3sce2np4Time11GetDateTimeEPNS0_8DateTimeE(&time, &dateTime) == 0 && std::memcmp(&dateTime, &secondDay, sizeof(dateTime)) == 0);
    errno = 71;
    CHECK(_ZN3sce2np4Time11GetDateTimeEPNS0_8DateTimeE(&time, reinterpret_cast<RtcDateTime*>(0x10)) == invalidArgument && errno == 71);
    NpTime kept{12345};
    CHECK(_ZN3sce2np4Time11SetDateTimeERKNS0_8DateTimeE(&kept, reinterpret_cast<const RtcDateTime*>(0x10)) == invalidArgument && errno == 71
        && kept.tick == 12345);
    CHECK(_ZNK3sce2np4Time18ConvertToPosixTimeEPl(&time, &seconds) == 0 && seconds == 97445);
    CHECK(_ZNK3sce2np4Time18ConvertToPosixTimeEPl(&zero, &seconds) == invalidArgument);

    time = epoch;
    CHECK(_ZN3sce2np4Time15AddMicroSecondsEl(&time, 1) == &time && time.tick == unixEpochTick + 1);
    CHECK(_ZN3sce2np4Time10AddSecondsEl(&time, 2) == &time && time.tick == unixEpochTick + 2000001);
    CHECK(_ZN3sce2np4Time10AddMinutesEl(&time, -1) == &time && time.tick == unixEpochTick - 57999999);
    CHECK(_ZN3sce2np4Time8AddHoursEl(&time, 1) == &time && _ZN3sce2np4Time7AddDaysEl(&time, 1) == &time
          && time.tick == unixEpochTick + 86400000000ull + 3600000000ull - 57999999);
    time = epoch;
    CHECK(_ZN3sce2np4Time8AddHoursEl(&time, 0x100000001ll) == &time && time.tick == unixEpochTick + 3600000000ull);
    const NpTime step{5};
    CHECK(_ZN3sce2np4TimeplERKS1_(&time, &step) == &time && _ZN3sce2np4TimeplERK10SceRtcTick(&time, &step) == &time
          && time.tick == unixEpochTick + 3600000010ull);

    const NpTime low{5};
    const NpTime high{0x8000000000000000ull};
    CHECK(_ZN3sce2npltERKNS0_4TimeES3_(&low, &high) && _ZN3sce2npgtERK10SceRtcTickRKNS0_4TimeE(&high, &low)
          && _ZN3sce2npleERKNS0_4TimeERK10SceRtcTick(&low, &low));
    CHECK(_ZN3sce2npgeERKNS0_4TimeES3_(&high, &low) && !_ZN3sce2npgeERKNS0_4TimeERK10SceRtcTick(&low, &high)
          && !_ZN3sce2npltERK10SceRtcTickRKNS0_4TimeE(&low, &low));
    CHECK(_ZN3sce2npeqERKNS0_4TimeES3_(&low, &step) && _ZN3sce2npneERKNS0_4TimeERK10SceRtcTick(&low, &high)
          && !_ZN3sce2npeqERK10SceRtcTickRKNS0_4TimeE(&low, &high));

    const NpTime start{unixEpochTick};
    const NpTime later{unixEpochTick + 2500000};
    std::int64_t remaining = -1;
    CHECK(!_ZNK3sce2np4Time27IsTimedoutSinceMicroSecondsERKS1_lPl(&later, &start, 3000000, &remaining) && remaining == 500000);
    CHECK(_ZNK3sce2np4Time27IsTimedoutSinceMicroSecondsERKS1_lPl(&later, &start, 2500000, &remaining) && remaining == 0);
    CHECK(_ZNK3sce2np4Time27IsTimedoutSinceMicroSecondsERKS1_lPl(&start, &later, 3000000, &remaining) && remaining == 0);
    CHECK(_ZNK3sce2np4Time27IsTimedoutSinceMicroSecondsERKS1_lPl(&later, &start, -1, nullptr));
    std::uint32_t remainingShort = 7;
    CHECK(!_ZNK3sce2np4Time27IsTimedoutSinceMicroSecondsERKS1_jPj(&later, &start, 2500001, &remainingShort) && remainingShort == 1);
    CHECK(_ZNK3sce2np4Time27IsTimedoutSinceMicroSecondsERKS1_jPj(&later, &start, 2500000, &remainingShort) && remainingShort == 0);
    CHECK(!_ZNK3sce2np4Time22IsTimedoutSinceSecondsERKS1_lPl(&later, &start, 4, &remaining) && remaining == 1);
    CHECK(_ZNK3sce2np4Time22IsTimedoutSinceSecondsERKS1_lPl(&later, &start, 2, &remaining) && remaining == 0);
    errno = 71;
    CHECK(!_ZNK3sce2np4Time27IsTimedoutSinceMicroSecondsERKS1_lPl(&later, &start, 3000000, reinterpret_cast<std::int64_t*>(0x10)));
    CHECK(!_ZNK3sce2np4Time27IsTimedoutSinceMicroSecondsERKS1_jPj(&later, &start, 2500001, reinterpret_cast<std::uint32_t*>(0x10)));
    CHECK(!_ZNK3sce2np4Time22IsTimedoutSinceSecondsERKS1_lPl(&later, &start, 4, reinterpret_cast<std::int64_t*>(0x10)) && errno == 71);
    const auto* const unreadableTime = reinterpret_cast<const NpTime*>(std::uintptr_t{0x10});
    errno = 71;
    remaining = -1;
    remainingShort = 7;
    for (const NpTime* self : {static_cast<const NpTime*>(nullptr), unreadableTime}) {
        CHECK(RaisesNotImplemented([&] {
            _ZNK3sce2np4Time27IsTimedoutSinceMicroSecondsERKS1_lPl(self, &start, 3000000, &remaining);
        }, "sce::np::Time::IsTimedoutSinceMicroSeconds") && remaining == -1);
        CHECK(RaisesNotImplemented([&] {
            _ZNK3sce2np4Time27IsTimedoutSinceMicroSecondsERKS1_jPj(self, &start, 2500001, &remainingShort);
        }, "sce::np::Time::IsTimedoutSinceMicroSeconds") && remainingShort == 7);
        CHECK(RaisesNotImplemented([&] {
            _ZNK3sce2np4Time22IsTimedoutSinceSecondsERKS1_lPl(self, &start, 4, &remaining);
        }, "sce::np::Time::IsTimedoutSinceSeconds") && remaining == -1);
    }
    for (const NpTime* since : {static_cast<const NpTime*>(nullptr), unreadableTime}) {
        CHECK(RaisesNotImplemented([&] {
            _ZNK3sce2np4Time27IsTimedoutSinceMicroSecondsERKS1_lPl(&later, since, 3000000, &remaining);
        }, "sce::np::Time::IsTimedoutSinceMicroSeconds") && remaining == -1);
        CHECK(RaisesNotImplemented([&] {
            _ZNK3sce2np4Time27IsTimedoutSinceMicroSecondsERKS1_jPj(&later, since, 2500001, &remainingShort);
        }, "sce::np::Time::IsTimedoutSinceMicroSeconds") && remainingShort == 7);
        CHECK(RaisesNotImplemented([&] {
            _ZNK3sce2np4Time22IsTimedoutSinceSecondsERKS1_lPl(&later, since, 4, &remaining);
        }, "sce::np::Time::IsTimedoutSinceSeconds") && remaining == -1);
    }
    CHECK(errno == 71);

    std::memset(text, 'x', sizeof(text));
    CHECK(_ZNK3sce2np4Time13FormatRFC3339EPcmi(&epoch, text, sizeof(text) - 1, 0) == bufferTooSmall && text[0] == 'x');
    CHECK(_ZNK3sce2np4Time13FormatRFC3339EPcmi(&epoch, text, sizeof(text), 0) == 0 && std::strcmp(text, "1970-01-01T00:00:00.00Z") == 0
          && text[sizeof(text) - 1] == '\0');
    const NpTime wrapLow{0};
    const NpTime wrapHigh{~0ull};
    CHECK(_ZNK3sce2np4Time27IsTimedoutSinceMicroSecondsERKS1_lPl(&wrapLow, &wrapHigh, 10, &remaining) && remaining == 0);
    remainingShort = 7;
    CHECK(_ZNK3sce2np4Time27IsTimedoutSinceMicroSecondsERKS1_jPj(&wrapLow, &wrapHigh, 10, &remainingShort) && remainingShort == 0);
    CHECK(_ZNK3sce2np4Time22IsTimedoutSinceSecondsERKS1_lPl(&wrapLow, &wrapHigh, 10, &remaining) && remaining == 0);
    const NpTime pastShort{unixEpochTick + 0x100000001ull};
    CHECK(_ZNK3sce2np4Time27IsTimedoutSinceMicroSecondsERKS1_jPj(&pastShort, &start, 10, &remainingShort) && remainingShort == 0);
    remaining = -1;
    CHECK(_ZNK3sce2np4Time22IsTimedoutSinceSecondsERKS1_lPl(&later, &start, -1, &remaining) && remaining == 0);
    const NpTime threeSeconds{unixEpochTick + 3000000};
    CHECK(_ZNK3sce2np4Time22IsTimedoutSinceSecondsERKS1_lPl(&threeSeconds, &start, 3, &remaining) && remaining == 0);
    CHECK(_ZNK3sce2np4Time22IsTimedoutSinceSecondsERKS1_lPl(&later, &start, 1ll << 58, &remaining) && remaining == 0);

    time = epoch;
    CHECK(_ZN3sce2np4Time7AddDaysEl(&time, 0x100000001ll) == &time && time.tick == unixEpochTick + 86400000000ull);

    const RtcTick networkSet{unixEpochTick + 1000000000000ull};
    const RtcTick debugSet{unixEpochTick + 2000000000000ull};
    CHECK(sceRtcSetCurrentNetworkTick(&networkSet) == 0 && sceRtcSetCurrentDebugNetworkTick(&debugSet) == 0);
    NpTime clock{0};
    CHECK(_ZN3sce2np4Time15GetNetworkClockEPS1_(&clock) == 0 && clock.tick >= networkSet.tick && clock.tick < debugSet.tick);
    CHECK(_ZN3sce2np4Time20GetDebugNetworkClockEPS1_(&clock) == 0 && clock.tick >= debugSet.tick);

    const RtcDateTime badDay{1970, 2, 30, 0, 0, 0, 0};
    time = epoch;
    CHECK(_ZN3sce2np4Time11SetDateTimeERKNS0_8DateTimeE(&time, &badDay) < 0 && time.tick == unixEpochTick);

    using Compare = bool (APS5_VABI*)(const NpTime*, const NpTime*);
    const Compare same[] = {_ZN3sce2npeqERKNS0_4TimeES3_, _ZN3sce2npneERKNS0_4TimeES3_, _ZN3sce2npltERKNS0_4TimeES3_,
                            _ZN3sce2npleERKNS0_4TimeES3_, _ZN3sce2npgtERKNS0_4TimeES3_, _ZN3sce2npgeERKNS0_4TimeES3_};
    const Compare tickFirst[] = {_ZN3sce2npeqERK10SceRtcTickRKNS0_4TimeE, _ZN3sce2npneERK10SceRtcTickRKNS0_4TimeE,
                                 _ZN3sce2npltERK10SceRtcTickRKNS0_4TimeE, _ZN3sce2npleERK10SceRtcTickRKNS0_4TimeE,
                                 _ZN3sce2npgtERK10SceRtcTickRKNS0_4TimeE, _ZN3sce2npgeERK10SceRtcTickRKNS0_4TimeE};
    const Compare timeFirst[] = {_ZN3sce2npeqERKNS0_4TimeERK10SceRtcTick, _ZN3sce2npneERKNS0_4TimeERK10SceRtcTick,
                                 _ZN3sce2npltERKNS0_4TimeERK10SceRtcTick, _ZN3sce2npleERKNS0_4TimeERK10SceRtcTick,
                                 _ZN3sce2npgtERKNS0_4TimeERK10SceRtcTick, _ZN3sce2npgeERKNS0_4TimeERK10SceRtcTick};
    const NpTime aliasLow{5 + 0x100000000ull};
    const struct { const NpTime* lhs; const NpTime* rhs; bool expected[6]; } pairs[] = {
        {&low, &high, {false, true, true, true, false, false}},
        {&high, &low, {false, true, false, false, true, true}},
        {&low, &step, {true, false, false, true, false, true}},
        {&low, &aliasLow, {false, true, true, true, false, false}},
    };
    const Compare* const formSets[] = {same, tickFirst, timeFirst};
    for (const Compare* forms : formSets) {
        for (const auto& pair : pairs) {
            for (int op = 0; op < 6; ++op) CHECK(forms[op](pair.lhs, pair.rhs) == pair.expected[op]);
        }
    }
    const auto* const unmapped = reinterpret_cast<const NpTime*>(std::uintptr_t{0x10});
    for (const Compare* forms : formSets) {
        for (int op = 0; op < 6; ++op) {
            CHECK(Throws([&] { forms[op](unmapped, &low); }));
            CHECK(Throws([&] { forms[op](&low, unmapped); }));
        }
    }
    NpTime sum{low.tick};
    CHECK(Throws([&] { _ZN3sce2np4TimeplERKS1_(&sum, unmapped); }) && sum.tick == low.tick);
    CHECK(Throws([&] { _ZN3sce2np4TimeplERK10SceRtcTick(&sum, unmapped); }) && sum.tick == low.tick);
    errno = 71;
    for (NpTime* self : {static_cast<NpTime*>(nullptr), reinterpret_cast<NpTime*>(std::uintptr_t{0x10})}) {
        CHECK(RaisesGuestFault([&] { _ZN3sce2np4Time15AddMicroSecondsEl(self, 1); }));
        CHECK(RaisesGuestFault([&] { _ZN3sce2np4Time10AddSecondsEl(self, 1); }));
        CHECK(RaisesGuestFault([&] { _ZN3sce2np4Time10AddMinutesEl(self, 1); }));
        CHECK(RaisesGuestFault([&] { _ZN3sce2np4Time8AddHoursEl(self, 1); }));
        CHECK(RaisesGuestFault([&] { _ZN3sce2np4Time7AddDaysEl(self, 1); }));
        CHECK(RaisesGuestFault([&] { _ZN3sce2np4TimeplERKS1_(self, &low); }));
        CHECK(RaisesGuestFault([&] { _ZN3sce2np4TimeplERK10SceRtcTick(self, &low); }));
    }
    CHECK(errno == 71);
    NpTime wrapped{~0ull};
    CHECK(_ZN3sce2np4Time15AddMicroSecondsEl(&wrapped, 1) == &wrapped && wrapped.tick == 0);
    CHECK(_ZN3sce2np4Time7AddDaysEl(&wrapped, -1) == &wrapped && wrapped.tick == ~0ull - 86400000000ull + 1);
    RtcTick parsed{1};
    CHECK(sceNpRtcParseRFC3339(&parsed, "1970-01-01T00:00:00.00Z") == 0 && parsed.tick == unixEpochTick);
    parsed.tick = 1;
    CHECK(sceNpRtcParseRFC3339(&parsed, "1970-01-01T01:30:00.00+01:30") == 0 && parsed.tick == unixEpochTick);
    CHECK(sceNpRtcParseRFC3339(&parsed, "1970-01-02T00:00:01.50Z") == 0 && parsed.tick == dayLater.tick);
    CHECK(sceNpRtcFormatRFC3339(text, sizeof(text), &dayLater, -300) == 0);
    parsed.tick = 1;
    CHECK(sceNpRtcParseRFC3339(&parsed, text) == 0 && parsed.tick == dayLater.tick);
    CHECK(sceNpRtcParseRFC3339(&parsed, "not a date") < 0);
    CHECK(sceNpRtcParseRFC3339(&parsed, "") < 0);
    CHECK(sceNpRtcParseRFC3339(&parsed, "1970-01-01") < 0);
    CHECK(sceNpRtcParseRFC3339(&parsed, "2020-99-99T99:99:99.00Z") < 0);
    TestStreamNotifyBounds();
    std::puts("NP common RTC tests passed");
    return 0;
}
