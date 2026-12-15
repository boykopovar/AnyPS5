#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libc/include/general/AsmMacros.hpp"
#include "prx/libc/include/GuestArena.hpp"
#ifndef _WIN32
#include "prx/libc/include/GuestWriteWatch.hpp"
#endif
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"

#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <initializer_list>
#include <limits>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif


extern "C" {
int APS5_VABI CallMediaTimeTaggedPlacement(void* storage);
int APS5_VABI CallPlatformTimeRangesTaggedPlacement(void* storage);
}

asm(".text\n"
    APS5_ASM_FUNCTION("CallMediaTimeTaggedPlacement")
    "    push %rbx\n"
    "    mov %rdi, %rbx\n"
    "    mov %rdi, %rdx\n"
    "    mov $64, %edi\n"
    "    xor %esi, %esi\n"
    "    call " APS5_ASM_SYMBOL("_ZN3WTF9MediaTimenwEm10NotNullTagPv") "\n"
    "    cmp %rbx, %rax\n"
    "    sete %al\n"
    "    movzbl %al, %eax\n"
    "    pop %rbx\n"
    "    ret\n");

asm(".text\n"
    APS5_ASM_FUNCTION("CallPlatformTimeRangesTaggedPlacement")
    "    push %rbx\n"
    "    mov %rdi, %rbx\n"
    "    mov %rdi, %rdx\n"
    "    mov $64, %edi\n"
    "    xor %esi, %esi\n"
    "    call " APS5_ASM_SYMBOL("_ZN7WebCore18PlatformTimeRangesnwEm10NotNullTagPv") "\n"
    "    cmp %rbx, %rax\n"
    "    sete %al\n"
    "    movzbl %al, %eax\n"
    "    pop %rbx\n"
    "    ret\n");

namespace {

void Check(bool condition, int line) {
    if (!condition) {
        std::fprintf(stderr, "MediaTime check failed at line %d\n", line);
        std::abort();
    }
}

#define Require(cond) Check((cond), __LINE__)

void TestMediaTimeBasics() {
    WTF::MediaTime def;
    _ZN3WTF9MediaTimeC1Ev(&def);
    Require(_ZNK3WTF9MediaTime7isValidEv(&def));
    Require(!_ZNK3WTF9MediaTime9isInvalidEv(&def));
    Require(!_ZNK3WTF9MediaTime14hasDoubleValueEv(&def));
    Require(!_ZNK3WTF9MediaTime12isIndefiniteEv(&def));
    Require(!_ZNK3WTF9MediaTime18isPositiveInfiniteEv(&def));
    Require(!_ZNK3WTF9MediaTime18isNegativeInfiniteEv(&def));
    Require(_ZNK3WTF9MediaTime9timeValueEv(&def) == 0);
    Require(_ZNK3WTF9MediaTime9timeScaleEv(&def) == WTF::MediaTime::DefaultTimeScale);
    Require(_ZNK3WTF9MediaTime8toDoubleEv(&def) == 0.0);
    Require(_ZNK3WTF9MediaTime7toFloatEv(&def) == 0.0f);
    Require(_ZNK3WTF9MediaTimentEv(&def));
    Require(!_ZNK3WTF9MediaTimecvbEv(&def));

    WTF::MediaTime def2;
    _ZN3WTF9MediaTimeC2Ev(&def2);
    Require(_ZNK3WTF9MediaTimeeqERKS0_(&def, def2));

    WTF::MediaTime copy1;
    _ZN3WTF9MediaTimeC1ERKS0_(&copy1, def);
    Require(_ZNK3WTF9MediaTimeeqERKS0_(&copy1, def));

    WTF::MediaTime copy2;
    _ZN3WTF9MediaTimeC2ERKS0_(&copy2, def);
    Require(_ZNK3WTF9MediaTimeeqERKS0_(&copy2, def));

    WTF::MediaTime assigned;
    _ZN3WTF9MediaTimeC1Ev(&assigned);
    _ZN3WTF9MediaTimeaSERKS0_(&assigned, def);
    Require(_ZNK3WTF9MediaTimeeqERKS0_(&assigned, def));

    const auto& zero = _ZN3WTF9MediaTime8zeroTimeEv();
    Require(_ZNK3WTF9MediaTime7isValidEv(&zero));
    Require(_ZNK3WTF9MediaTime8toDoubleEv(&zero) == 0.0);
    Require(_ZNK3WTF9MediaTimeeqERKS0_(&def, zero));

    const auto& invalid = _ZN3WTF9MediaTime11invalidTimeEv();
    Require(_ZNK3WTF9MediaTime9isInvalidEv(&invalid));
    Require(!_ZNK3WTF9MediaTime7isValidEv(&invalid));
    Require(std::isnan(_ZNK3WTF9MediaTime8toDoubleEv(&invalid)));
    Require(std::isnan(_ZNK3WTF9MediaTime7toFloatEv(&invalid)));
    Require(_ZNK3WTF9MediaTimentEv(&invalid));
    Require(!_ZNK3WTF9MediaTimecvbEv(&invalid));

    const auto& posInf = _ZN3WTF9MediaTime20positiveInfiniteTimeEv();
    Require(_ZNK3WTF9MediaTime18isPositiveInfiniteEv(&posInf));
    Require(_ZNK3WTF9MediaTime7isValidEv(&posInf));
    Require(!_ZNK3WTF9MediaTime18isNegativeInfiniteEv(&posInf));
    Require(std::isinf(_ZNK3WTF9MediaTime8toDoubleEv(&posInf)));
    Require(_ZNK3WTF9MediaTime8toDoubleEv(&posInf) > 0);
    Require(std::isinf(_ZNK3WTF9MediaTime7toFloatEv(&posInf)));
    Require(_ZNK3WTF9MediaTime7toFloatEv(&posInf) > 0);

    const auto& negInf = _ZN3WTF9MediaTime20negativeInfiniteTimeEv();
    Require(_ZNK3WTF9MediaTime18isNegativeInfiniteEv(&negInf));
    Require(_ZNK3WTF9MediaTime7isValidEv(&negInf));
    Require(!_ZNK3WTF9MediaTime18isPositiveInfiniteEv(&negInf));
    Require(std::isinf(_ZNK3WTF9MediaTime8toDoubleEv(&negInf)));
    Require(_ZNK3WTF9MediaTime8toDoubleEv(&negInf) < 0);
    Require(std::isinf(_ZNK3WTF9MediaTime7toFloatEv(&negInf)));
    Require(_ZNK3WTF9MediaTime7toFloatEv(&negInf) < 0);

    const auto& indef = _ZN3WTF9MediaTime14indefiniteTimeEv();
    Require(_ZNK3WTF9MediaTime12isIndefiniteEv(&indef));
    Require(!_ZNK3WTF9MediaTime18isPositiveInfiniteEv(&indef));
    Require(!_ZNK3WTF9MediaTime18isNegativeInfiniteEv(&indef));
    Require(std::isnan(_ZNK3WTF9MediaTime8toDoubleEv(&indef)));
    Require(std::isnan(_ZNK3WTF9MediaTime7toFloatEv(&indef)));
}

void TestMediaTimeCreationAndConversions() {
    WTF::MediaTime t1 = _ZN3WTF9MediaTime16createWithDoubleEd(2.5);
    Require(_ZNK3WTF9MediaTime7isValidEv(&t1));
    Require(_ZNK3WTF9MediaTime14hasDoubleValueEv(&t1));
    Require(_ZNK3WTF9MediaTime8toDoubleEv(&t1) == 2.5);
    Require(_ZNK3WTF9MediaTime7toFloatEv(&t1) == 2.5f);
    Require(_ZNK3WTF9MediaTimecvbEv(&t1));
    Require(!_ZNK3WTF9MediaTimentEv(&t1));

    WTF::MediaTime tNan = _ZN3WTF9MediaTime16createWithDoubleEd(std::numeric_limits<double>::quiet_NaN());
    Require(_ZNK3WTF9MediaTime9isInvalidEv(&tNan));

    WTF::MediaTime tPosInf = _ZN3WTF9MediaTime16createWithDoubleEd(std::numeric_limits<double>::infinity());
    Require(_ZNK3WTF9MediaTime18isPositiveInfiniteEv(&tPosInf));

    WTF::MediaTime tNegInf = _ZN3WTF9MediaTime16createWithDoubleEd(-std::numeric_limits<double>::infinity());
    Require(_ZNK3WTF9MediaTime18isNegativeInfiniteEv(&tNegInf));

    WTF::MediaTime t2 = _ZN3WTF9MediaTime16createWithDoubleEdj(2.5, 1000);
    Require(_ZNK3WTF9MediaTime7isValidEv(&t2));
    Require(!_ZNK3WTF9MediaTime14hasDoubleValueEv(&t2));
    Require(_ZNK3WTF9MediaTime9timeValueEv(&t2) == 2500);
    Require(_ZNK3WTF9MediaTime9timeScaleEv(&t2) == 1000);
    Require(_ZNK3WTF9MediaTime8toDoubleEv(&t2) == 2.5);
    Require(_ZNK3WTF9MediaTimeeqERKS0_(&t1, t2));

    WTF::MediaTime t2Nan = _ZN3WTF9MediaTime16createWithDoubleEdj(std::numeric_limits<double>::quiet_NaN(), 1000);
    Require(_ZNK3WTF9MediaTime9isInvalidEv(&t2Nan));

    WTF::MediaTime t2ZeroScale = _ZN3WTF9MediaTime16createWithDoubleEdj(2.5, 0);
    Require(_ZNK3WTF9MediaTime18isPositiveInfiniteEv(&t2ZeroScale));

    WTF::MediaTime t2ZeroScaleNeg = _ZN3WTF9MediaTime16createWithDoubleEdj(-2.5, 0);
    Require(_ZNK3WTF9MediaTime18isNegativeInfiniteEv(&t2ZeroScaleNeg));

    WTF::MediaTime t2NegProduct = _ZN3WTF9MediaTime16createWithDoubleEdj(-1e12, 10000000);
    Require(_ZNK3WTF9MediaTime7isValidEv(&t2NegProduct));
    Require(_ZNK3WTF9MediaTime9timeScaleEv(&t2NegProduct) < 10000000);
    Require(std::fabs(_ZNK3WTF9MediaTime8toDoubleEv(&t2NegProduct) + 1e12) < 1e-3);

    WTF::MediaTime f1 = _ZN3WTF9MediaTime15createWithFloatEf(1.25f);
    Require(_ZNK3WTF9MediaTime14hasDoubleValueEv(&f1));
    Require(_ZNK3WTF9MediaTime7toFloatEv(&f1) == 1.25f);

    WTF::MediaTime fNan = _ZN3WTF9MediaTime15createWithFloatEf(std::numeric_limits<float>::quiet_NaN());
    Require(_ZNK3WTF9MediaTime9isInvalidEv(&fNan));

    WTF::MediaTime fPosInf = _ZN3WTF9MediaTime15createWithFloatEf(std::numeric_limits<float>::infinity());
    Require(_ZNK3WTF9MediaTime18isPositiveInfiniteEv(&fPosInf));

    WTF::MediaTime fNegInf = _ZN3WTF9MediaTime15createWithFloatEf(-std::numeric_limits<float>::infinity());
    Require(_ZNK3WTF9MediaTime18isNegativeInfiniteEv(&fNegInf));

    WTF::MediaTime f2 = _ZN3WTF9MediaTime15createWithFloatEfj(1.25f, 100);
    Require(!_ZNK3WTF9MediaTime14hasDoubleValueEv(&f2));
    Require(_ZNK3WTF9MediaTime9timeValueEv(&f2) == 125);
    Require(_ZNK3WTF9MediaTime9timeScaleEv(&f2) == 100);

    WTF::MediaTime f2Nan = _ZN3WTF9MediaTime15createWithFloatEfj(std::numeric_limits<float>::quiet_NaN(), 100);
    Require(_ZNK3WTF9MediaTime9isInvalidEv(&f2Nan));

    WTF::MediaTime f2ZeroScale = _ZN3WTF9MediaTime15createWithFloatEfj(1.25f, 0);
    Require(_ZNK3WTF9MediaTime18isPositiveInfiniteEv(&f2ZeroScale));

    WTF::MediaTime f2ZeroScaleNeg = _ZN3WTF9MediaTime15createWithFloatEfj(-1.25f, 0);
    Require(_ZNK3WTF9MediaTime18isNegativeInfiniteEv(&f2ZeroScaleNeg));

    WTF::MediaTime custom;
    _ZN3WTF9MediaTimeC1Eljh(&custom, 300, 10, WTF::MediaTime::Valid);
    Require(_ZNK3WTF9MediaTime8toDoubleEv(&custom) == 30.0);
    Require(_ZNK3WTF9MediaTime9timeFlagsEv(&custom) == WTF::MediaTime::Valid);

    WTF::MediaTime custom2;
    _ZN3WTF9MediaTimeC2Eljh(&custom2, 300, 10, WTF::MediaTime::Valid);
    Require(_ZNK3WTF9MediaTimeeqERKS0_(&custom, custom2));

    WTF::MediaTime zeroScalePos;
    _ZN3WTF9MediaTimeC1Eljh(&zeroScalePos, 5, 0, WTF::MediaTime::Valid);
    Require(_ZNK3WTF9MediaTime18isPositiveInfiniteEv(&zeroScalePos));

    WTF::MediaTime zeroScaleNeg;
    _ZN3WTF9MediaTimeC1Eljh(&zeroScaleNeg, -5, 0, WTF::MediaTime::Valid);
    Require(_ZNK3WTF9MediaTime18isNegativeInfiniteEv(&zeroScaleNeg));

    WTF::MediaTime zeroScaleInvalid;
    _ZN3WTF9MediaTimeC1Eljh(&zeroScaleInvalid, -5, 0, 0);
    Require(_ZNK3WTF9MediaTime9isInvalidEv(&zeroScaleInvalid));
}

void TestMediaTimeArithmeticAndComparison() {
    WTF::MediaTime a = _ZN3WTF9MediaTime16createWithDoubleEdj(1.0, 1000);
    WTF::MediaTime b = _ZN3WTF9MediaTime16createWithDoubleEdj(2.0, 1000);

    Require(_ZNK3WTF9MediaTimeltERKS0_(&a, b));
    Require(_ZNK3WTF9MediaTimeleERKS0_(&a, b));
    Require(!_ZNK3WTF9MediaTimegtERKS0_(&a, b));
    Require(!_ZNK3WTF9MediaTimegeERKS0_(&a, b));
    Require(!_ZNK3WTF9MediaTimeeqERKS0_(&a, b));
    Require(_ZNK3WTF9MediaTime7compareERKS0_(&a, b) == WTF::MediaTime::LessThan);

    Require(_ZNK3WTF9MediaTimegtERKS0_(&b, a));
    Require(_ZNK3WTF9MediaTimegeERKS0_(&b, a));
    Require(!_ZNK3WTF9MediaTimeltERKS0_(&b, a));
    Require(!_ZNK3WTF9MediaTimeleERKS0_(&b, a));
    Require(_ZNK3WTF9MediaTime7compareERKS0_(&b, a) == WTF::MediaTime::GreaterThan);

    WTF::MediaTime mid = _ZN3WTF9MediaTime16createWithDoubleEdj(1.5, 1000);
    Require(_ZNK3WTF9MediaTime9isBetweenERKS0_S2_(&mid, a, b));
    Require(_ZNK3WTF9MediaTime9isBetweenERKS0_S2_(&mid, b, a));

    WTF::MediaTime outside = _ZN3WTF9MediaTime16createWithDoubleEdj(5.0, 1000);
    Require(!_ZNK3WTF9MediaTime9isBetweenERKS0_S2_(&outside, a, b));

    WTF::MediaTime sum = _ZNK3WTF9MediaTimeplERKS0_(&a, b);
    Require(_ZNK3WTF9MediaTime8toDoubleEv(&sum) == 3.0);

    WTF::MediaTime sumInPlace = a;
    _ZN3WTF9MediaTimepLERKS0_(&sumInPlace, b);
    Require(_ZNK3WTF9MediaTime8toDoubleEv(&sumInPlace) == 3.0);

    const auto& posInf = _ZN3WTF9MediaTime20positiveInfiniteTimeEv();
    const auto& negInf = _ZN3WTF9MediaTime20negativeInfiniteTimeEv();
    const auto& invalid = _ZN3WTF9MediaTime11invalidTimeEv();

    WTF::MediaTime infSum = _ZNK3WTF9MediaTimeplERKS0_(&posInf, negInf);
    Require(_ZNK3WTF9MediaTime9isInvalidEv(&infSum));

    WTF::MediaTime invSum = _ZNK3WTF9MediaTimeplERKS0_(&a, invalid);
    Require(_ZNK3WTF9MediaTime9isInvalidEv(&invSum));

    WTF::MediaTime diff = _ZNK3WTF9MediaTimemiERKS0_(&b, a);
    Require(_ZNK3WTF9MediaTime8toDoubleEv(&diff) == 1.0);

    WTF::MediaTime diffInPlace = b;
    _ZN3WTF9MediaTimemIERKS0_(&diffInPlace, a);
    Require(_ZNK3WTF9MediaTime8toDoubleEv(&diffInPlace) == 1.0);

    WTF::MediaTime infDiff = _ZNK3WTF9MediaTimemiERKS0_(&posInf, posInf);
    Require(_ZNK3WTF9MediaTime9isInvalidEv(&infDiff));

    WTF::MediaTime invDiff = _ZNK3WTF9MediaTimemiERKS0_(&a, invalid);
    Require(_ZNK3WTF9MediaTime9isInvalidEv(&invDiff));

    WTF::MediaTime neg = _ZNK3WTF9MediaTimengEv(&a);
    Require(_ZNK3WTF9MediaTime8toDoubleEv(&neg) == -1.0);

    WTF::MediaTime negInv = _ZNK3WTF9MediaTimengEv(&invalid);
    Require(_ZNK3WTF9MediaTime9isInvalidEv(&negInv));

    WTF::MediaTime negPosInf = _ZNK3WTF9MediaTimengEv(&posInf);
    Require(_ZNK3WTF9MediaTime18isNegativeInfiniteEv(&negPosInf));

    WTF::MediaTime mul = _ZNK3WTF9MediaTimemlEi(&a, 5);
    Require(_ZNK3WTF9MediaTime8toDoubleEv(&mul) == 5.0);

    WTF::MediaTime mulZero = _ZNK3WTF9MediaTimemlEi(&a, 0);
    Require(_ZNK3WTF9MediaTime8toDoubleEv(&mulZero) == 0.0);

    WTF::MediaTime mulInv = _ZNK3WTF9MediaTimemlEi(&invalid, 5);
    Require(_ZNK3WTF9MediaTime9isInvalidEv(&mulInv));

    WTF::MediaTime absVal = _ZN3WTF3absERKNS_9MediaTimeE(neg);
    Require(_ZNK3WTF9MediaTime8toDoubleEv(&absVal) == 1.0);

    WTF::MediaTime absInv = _ZN3WTF3absERKNS_9MediaTimeE(invalid);
    Require(_ZNK3WTF9MediaTime9isInvalidEv(&absInv));

    WTF::MediaTime absNegInf = _ZN3WTF3absERKNS_9MediaTimeE(negInf);
    Require(_ZNK3WTF9MediaTime18isPositiveInfiniteEv(&absNegInf));

    WTF::MediaTime scaled = _ZNK3WTF9MediaTime11toTimeScaleEjNS0_13RoundingFlagsE(&a, 100, WTF::MediaTime::RoundingFlags::HalfAwayFromZero);
    Require(_ZNK3WTF9MediaTime9timeScaleEv(&scaled) == 100);
    Require(_ZNK3WTF9MediaTime9timeValueEv(&scaled) == 100);
    Require(_ZNK3WTF9MediaTime8toDoubleEv(&scaled) == 1.0);

    WTF::MediaTime frac;
    _ZN3WTF9MediaTimeC1Eljh(&frac, 1, 3, WTF::MediaTime::Valid);

    WTF::MediaTime roundHalf = _ZNK3WTF9MediaTime11toTimeScaleEjNS0_13RoundingFlagsE(&frac, 10, WTF::MediaTime::RoundingFlags::HalfAwayFromZero);
    Require(_ZNK3WTF9MediaTime14hasBeenRoundedEv(&roundHalf));
    Require(_ZNK3WTF9MediaTime9timeValueEv(&roundHalf) == 3);

    WTF::MediaTime roundTowardZero = _ZNK3WTF9MediaTime11toTimeScaleEjNS0_13RoundingFlagsE(&frac, 10, WTF::MediaTime::RoundingFlags::TowardZero);
    Require(_ZNK3WTF9MediaTime9timeValueEv(&roundTowardZero) == 3);

    WTF::MediaTime roundAwayFromZero = _ZNK3WTF9MediaTime11toTimeScaleEjNS0_13RoundingFlagsE(&frac, 10, WTF::MediaTime::RoundingFlags::AwayFromZero);
    Require(_ZNK3WTF9MediaTime9timeValueEv(&roundAwayFromZero) == 4);

    WTF::MediaTime roundTowardPosInf = _ZNK3WTF9MediaTime11toTimeScaleEjNS0_13RoundingFlagsE(&frac, 10, WTF::MediaTime::RoundingFlags::TowardPositiveInfinity);
    Require(_ZNK3WTF9MediaTime9timeValueEv(&roundTowardPosInf) == 4);

    WTF::MediaTime roundTowardNegInf = _ZNK3WTF9MediaTime11toTimeScaleEjNS0_13RoundingFlagsE(&frac, 10, WTF::MediaTime::RoundingFlags::TowardNegativeInfinity);
    Require(_ZNK3WTF9MediaTime9timeValueEv(&roundTowardNegInf) == 3);

    WTF::MediaTime negFrac;
    _ZN3WTF9MediaTimeC1Eljh(&negFrac, -1, 3, WTF::MediaTime::Valid);
    WTF::MediaTime negRoundAway = _ZNK3WTF9MediaTime11toTimeScaleEjNS0_13RoundingFlagsE(&negFrac, 10, WTF::MediaTime::RoundingFlags::AwayFromZero);
    Require(_ZNK3WTF9MediaTime9timeValueEv(&negRoundAway) == -4);

    WTF::MediaTime zeroScaleTest = a;
    _ZN3WTF9MediaTime12setTimeScaleEjNS0_13RoundingFlagsE(&zeroScaleTest, 0, WTF::MediaTime::RoundingFlags::HalfAwayFromZero);
    Require(_ZNK3WTF9MediaTime18isPositiveInfiniteEv(&zeroScaleTest));

    WTF::MediaTime zeroScaleNegTest = neg;
    _ZN3WTF9MediaTime12setTimeScaleEjNS0_13RoundingFlagsE(&zeroScaleNegTest, 0, WTF::MediaTime::RoundingFlags::HalfAwayFromZero);
    Require(_ZNK3WTF9MediaTime18isNegativeInfiniteEv(&zeroScaleNegTest));
}

void TestMediaTimeOverflow() {
    constexpr int64_t max = std::numeric_limits<int64_t>::max();
    constexpr int64_t min = std::numeric_limits<int64_t>::min();
    WTF::MediaTime one(1, 1, WTF::MediaTime::Valid);
    WTF::MediaTime top(max, 1, WTF::MediaTime::Valid);
    WTF::MediaTime bottom(min, 1, WTF::MediaTime::Valid);

    WTF::MediaTime sum = _ZNK3WTF9MediaTimeplERKS0_(&top, one);
    Require(_ZNK3WTF9MediaTime18isPositiveInfiniteEv(&sum));
    WTF::MediaTime difference = _ZNK3WTF9MediaTimemiERKS0_(&bottom, one);
    Require(_ZNK3WTF9MediaTime18isNegativeInfiniteEv(&difference));
    WTF::MediaTime negativeSum = _ZNK3WTF9MediaTimeplERKS0_(&bottom, bottom);
    Require(_ZNK3WTF9MediaTime18isNegativeInfiniteEv(&negativeSum));
    WTF::MediaTime positiveDifference = _ZNK3WTF9MediaTimemiERKS0_(&top, bottom);
    Require(_ZNK3WTF9MediaTime18isPositiveInfiniteEv(&positiveDifference));

    WTF::MediaTime nearTop(max - 1, 2, WTF::MediaTime::Valid);
    WTF::MediaTime two(2, 2, WTF::MediaTime::Valid);
    WTF::MediaTime rescaledSum = _ZNK3WTF9MediaTimeplERKS0_(&nearTop, two);
    Require(_ZNK3WTF9MediaTime7isValidEv(&rescaledSum));
    Require(_ZNK3WTF9MediaTime9timeScaleEv(&rescaledSum) == 1);
    Require(_ZNK3WTF9MediaTime9timeValueEv(&rescaledSum) == (int64_t(1) << 62));

    WTF::MediaTime nearBottom(min + 1, 2, WTF::MediaTime::Valid);
    WTF::MediaTime rescaledDifference = _ZNK3WTF9MediaTimemiERKS0_(&nearBottom, two);
    Require(_ZNK3WTF9MediaTime7isValidEv(&rescaledDifference));
    Require(_ZNK3WTF9MediaTime9timeScaleEv(&rescaledDifference) == 1);
    Require(_ZNK3WTF9MediaTime9timeValueEv(&rescaledDifference) == -(int64_t(1) << 62) - 1);

    WTF::MediaTime product = _ZNK3WTF9MediaTimemlEi(&top, 2);
    Require(_ZNK3WTF9MediaTime18isPositiveInfiniteEv(&product));
    WTF::MediaTime negativeProduct = _ZNK3WTF9MediaTimemlEi(&top, -2);
    Require(_ZNK3WTF9MediaTime18isNegativeInfiniteEv(&negativeProduct));
    WTF::MediaTime bottomProduct = _ZNK3WTF9MediaTimemlEi(&bottom, 2);
    Require(_ZNK3WTF9MediaTime18isNegativeInfiniteEv(&bottomProduct));
    WTF::MediaTime rescaledProduct = _ZNK3WTF9MediaTimemlEi(&nearTop, 2);
    Require(_ZNK3WTF9MediaTime7isValidEv(&rescaledProduct));
    Require(_ZNK3WTF9MediaTime9timeScaleEv(&rescaledProduct) == 1);
    Require(_ZNK3WTF9MediaTime9timeValueEv(&rescaledProduct) == max - 1);
}

void TestMediaTimeGuestReturnShape() {
    using AbsShape = WTF::MediaTime* (APS5_VABI*)(WTF::MediaTime*, const WTF::MediaTime*);
    using ScaleShape = WTF::MediaTime* (APS5_VABI*)(WTF::MediaTime*, const WTF::MediaTime*, uint32_t, WTF::MediaTime::RoundingFlags);
    using AddShape = WTF::MediaTime* (APS5_VABI*)(WTF::MediaTime*, const WTF::MediaTime*, const WTF::MediaTime*);
    WTF::MediaTime negative(-3, 2, WTF::MediaTime::Valid);
    WTF::MediaTime result(77, 77, 0);
    auto abs = reinterpret_cast<AbsShape>(&_ZN3WTF3absERKNS_9MediaTimeE);
    Require(abs(&result, &negative) == &result);
    Require(result.m_timeValue == 3 && result.m_timeScale == 2 && (result.m_timeFlags & WTF::MediaTime::Valid));
    WTF::MediaTime half(1, 2, WTF::MediaTime::Valid);
    WTF::MediaTime scaled(77, 77, 0);
    auto toScale = reinterpret_cast<ScaleShape>(&_ZNK3WTF9MediaTime11toTimeScaleEjNS0_13RoundingFlagsE);
    Require(toScale(&scaled, &half, 1000, WTF::MediaTime::RoundingFlags::HalfAwayFromZero) == &scaled);
    Require(scaled.m_timeValue == 500 && scaled.m_timeScale == 1000);
    WTF::MediaTime sum(77, 77, 0);
    auto add = reinterpret_cast<AddShape>(&_ZNK3WTF9MediaTimeplERKS0_);
    Require(add(&sum, &half, &half) == &sum);
    Require(sum.m_timeValue * 1 == static_cast<int64_t>(sum.m_timeScale));
}

void TestMediaTimeMemory() {
    void* mem = std::malloc(sizeof(WTF::MediaTime));
    Require(mem != nullptr);
    WTF::NotNullTag tag{};
    void* placedTag = _ZN3WTF9MediaTimenwEm10NotNullTagPv(sizeof(WTF::MediaTime), tag, mem);
    Require(placedTag == mem);
    void* placed = _ZN3WTF9MediaTimenwEmPv(sizeof(WTF::MediaTime), mem);
    Require(placed == mem);
    auto* t = static_cast<WTF::MediaTime*>(placed);
    _ZN3WTF9MediaTimeC1Eljh(t, 42, 1, WTF::MediaTime::Valid);
    Require(_ZNK3WTF9MediaTime8toDoubleEv(t) == 42.0);
    std::free(mem);

    void* arrMem = std::malloc(sizeof(WTF::MediaTime) * 2);
    Require(arrMem != nullptr);
    void* arrPlaced = _ZN3WTF9MediaTimenaEmPv(sizeof(WTF::MediaTime) * 2, arrMem);
    Require(arrPlaced == arrMem);
    std::free(arrMem);
}

void TestPlatformTimeRanges() {
    WebCore::PlatformTimeRanges emptyRanges;
    _ZN7WebCore18PlatformTimeRangesC1Ev(&emptyRanges);
    Require(_ZNK7WebCore18PlatformTimeRanges6lengthEv(&emptyRanges) == 0);
    WTF::MediaTime emptyMax = _ZNK7WebCore18PlatformTimeRanges19maximumBufferedTimeEv(&emptyRanges);
    Require(_ZNK3WTF9MediaTime9isInvalidEv(&emptyMax));
    WTF::MediaTime emptyZero = _ZN3WTF9MediaTime8zeroTimeEv();
    WTF::MediaTime emptyNear = _ZNK7WebCore18PlatformTimeRanges7nearestERKN3WTF9MediaTimeE(&emptyRanges, emptyZero);
    Require(_ZNK3WTF9MediaTime9isInvalidEv(&emptyNear));
    bool emptyValid = true;
    WTF::MediaTime emptyStart = _ZNK7WebCore18PlatformTimeRanges5startEjRb(&emptyRanges, 0, emptyValid);
    Require(!emptyValid && _ZNK3WTF9MediaTime8toDoubleEv(&emptyStart) == 0.0);
    WTF::MediaTime emptyEnd = _ZNK7WebCore18PlatformTimeRanges3endEjRb(&emptyRanges, 0, emptyValid);
    Require(!emptyValid && _ZNK3WTF9MediaTime8toDoubleEv(&emptyEnd) == 0.0);
    WTF::MediaTime emptyDur = _ZNK7WebCore18PlatformTimeRanges8durationEj(&emptyRanges, 0);
    Require(_ZNK3WTF9MediaTime9isInvalidEv(&emptyDur));
    WTF::MediaTime emptyTot = _ZNK7WebCore18PlatformTimeRanges13totalDurationEv(&emptyRanges);
    Require(_ZNK3WTF9MediaTime8toDoubleEv(&emptyTot) == 0.0);

    WebCore::PlatformTimeRanges invalidAddRanges;
    _ZN7WebCore18PlatformTimeRangesC1Ev(&invalidAddRanges);
    WTF::MediaTime fiveTime = _ZN3WTF9MediaTime16createWithDoubleEd(5.0);
    WTF::MediaTime zeroTime = _ZN3WTF9MediaTime8zeroTimeEv();
    _ZN7WebCore18PlatformTimeRanges3addERKN3WTF9MediaTimeES4_(&invalidAddRanges, fiveTime, zeroTime);
    Require(_ZNK7WebCore18PlatformTimeRanges6lengthEv(&invalidAddRanges) == 1);
    WTF::MediaTime invalidAddStart = _ZNK7WebCore18PlatformTimeRanges5startEj(&invalidAddRanges, 0);
    Require(_ZNK3WTF9MediaTime8toDoubleEv(&invalidAddStart) == 5.0);
    WTF::MediaTime invalidAddEnd = _ZNK7WebCore18PlatformTimeRanges3endEj(&invalidAddRanges, 0);
    Require(_ZNK3WTF9MediaTime8toDoubleEv(&invalidAddEnd) == 0.0);
    _ZN7WebCore18PlatformTimeRangesD1Ev(&invalidAddRanges);

    WebCore::PlatformTimeRanges tieRanges;
    _ZN7WebCore18PlatformTimeRangesC1Ev(&tieRanges);
    WTF::MediaTime tieStart;
    WTF::MediaTime tieEnd;
    _ZN3WTF9MediaTimeC1Eljh(&tieStart, 0, 1000, WTF::MediaTime::Valid);
    _ZN3WTF9MediaTimeC1Eljh(&tieEnd, 5000, 1000, WTF::MediaTime::Valid);
    _ZN7WebCore18PlatformTimeRanges3addERKN3WTF9MediaTimeES4_(&tieRanges, tieStart, tieEnd);
    WTF::MediaTime sameStart;
    WTF::MediaTime sameEnd;
    _ZN3WTF9MediaTimeC1Eljh(&sameStart, 0, 90000, WTF::MediaTime::Valid);
    _ZN3WTF9MediaTimeC1Eljh(&sameEnd, 450000, 90000, WTF::MediaTime::Valid);
    _ZN7WebCore18PlatformTimeRanges3addERKN3WTF9MediaTimeES4_(&tieRanges, sameStart, sameEnd);
    Require(_ZNK7WebCore18PlatformTimeRanges6lengthEv(&tieRanges) == 1);
    bool tieValid = false;
    WTF::MediaTime mergedStart = _ZNK7WebCore18PlatformTimeRanges5startEjRb(&tieRanges, 0, tieValid);
    Require(tieValid && mergedStart.m_timeValue == 0 && mergedStart.m_timeScale == 90000);
    WTF::MediaTime mergedEnd = _ZNK7WebCore18PlatformTimeRanges3endEjRb(&tieRanges, 0, tieValid);
    Require(tieValid && mergedEnd.m_timeValue == 450000 && mergedEnd.m_timeScale == 90000);
    WTF::MediaTime shortStart;
    WTF::MediaTime shortEnd;
    _ZN3WTF9MediaTimeC1Eljh(&shortStart, 0, 30000, WTF::MediaTime::Valid);
    _ZN3WTF9MediaTimeC1Eljh(&shortEnd, 60000, 30000, WTF::MediaTime::Valid);
    _ZN7WebCore18PlatformTimeRanges3addERKN3WTF9MediaTimeES4_(&tieRanges, shortStart, shortEnd);
    Require(_ZNK7WebCore18PlatformTimeRanges6lengthEv(&tieRanges) == 1);
    mergedStart = _ZNK7WebCore18PlatformTimeRanges5startEjRb(&tieRanges, 0, tieValid);
    Require(tieValid && mergedStart.m_timeValue == 0 && mergedStart.m_timeScale == 30000);
    mergedEnd = _ZNK7WebCore18PlatformTimeRanges3endEjRb(&tieRanges, 0, tieValid);
    Require(tieValid && mergedEnd.m_timeValue == 450000 && mergedEnd.m_timeScale == 90000);
    WTF::MediaTime doubleStart = _ZN3WTF9MediaTime16createWithDoubleEd(0.0);
    WTF::MediaTime doubleEnd = _ZN3WTF9MediaTime16createWithDoubleEd(5.0);
    _ZN7WebCore18PlatformTimeRanges3addERKN3WTF9MediaTimeES4_(&tieRanges, doubleStart, doubleEnd);
    Require(_ZNK7WebCore18PlatformTimeRanges6lengthEv(&tieRanges) == 1);
    mergedStart = _ZNK7WebCore18PlatformTimeRanges5startEjRb(&tieRanges, 0, tieValid);
    Require(tieValid && (mergedStart.m_timeFlags & WTF::MediaTime::DoubleValue) != 0);
    mergedEnd = _ZNK7WebCore18PlatformTimeRanges3endEjRb(&tieRanges, 0, tieValid);
    Require(tieValid && (mergedEnd.m_timeFlags & WTF::MediaTime::DoubleValue) != 0);
    Require(_ZNK3WTF9MediaTime8toDoubleEv(&mergedEnd) == 5.0);
    _ZN7WebCore18PlatformTimeRangesD1Ev(&tieRanges);

    WebCore::PlatformTimeRanges ranges;
    _ZN7WebCore18PlatformTimeRangesC1Ev(&ranges);

    WebCore::PlatformTimeRanges ranges2;
    _ZN7WebCore18PlatformTimeRangesC2Ev(&ranges2);
    Require(_ZNK7WebCore18PlatformTimeRanges6lengthEv(&ranges2) == 0);
    _ZN7WebCore18PlatformTimeRangesD2Ev(&ranges2);

    WTF::MediaTime zero = _ZN3WTF9MediaTime8zeroTimeEv();
    WTF::MediaTime five = _ZN3WTF9MediaTime16createWithDoubleEd(5.0);
    WTF::MediaTime ten = _ZN3WTF9MediaTime16createWithDoubleEd(10.0);
    WTF::MediaTime fifteen = _ZN3WTF9MediaTime16createWithDoubleEd(15.0);

    WebCore::PlatformTimeRanges ranges3;
    _ZN7WebCore18PlatformTimeRangesC2ERKN3WTF9MediaTimeES4_(&ranges3, zero, five);
    Require(_ZNK7WebCore18PlatformTimeRanges6lengthEv(&ranges3) == 1);
    _ZN7WebCore18PlatformTimeRangesD1Ev(&ranges3);

    _ZN7WebCore18PlatformTimeRanges3addERKN3WTF9MediaTimeES4_(&ranges, zero, five);
    Require(_ZNK7WebCore18PlatformTimeRanges6lengthEv(&ranges) == 1);
    bool valid = false;
    WTF::MediaTime s0 = _ZNK7WebCore18PlatformTimeRanges5startEjRb(&ranges, 0, valid);
    Require(valid && _ZNK3WTF9MediaTime8toDoubleEv(&s0) == 0.0);
    WTF::MediaTime s0NoVal = _ZNK7WebCore18PlatformTimeRanges5startEj(&ranges, 0);
    Require(_ZNK3WTF9MediaTime8toDoubleEv(&s0NoVal) == 0.0);

    WTF::MediaTime e0 = _ZNK7WebCore18PlatformTimeRanges3endEjRb(&ranges, 0, valid);
    Require(valid && _ZNK3WTF9MediaTime8toDoubleEv(&e0) == 5.0);
    WTF::MediaTime e0NoVal = _ZNK7WebCore18PlatformTimeRanges3endEj(&ranges, 0);
    Require(_ZNK3WTF9MediaTime8toDoubleEv(&e0NoVal) == 5.0);

    bool outValid = true;
    WTF::MediaTime sOut = _ZNK7WebCore18PlatformTimeRanges5startEjRb(&ranges, 99, outValid);
    Require(!outValid && _ZNK3WTF9MediaTime8toDoubleEv(&sOut) == 0.0);
    WTF::MediaTime eOut = _ZNK7WebCore18PlatformTimeRanges3endEjRb(&ranges, 99, outValid);
    Require(!outValid && _ZNK3WTF9MediaTime8toDoubleEv(&eOut) == 0.0);
    WTF::MediaTime durOut = _ZNK7WebCore18PlatformTimeRanges8durationEj(&ranges, 99);
    Require(_ZNK3WTF9MediaTime9isInvalidEv(&durOut));

    WTF::MediaTime dur0 = _ZNK7WebCore18PlatformTimeRanges8durationEj(&ranges, 0);
    Require(_ZNK3WTF9MediaTime8toDoubleEv(&dur0) == 5.0);
    WTF::MediaTime totDur = _ZNK7WebCore18PlatformTimeRanges13totalDurationEv(&ranges);
    Require(_ZNK3WTF9MediaTime8toDoubleEv(&totDur) == 5.0);
    WTF::MediaTime maxBuf = _ZNK7WebCore18PlatformTimeRanges19maximumBufferedTimeEv(&ranges);
    Require(_ZNK3WTF9MediaTime8toDoubleEv(&maxBuf) == 5.0);

    _ZN7WebCore18PlatformTimeRanges3addERKN3WTF9MediaTimeES4_(&ranges, ten, fifteen);
    Require(_ZNK7WebCore18PlatformTimeRanges6lengthEv(&ranges) == 2);
    WTF::MediaTime totDur2 = _ZNK7WebCore18PlatformTimeRanges13totalDurationEv(&ranges);
    Require(_ZNK3WTF9MediaTime8toDoubleEv(&totDur2) == 10.0);
    WTF::MediaTime maxBuf2 = _ZNK7WebCore18PlatformTimeRanges19maximumBufferedTimeEv(&ranges);
    Require(_ZNK3WTF9MediaTime8toDoubleEv(&maxBuf2) == 15.0);

    WTF::MediaTime t3 = _ZN3WTF9MediaTime16createWithDoubleEd(3.0);
    WTF::MediaTime t8 = _ZN3WTF9MediaTime16createWithDoubleEd(8.0);
    Require(_ZNK7WebCore18PlatformTimeRanges7containERKN3WTF9MediaTimeE(&ranges, t3));
    Require(!_ZNK7WebCore18PlatformTimeRanges7containERKN3WTF9MediaTimeE(&ranges, t8));
    Require(_ZNK7WebCore18PlatformTimeRanges4findERKN3WTF9MediaTimeE(&ranges, t3) == 0);
    Require(_ZNK7WebCore18PlatformTimeRanges4findERKN3WTF9MediaTimeE(&ranges, t8) == static_cast<std::size_t>(-1));

    WTF::MediaTime nearT = _ZNK7WebCore18PlatformTimeRanges7nearestERKN3WTF9MediaTimeE(&ranges, t8);
    double nearTd = _ZNK3WTF9MediaTime8toDoubleEv(&nearT);
    Require(nearTd == 5.0 || nearTd == 10.0);

    WebCore::PlatformTimeRanges copyRanges1;
    _ZN7WebCore18PlatformTimeRangesC1ERKS0_(&copyRanges1, ranges);
    Require(_ZNK7WebCore18PlatformTimeRanges6lengthEv(&copyRanges1) == 2);
    _ZN7WebCore18PlatformTimeRangesD1Ev(&copyRanges1);

    WebCore::PlatformTimeRanges copyRanges2;
    _ZN7WebCore18PlatformTimeRangesC2ERKS0_(&copyRanges2, ranges);
    Require(_ZNK7WebCore18PlatformTimeRanges6lengthEv(&copyRanges2) == 2);

    WebCore::PlatformTimeRanges assignedRanges;
    _ZN7WebCore18PlatformTimeRangesC1Ev(&assignedRanges);
    _ZN7WebCore18PlatformTimeRangesaSERKS0_(&assignedRanges, copyRanges2);
    Require(_ZNK7WebCore18PlatformTimeRanges6lengthEv(&assignedRanges) == 2);
    _ZN7WebCore18PlatformTimeRangesD1Ev(&assignedRanges);
    _ZN7WebCore18PlatformTimeRangesD1Ev(&copyRanges2);

    WebCore::PlatformTimeRanges inverted;
    _ZN7WebCore18PlatformTimeRangesC1ERKS0_(&inverted, ranges);
    _ZN7WebCore18PlatformTimeRanges6invertEv(&inverted);
    Require(_ZNK7WebCore18PlatformTimeRanges6lengthEv(&inverted) == 3);
    _ZN7WebCore18PlatformTimeRangesD1Ev(&inverted);

    WebCore::PlatformTimeRanges unioned;
    _ZN7WebCore18PlatformTimeRangesC1ERKS0_(&unioned, ranges);
    WebCore::PlatformTimeRanges otherRanges;
    WTF::MediaTime twenty = _ZN3WTF9MediaTime16createWithDoubleEd(20.0);
    WTF::MediaTime twentyFive = _ZN3WTF9MediaTime16createWithDoubleEd(25.0);
    _ZN7WebCore18PlatformTimeRangesC1ERKN3WTF9MediaTimeES4_(&otherRanges, twenty, twentyFive);
    _ZN7WebCore18PlatformTimeRanges9unionWithERKS0_(&unioned, otherRanges);
    Require(_ZNK7WebCore18PlatformTimeRanges6lengthEv(&unioned) == 3);
    _ZN7WebCore18PlatformTimeRangesD1Ev(&unioned);
    _ZN7WebCore18PlatformTimeRangesD1Ev(&otherRanges);

    WTF::MediaTime bridgeStart = _ZN3WTF9MediaTime16createWithDoubleEd(4.0);
    WTF::MediaTime bridgeEnd = _ZN3WTF9MediaTime16createWithDoubleEd(11.0);
    _ZN7WebCore18PlatformTimeRanges3addERKN3WTF9MediaTimeES4_(&ranges, bridgeStart, bridgeEnd);
    Require(_ZNK7WebCore18PlatformTimeRanges6lengthEv(&ranges) == 1);
    WTF::MediaTime durBridge = _ZNK7WebCore18PlatformTimeRanges8durationEj(&ranges, 0);
    Require(_ZNK3WTF9MediaTime8toDoubleEv(&durBridge) == 15.0);

    WebCore::PlatformTimeRanges other;
    _ZN7WebCore18PlatformTimeRangesC1ERKN3WTF9MediaTimeES4_(&other, zero, five);
    _ZN7WebCore18PlatformTimeRanges13intersectWithERKS0_(&ranges, other);
    Require(_ZNK7WebCore18PlatformTimeRanges6lengthEv(&ranges) == 1);
    WTF::MediaTime durOther = _ZNK7WebCore18PlatformTimeRanges8durationEj(&ranges, 0);
    Require(_ZNK3WTF9MediaTime8toDoubleEv(&durOther) == 5.0);

    _ZN7WebCore18PlatformTimeRanges5clearEv(&ranges);
    Require(_ZNK7WebCore18PlatformTimeRanges6lengthEv(&ranges) == 0);

    WebCore::PlatformTimeRanges::VectorRange vecRange1{nullptr, 0, 0};
    WebCore::PlatformTimeRanges fromVec1;
    _ZN7WebCore18PlatformTimeRangesC1EON3WTF6VectorINS0_5RangeELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEE(&fromVec1, &vecRange1);
    Require(_ZNK7WebCore18PlatformTimeRanges6lengthEv(&fromVec1) == 0);
    _ZN7WebCore18PlatformTimeRangesD1Ev(&fromVec1);

    WebCore::PlatformTimeRanges::VectorRange vecRange2{nullptr, 0, 0};
    WebCore::PlatformTimeRanges fromVec2;
    _ZN7WebCore18PlatformTimeRangesC2EON3WTF6VectorINS0_5RangeELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEE(&fromVec2, &vecRange2);
    Require(_ZNK7WebCore18PlatformTimeRanges6lengthEv(&fromVec2) == 0);
    _ZN7WebCore18PlatformTimeRangesD1Ev(&fromVec2);

    void* ptrMem = std::malloc(sizeof(WebCore::PlatformTimeRanges));
    Require(ptrMem != nullptr);
    WTF::NotNullTag ptrTag{};
    void* ptrPlacedTag = _ZN7WebCore18PlatformTimeRangesnwEm10NotNullTagPv(sizeof(WebCore::PlatformTimeRanges), ptrTag, ptrMem);
    Require(ptrPlacedTag == ptrMem);
    void* ptrPlaced = _ZN7WebCore18PlatformTimeRangesnwEmPv(sizeof(WebCore::PlatformTimeRanges), ptrMem);
    Require(ptrPlaced == ptrMem);
    std::free(ptrMem);

    void* arrPtrMem = std::malloc(sizeof(WebCore::PlatformTimeRanges) * 2);
    Require(arrPtrMem != nullptr);
    void* arrPtrPlaced = _ZN7WebCore18PlatformTimeRangesnaEmPv(sizeof(WebCore::PlatformTimeRanges) * 2, arrPtrMem);
    Require(arrPtrPlaced == arrPtrMem);
    std::free(arrPtrMem);

    _ZN7WebCore18PlatformTimeRangesD1Ev(&ranges);
    _ZN7WebCore18PlatformTimeRangesD1Ev(&other);
    _ZN7WebCore18PlatformTimeRangesD1Ev(&emptyRanges);
}

struct ExpectedRange {
    double start;
    double end;
};

bool SameTime(const WTF::MediaTime& time, double expected) {
    if (std::isnan(expected)) return _ZNK3WTF9MediaTime9isInvalidEv(&time);
    return _ZNK3WTF9MediaTime7isValidEv(&time) && _ZNK3WTF9MediaTime8toDoubleEv(&time) == expected;
}

bool RangesAre(const WebCore::PlatformTimeRanges* ranges, std::initializer_list<ExpectedRange> expected) {
    if (_ZNK7WebCore18PlatformTimeRanges6lengthEv(ranges) != expected.size()) return false;
    unsigned index = 0;
    for (const ExpectedRange& range : expected) {
        bool valid = false;
        WTF::MediaTime start = _ZNK7WebCore18PlatformTimeRanges5startEjRb(ranges, index, valid);
        if (!valid || !SameTime(start, range.start)) return false;
        valid = false;
        WTF::MediaTime end = _ZNK7WebCore18PlatformTimeRanges3endEjRb(ranges, index, valid);
        if (!valid || !SameTime(end, range.end)) return false;
        ++index;
    }
    return true;
}

void AddRange(WebCore::PlatformTimeRanges* ranges, double start, double end) {
    WTF::MediaTime first = _ZN3WTF9MediaTime16createWithDoubleEd(start);
    WTF::MediaTime last = _ZN3WTF9MediaTime16createWithDoubleEd(end);
    _ZN7WebCore18PlatformTimeRanges3addERKN3WTF9MediaTimeES4_(ranges, first, last);
}

bool AddGives(std::initializer_list<ExpectedRange> initial, double start, double end, std::initializer_list<ExpectedRange> expected) {
    WebCore::PlatformTimeRanges ranges;
    _ZN7WebCore18PlatformTimeRangesC1Ev(&ranges);
    for (const ExpectedRange& range : initial) AddRange(&ranges, range.start, range.end);
    bool same = RangesAre(&ranges, initial);
    AddRange(&ranges, start, end);
    same = same && RangesAre(&ranges, expected);
    _ZN7WebCore18PlatformTimeRangesD1Ev(&ranges);
    return same;
}

bool TimeRangesAre(const WebCore::TimeRanges* ranges, std::initializer_list<ExpectedRange> expected) {
    if (_ZNK7WebCore10TimeRanges6lengthEv(ranges) != expected.size()) return false;
    unsigned index = 0;
    for (const ExpectedRange& range : expected) {
        auto start = _ZNK7WebCore10TimeRanges5startEj(ranges, index);
        auto end = _ZNK7WebCore10TimeRanges3endEj(ranges, index);
        if (start.hasException() || end.hasException()) return false;
        const double first = start.returnValue();
        const double last = end.returnValue();
        if (std::isnan(range.start) ? !std::isnan(first) : first != range.start) return false;
        if (std::isnan(range.end) ? !std::isnan(last) : last != range.end) return false;
        ++index;
    }
    return _ZNK7WebCore10TimeRanges5startEj(ranges, index).hasException();
}

void TestRangesAddedOutOfOrder() {
    const double notANumber = std::numeric_limits<double>::quiet_NaN();
    Require(AddGives({}, 5.0, 3.0, {{5.0, 3.0}}));
    Require(AddGives({}, notANumber, 1.0, {{notANumber, 1.0}}));
    Require(AddGives({}, notANumber, notANumber, {{notANumber, notANumber}}));
    Require(AddGives({}, 1.0, notANumber, {{1.0, notANumber}}));
    Require(AddGives({}, 3.0, 5.0, {{3.0, 5.0}}));

    Require(AddGives({{0.0, 1.0}}, 5.0, 3.0, {{0.0, 1.0}, {5.0, 3.0}}));
    Require(AddGives({{0.0, 1.0}}, -2.0, -3.0, {{-2.0, -3.0}, {0.0, 1.0}}));
    Require(AddGives({{0.0, 1.0}}, 2.0, 0.5, {{0.0, 1.0}, {2.0, 0.5}}));
    Require(AddGives({{0.0, 1.0}}, 0.5, -1.0, {{0.0, 1.0}}));
    Require(AddGives({{0.0, 1.0}}, 1.0, 0.0, {{0.0, 1.0}}));

    Require(AddGives({{0.0, 1.0}, {10.0, 11.0}}, -2.0, -3.0, {{-2.0, -3.0}, {0.0, 1.0}, {10.0, 11.0}}));
    Require(AddGives({{0.0, 1.0}, {10.0, 11.0}}, 5.0, 4.0, {{0.0, 1.0}, {5.0, 4.0}, {10.0, 11.0}}));
    Require(AddGives({{0.0, 1.0}, {10.0, 11.0}}, 5.0, 0.5, {{0.0, 1.0}, {5.0, 0.5}, {10.0, 11.0}}));
    Require(AddGives({{0.0, 1.0}, {10.0, 11.0}}, 20.0, 15.0, {{0.0, 1.0}, {10.0, 11.0}, {20.0, 15.0}}));
    Require(AddGives({{0.0, 1.0}, {10.0, 11.0}}, 12.0, 10.5, {{0.0, 1.0}, {10.0, 11.0}, {12.0, 10.5}}));
    Require(AddGives({{0.0, 1.0}, {10.0, 11.0}}, 10.5, 0.5, {{0.0, 1.0}, {10.0, 11.0}}));
    Require(AddGives({{0.0, 1.0}, {10.0, 11.0}}, 0.5, -1.0, {{0.0, 1.0}, {10.0, 11.0}}));
    Require(AddGives({{0.0, 1.0}, {10.0, 11.0}}, 11.0, 10.0, {{0.0, 1.0}, {10.0, 11.0}}));
    Require(AddGives({{0.0, 1.0}, {10.0, 11.0}}, 10.0, 1.0, {{0.0, 1.0}, {10.0, 11.0}}));
    Require(AddGives({{0.0, 1.0}, {10.0, 11.0}}, 10.5, 5.0, {{0.0, 1.0}, {10.0, 11.0}}));
    Require(AddGives({{0.0, 1.0}, {10.0, 11.0}}, notANumber, 0.5, {{0.0, 1.0}, {notANumber, 0.5}, {10.0, 11.0}}));
    Require(AddGives({{0.0, 1.0}, {10.0, 11.0}}, notANumber, 20.0, {{0.0, 1.0}, {10.0, 11.0}, {notANumber, 20.0}}));
    Require(AddGives({{0.0, 1.0}, {10.0, 11.0}}, 5.0, notANumber, {{0.0, 1.0}, {5.0, notANumber}}));
    Require(AddGives({{0.0, 1.0}, {10.0, 11.0}}, 5.0, 6.0, {{0.0, 1.0}, {5.0, 6.0}, {10.0, 11.0}}));
    Require(AddGives({{0.0, 1.0}, {10.0, 11.0}}, 0.5, 10.5, {{0.0, 11.0}}));

    WTF::MediaTime five = _ZN3WTF9MediaTime16createWithDoubleEd(5.0);
    WTF::MediaTime three = _ZN3WTF9MediaTime16createWithDoubleEd(3.0);
    WebCore::PlatformTimeRanges constructed;
    _ZN7WebCore18PlatformTimeRangesC1ERKN3WTF9MediaTimeES4_(&constructed, five, three);
    Require(RangesAre(&constructed, {{5.0, 3.0}}));
    _ZN7WebCore18PlatformTimeRangesD1Ev(&constructed);
    WebCore::PlatformTimeRanges constructedBase;
    _ZN7WebCore18PlatformTimeRangesC2ERKN3WTF9MediaTimeES4_(&constructedBase, five, three);
    Require(RangesAre(&constructedBase, {{5.0, 3.0}}));
    _ZN7WebCore18PlatformTimeRangesD2Ev(&constructedBase);

    auto created = _ZN7WebCore10TimeRanges6createEdd(5.0, 3.0);
    Require(TimeRangesAre(created.get(), {{5.0, 3.0}}));
    auto createdFromNan = _ZN7WebCore10TimeRanges6createEdd(notANumber, 1.0);
    Require(TimeRangesAre(createdFromNan.get(), {{notANumber, 1.0}}));
    auto createdInOrder = _ZN7WebCore10TimeRanges6createEdd(3.0, 5.0);
    Require(TimeRangesAre(createdInOrder.get(), {{3.0, 5.0}}));

    WebCore::TimeRanges object;
    _ZN7WebCore10TimeRangesC1Edd(&object, 5.0, 3.0);
    Require(TimeRangesAre(&object, {{5.0, 3.0}}));
    _ZN7WebCore18PlatformTimeRangesD1Ev(&object.m_ranges);
    WebCore::TimeRanges baseObject;
    _ZN7WebCore10TimeRangesC2Edd(&baseObject, 5.0, 3.0);
    Require(TimeRangesAre(&baseObject, {{5.0, 3.0}}));
    _ZN7WebCore18PlatformTimeRangesD1Ev(&baseObject.m_ranges);

    auto added = _ZN7WebCore10TimeRanges6createEv();
    _ZN7WebCore10TimeRanges3addEdd(added.get(), 10.0, 5.0);
    Require(TimeRangesAre(added.get(), {{10.0, 5.0}}));
    _ZN7WebCore10TimeRanges3addEdd(added.get(), 1.0, 4.0);
    Require(TimeRangesAre(added.get(), {{1.0, 4.0}, {10.0, 5.0}}));
    _ZN7WebCore10TimeRanges3addEdd(added.get(), 20.0, notANumber);
    Require(TimeRangesAre(added.get(), {{1.0, 4.0}, {10.0, 5.0}, {20.0, notANumber}}));
    _ZN7WebCore10TimeRanges3addEdd(added.get(), 3.0, 2.0);
    Require(TimeRangesAre(added.get(), {{1.0, 4.0}, {10.0, 5.0}, {20.0, notANumber}}));
}

void TestTimeRanges() {
    WebCore::TimeRanges trObj1;
    _ZN7WebCore10TimeRangesC1Ev(&trObj1);
    Require(_ZNK7WebCore10TimeRanges6lengthEv(&trObj1) == 0);

    WebCore::TimeRanges trObj2;
    _ZN7WebCore10TimeRangesC2Ev(&trObj2);
    Require(_ZNK7WebCore10TimeRanges6lengthEv(&trObj2) == 0);

    WebCore::TimeRanges trObj3;
    _ZN7WebCore10TimeRangesC1Edd(&trObj3, 10.0, 20.0);
    Require(_ZNK7WebCore10TimeRanges6lengthEv(&trObj3) == 1);

    WebCore::TimeRanges trObj4;
    _ZN7WebCore10TimeRangesC2Edd(&trObj4, 10.0, 20.0);
    Require(_ZNK7WebCore10TimeRanges6lengthEv(&trObj4) == 1);

    auto tr = _ZN7WebCore10TimeRanges6createEv();
    Require(_ZNK7WebCore10TimeRanges6lengthEv(tr.get()) == 0);

    _ZN7WebCore10TimeRanges3addEdd(tr.get(), 1.0, 4.0);
    Require(_ZNK7WebCore10TimeRanges6lengthEv(tr.get()) == 1);

    auto start0 = _ZNK7WebCore10TimeRanges5startEj(tr.get(), 0);
    Require(!start0.hasException());
    Require(start0.returnValue() == 1.0);

    auto end0 = _ZNK7WebCore10TimeRanges3endEj(tr.get(), 0);
    Require(!end0.hasException());
    Require(end0.returnValue() == 4.0);

    auto start1 = _ZNK7WebCore10TimeRanges5startEj(tr.get(), 1);
    Require(start1.hasException());

    auto end1 = _ZNK7WebCore10TimeRanges3endEj(tr.get(), 1);
    Require(end1.hasException());

    Require(_ZNK7WebCore10TimeRanges7nearestEd(tr.get(), 0.0) == 1.0);
    Require(_ZNK7WebCore10TimeRanges7nearestEd(tr.get(), 2.0) == 2.0);
    Require(_ZNK7WebCore10TimeRanges7nearestEd(tr.get(), 10.0) == 4.0);

    auto copy = _ZNK7WebCore10TimeRanges4copyEv(tr.get());
    Require(_ZNK7WebCore10TimeRanges6lengthEv(copy.get()) == 1);

    auto tr2 = _ZN7WebCore10TimeRanges6createEdd(3.0, 8.0);
    Require(_ZNK7WebCore10TimeRanges6lengthEv(tr2.get()) == 1);
    _ZN7WebCore10TimeRanges13intersectWithERKS0_(tr.get(), *tr2.get());
    Require(_ZNK7WebCore10TimeRanges6lengthEv(tr.get()) == 1);
    Require(_ZNK7WebCore10TimeRanges5startEj(tr.get(), 0).returnValue() == 3.0);
    Require(_ZNK7WebCore10TimeRanges3endEj(tr.get(), 0).returnValue() == 4.0);
}

void RequireMediaTimeString(const WTF::MediaTime& time, const char* expected) {
    const NKWebKit::WtfAbi::String value = _ZNK3WTF9MediaTime8toStringEv(&time);
    Require(value.impl != nullptr);
    Require((value.impl->hashAndFlags & 4) != 0);
    const std::size_t length = std::strlen(expected);
    Require(value.impl->length == length);
    Require(std::memcmp(value.impl->data, expected, length) == 0);
}

WTF::MediaTime DoubleMediaTime(double value) {
    WTF::MediaTime time(0, WTF::MediaTime::DefaultTimeScale, WTF::MediaTime::Valid | WTF::MediaTime::DoubleValue);
    time.m_timeValueAsDouble = value;
    return time;
}

void TestMediaTimeToString() {
    RequireMediaTimeString(WTF::MediaTime(1, 2, WTF::MediaTime::Valid), "{1/2 = 0.5}");
    RequireMediaTimeString(WTF::MediaTime(-1, 3, WTF::MediaTime::Valid), "{-1/3 = -0.3333333333333333}");
    RequireMediaTimeString(WTF::MediaTime(123456789, 1000, WTF::MediaTime::Valid), "{123456789/1000 = 123456.789}");
    RequireMediaTimeString(WTF::MediaTime(5, 4294967295u, WTF::MediaTime::Valid), "{5/4294967295 = 1.1641532185403987e-9}");
    RequireMediaTimeString(WTF::MediaTime(0, 1, WTF::MediaTime::Valid), "{0/1 = 0}");
    RequireMediaTimeString(WTF::MediaTime(), "{0/0 = NaN, invalid}");
    RequireMediaTimeString(_ZN3WTF9MediaTime11invalidTimeEv(), "{-1/1 = NaN, invalid}");
    RequireMediaTimeString(_ZN3WTF9MediaTime20positiveInfiniteTimeEv(), "{0/1 = Infinity}");
    RequireMediaTimeString(_ZN3WTF9MediaTime20negativeInfiniteTimeEv(), "{-1/1 = -Infinity}");
    RequireMediaTimeString(_ZN3WTF9MediaTime14indefiniteTimeEv(), "{0/1 = NaN}");
    RequireMediaTimeString(DoubleMediaTime(1.5), "{1.5}");
    RequireMediaTimeString(DoubleMediaTime(-0.0), "{0}");
    RequireMediaTimeString(DoubleMediaTime(1e20), "{100000000000000000000}");
    RequireMediaTimeString(DoubleMediaTime(1e21), "{1e+21}");
    RequireMediaTimeString(DoubleMediaTime(-2.5e22), "{-2.5e+22}");
    RequireMediaTimeString(DoubleMediaTime(0.000001), "{0.000001}");
    RequireMediaTimeString(DoubleMediaTime(1.5e-7), "{1.5e-7}");
    RequireMediaTimeString(DoubleMediaTime(5e-324), "{5e-324}");
}

std::uintptr_t g_hostWriteAddr = 0;
std::size_t g_hostWriteBytes = 0;
std::size_t g_hostWriteHits = 0;

void HostWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (address == g_hostWriteAddr && bytes == g_hostWriteBytes) ++g_hostWriteHits;
    errno = EIO;
}

class MappedPage {
public:
    MappedPage() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        bytes = info.dwPageSize;
        data = VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(data != nullptr);
#else
        const long pageSize = sysconf(_SC_PAGESIZE);
        Require(pageSize > 0);
        bytes = static_cast<std::size_t>(pageSize);
        data = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(data != MAP_FAILED);
#endif
    }
    ~MappedPage() {
#ifdef _WIN32
        VirtualFree(data, 0, MEM_RELEASE);
#else
        munmap(data, bytes);
#endif
    }
    void ProtectReadOnly() {
#ifdef _WIN32
        DWORD previous{};
        Require(VirtualProtect(data, bytes, PAGE_READONLY, &previous) != 0);
#else
        Require(mprotect(data, bytes, PROT_READ) == 0);
#endif
    }
    void ProtectReadWrite() {
#ifdef _WIN32
        DWORD previous{};
        Require(VirtualProtect(data, bytes, PAGE_READWRITE, &previous) != 0);
#else
        Require(mprotect(data, bytes, PROT_READ | PROT_WRITE) == 0);
#endif
    }
    void* Data() const { return data; }
    std::size_t Size() const { return bytes; }

private:
    void* data = nullptr;
    std::size_t bytes = 0;
};

void TestPlatformTimeRangesHostWriteGuards() {
    const WTF::MediaTime zero = _ZN3WTF9MediaTime16createWithDoubleEd(0.0);
    const WTF::MediaTime five = _ZN3WTF9MediaTime16createWithDoubleEd(5.0);
    const WTF::MediaTime ten = _ZN3WTF9MediaTime16createWithDoubleEd(10.0);
    const WTF::MediaTime fifteen = _ZN3WTF9MediaTime16createWithDoubleEd(15.0);

    {
        MappedPage destPage;
        MappedPage bufPage;
        auto* dest = static_cast<WebCore::PlatformTimeRanges*>(destPage.Data());
        auto* buf = static_cast<WebCore::PlatformTimeRanges::Range*>(bufPage.Data());
        dest->m_ranges.m_buffer = buf;
        dest->m_ranges.m_capacity = 4;
        dest->m_ranges.m_size = 0;
        destPage.ProtectReadOnly();

        g_hostWriteAddr = reinterpret_cast<std::uintptr_t>(dest);
        g_hostWriteBytes = sizeof(WebCore::PlatformTimeRanges::VectorRange);
        g_hostWriteHits = 0;
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&HostWriteHook);
        errno = EINVAL;
        bool rejected = false;
        try {
            _ZN7WebCore18PlatformTimeRanges3addERKN3WTF9MediaTimeES4_(dest, zero, five);
        } catch (const std::exception&) {
            rejected = true;
        }
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
        Require(rejected && errno == EINVAL && g_hostWriteHits == 1);
    }

    {
        MappedPage destPage;
        MappedPage bufPage;
        auto* dest = static_cast<WebCore::PlatformTimeRanges*>(destPage.Data());
        auto* buf = static_cast<WebCore::PlatformTimeRanges::Range*>(bufPage.Data());
        dest->m_ranges.m_buffer = buf;
        dest->m_ranges.m_capacity = 4;
        dest->m_ranges.m_size = 0;
        bufPage.ProtectReadOnly();

        g_hostWriteAddr = reinterpret_cast<std::uintptr_t>(buf);
        g_hostWriteBytes = sizeof(WebCore::PlatformTimeRanges::Range);
        g_hostWriteHits = 0;
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&HostWriteHook);
        errno = EINVAL;
        bool rejected = false;
        try {
            _ZN7WebCore18PlatformTimeRanges3addERKN3WTF9MediaTimeES4_(dest, zero, five);
        } catch (const std::exception&) {
            rejected = true;
        }
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
        Require(rejected && errno == EINVAL && g_hostWriteHits == 1);
    }

    {
        MappedPage destPage;
        MappedPage bufPage;
        auto* dest = static_cast<WebCore::PlatformTimeRanges*>(destPage.Data());
        auto* buf = static_cast<WebCore::PlatformTimeRanges::Range*>(bufPage.Data());
        dest->m_ranges.m_buffer = buf;
        dest->m_ranges.m_capacity = 4;
        dest->m_ranges.m_size = 0;

        g_hostWriteAddr = reinterpret_cast<std::uintptr_t>(buf);
        g_hostWriteBytes = sizeof(WebCore::PlatformTimeRanges::Range);
        g_hostWriteHits = 0;
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&HostWriteHook);
        errno = EINVAL;
        _ZN7WebCore18PlatformTimeRanges3addERKN3WTF9MediaTimeES4_(dest, zero, five);
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
        Require(errno == EINVAL && g_hostWriteHits == 2);
        Require(_ZNK7WebCore18PlatformTimeRanges6lengthEv(dest) == 1);
        const WTF::MediaTime end0 = _ZNK7WebCore18PlatformTimeRanges3endEj(dest, 0);
        Require(_ZNK3WTF9MediaTime8toDoubleEv(&end0) == 5.0);

#ifndef _WIN32
        if (GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix()) {
            GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(destPage.Data(), destPage.Size());
            GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(bufPage.Data(), bufPage.Size());
            if (GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(reinterpret_cast<std::uintptr_t>(destPage.Data()), destPage.Size()) &&
                GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(reinterpret_cast<std::uintptr_t>(bufPage.Data()), bufPage.Size())) {
                const auto ignore = [](void*, std::uintptr_t, std::uintptr_t) {};
                GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(destPage.Data()), destPage.Size(), ignore, nullptr);
                GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(destPage.Data()), destPage.Size(), ignore, nullptr);
                GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(bufPage.Data()), bufPage.Size(), ignore, nullptr);
                GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(bufPage.Data()), bufPage.Size(), ignore, nullptr);
                errno = EINVAL;
                _ZN7WebCore18PlatformTimeRanges3addERKN3WTF9MediaTimeES4_(dest, ten, fifteen);
                Require(errno == EINVAL);
                Require(_ZNK7WebCore18PlatformTimeRanges6lengthEv(dest) == 2);
                const WTF::MediaTime end1 = _ZNK7WebCore18PlatformTimeRanges3endEj(dest, 1);
                Require(_ZNK3WTF9MediaTime8toDoubleEv(&end1) == 15.0);
            }
            GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(bufPage.Data(), bufPage.Size());
            GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(destPage.Data(), destPage.Size());
        }
#endif
    }

    {
        MappedPage selfPage;
        MappedPage sourcePage;
        auto* self = static_cast<WebCore::PlatformTimeRanges*>(selfPage.Data());
        auto* source = static_cast<WebCore::PlatformTimeRanges::VectorRange*>(sourcePage.Data());
        source->m_buffer = nullptr;
        source->m_capacity = 0;
        source->m_size = 0;
        sourcePage.ProtectReadOnly();

        g_hostWriteAddr = reinterpret_cast<std::uintptr_t>(source);
        g_hostWriteBytes = sizeof(WebCore::PlatformTimeRanges::VectorRange);
        g_hostWriteHits = 0;
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&HostWriteHook);
        errno = EINVAL;
        bool rejected = false;
        try {
            _ZN7WebCore18PlatformTimeRangesC1EON3WTF6VectorINS0_5RangeELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEE(self, source);
        } catch (const std::exception&) {
            rejected = true;
        }
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
        Require(rejected && errno == EINVAL && g_hostWriteHits == 1);

        sourcePage.ProtectReadWrite();
        source->m_buffer = nullptr;
        source->m_capacity = 3;
        source->m_size = 0;
        g_hostWriteAddr = reinterpret_cast<std::uintptr_t>(source);
        g_hostWriteBytes = sizeof(WebCore::PlatformTimeRanges::VectorRange);
        g_hostWriteHits = 0;
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&HostWriteHook);
        errno = EINVAL;
        _ZN7WebCore18PlatformTimeRangesC1EON3WTF6VectorINS0_5RangeELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEE(self, source);
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
        Require(errno == EINVAL && g_hostWriteHits == 2);
        Require(self->m_ranges.m_capacity == 3 && source->m_capacity == 0);

#ifndef _WIN32
        if (GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix()) {
            source->m_buffer = nullptr;
            source->m_capacity = 5;
            source->m_size = 0;
            GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(selfPage.Data(), selfPage.Size());
            GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(sourcePage.Data(), sourcePage.Size());
            if (GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(reinterpret_cast<std::uintptr_t>(selfPage.Data()), selfPage.Size()) &&
                GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(reinterpret_cast<std::uintptr_t>(sourcePage.Data()), sourcePage.Size())) {
                const auto ignore = [](void*, std::uintptr_t, std::uintptr_t) {};
                GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(selfPage.Data()), selfPage.Size(), ignore, nullptr);
                GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(selfPage.Data()), selfPage.Size(), ignore, nullptr);
                GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(sourcePage.Data()), sourcePage.Size(), ignore, nullptr);
                GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(sourcePage.Data()), sourcePage.Size(), ignore, nullptr);
                errno = EINVAL;
                _ZN7WebCore18PlatformTimeRangesC1EON3WTF6VectorINS0_5RangeELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEE(self, source);
                Require(errno == EINVAL);
                Require(self->m_ranges.m_capacity == 5 && source->m_capacity == 0);
            }
            GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(sourcePage.Data(), sourcePage.Size());
            GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(selfPage.Data(), selfPage.Size());
        }
#endif
    }
}

} // namespace

int main(int argc, char** argv) {
    if (argc == 2) {
        void* storage = std::malloc(64);
        Require(storage != nullptr);
        bool matches = false;
        if (std::strcmp(argv[1], "media-time-tag-register") == 0) {
            matches = CallMediaTimeTaggedPlacement(storage);
        } else if (std::strcmp(argv[1], "time-ranges-tag-register") == 0) {
            matches = CallPlatformTimeRangesTaggedPlacement(storage);
        } else {
            std::fprintf(stderr, "unknown MediaTime ABI case: %s\n", argv[1]);
            std::free(storage);
            return 2;
        }
        std::free(storage);
        if (!matches) {
            std::fprintf(stderr, "tagged placement register ABI mismatch: %s\n", argv[1]);
            return 1;
        }
        return 0;
    }
    if (argc != 1) return 2;
    void* mediaTimeStorage = std::malloc(64);
    Require(mediaTimeStorage != nullptr);
    bool mediaTimeMatches = CallMediaTimeTaggedPlacement(mediaTimeStorage);
    std::free(mediaTimeStorage);
    void* rangesStorage = std::malloc(64);
    Require(rangesStorage != nullptr);
    bool rangesMatch = CallPlatformTimeRangesTaggedPlacement(rangesStorage);
    std::free(rangesStorage);
    if (!mediaTimeMatches) std::fprintf(stderr, "tagged placement register ABI mismatch: media-time-tag-register\n");
    if (!rangesMatch) std::fprintf(stderr, "tagged placement register ABI mismatch: time-ranges-tag-register\n");
    if (!mediaTimeMatches || !rangesMatch) return 1;
    TestMediaTimeGuestReturnShape();
    TestMediaTimeBasics();
    TestMediaTimeCreationAndConversions();
    TestMediaTimeArithmeticAndComparison();
    TestMediaTimeOverflow();
    TestMediaTimeMemory();
    TestRangesAddedOutOfOrder();
    TestPlatformTimeRanges();
    TestTimeRanges();
    TestMediaTimeToString();
    TestPlatformTimeRangesHostWriteGuards();
    std::printf("MediaTime and TimeRanges tests passed successfully!\n");
    return 0;
}
