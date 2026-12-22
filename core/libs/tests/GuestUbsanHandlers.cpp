#include "prx/libSceAddressSanitizer/include/Api.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <stdexcept>
#include <string>
#include <sys/mman.h>
#include <sys/wait.h>
#include <dlfcn.h>
#include <typeinfo>
#include <unistd.h>

struct VptrBase {
    virtual ~VptrBase() = default;
    int base = 0;
};

struct VptrDerived : VptrBase {};

struct VptrOther {
    virtual ~VptrOther() = default;
    long other = 0;
};

struct VptrMulti : VptrOther, VptrBase {};

struct VptrUnrelated {
    virtual ~VptrUnrelated() = default;
};

struct VptrLeft : virtual VptrBase {};

struct VptrRight : virtual VptrBase {};

struct VptrDiamond : VptrLeft, VptrRight {};

namespace {

void Require(bool value, const char* what) {
    if (value) return;
    std::fprintf(stdout, "failed: %s\n", what);
    std::fflush(stdout);
    std::abort();
}

struct Outcome {
    std::string output;
    int status = 0;
};

Outcome Run(const std::function<void()>& body) {
    int channel[2] = {-1, -1};
    Require(::pipe(channel) == 0, "pipe");
    std::fflush(nullptr);
    const pid_t child = ::fork();
    Require(child >= 0, "fork");
    if (child == 0) {
        ::close(channel[0]);
        if (::dup2(channel[1], 2) != 2) ::_exit(70);
        ::close(channel[1]);
        body();
        std::fflush(nullptr);
        ::_exit(0);
    }
    ::close(channel[1]);
    Outcome outcome;
    char buffer[512];
    for (ssize_t count; (count = ::read(channel[0], buffer, sizeof(buffer))) > 0;) outcome.output.append(buffer, static_cast<std::size_t>(count));
    ::close(channel[0]);
    Require(::waitpid(child, &outcome.status, 0) == child, "waitpid");
    return outcome;
}

bool ExitedWith(const Outcome& outcome, int code) {
    return WIFEXITED(outcome.status) && WEXITSTATUS(outcome.status) == code;
}

void Expect(const Outcome& outcome, int code, const std::string& output, const char* what) {
    if (ExitedWith(outcome, code) && outcome.output == output) return;
    std::fprintf(stdout, "%s: status %d, output:\n%s---\nexpected:\n%s---\n", what, outcome.status, outcome.output.c_str(), output.c_str());
    std::fflush(stdout);
    std::abort();
}

struct Location {
    const char* file;
    std::uint32_t line;
    std::uint32_t column;
};

template <std::size_t N>
struct Type {
    std::uint16_t kind;
    std::uint16_t info;
    char name[N];
};

template <std::size_t N>
constexpr Type<N> Integer(unsigned log2Bits, bool isSigned, const char (&name)[N]) {
    Type<N> type{0, static_cast<std::uint16_t>((log2Bits << 1) | (isSigned ? 1 : 0)), {}};
    for (std::size_t i = 0; i < N; ++i) type.name[i] = name[i];
    return type;
}

template <std::size_t N>
constexpr Type<N> Float(unsigned bits, const char (&name)[N]) {
    Type<N> type{1, static_cast<std::uint16_t>(bits), {}};
    for (std::size_t i = 0; i < N; ++i) type.name[i] = name[i];
    return type;
}

struct OverflowData {
    Location loc;
    const void* type;
};

struct TwoTypeData {
    Location loc;
    const void* first;
    const void* second;
};

struct TypeMismatchData {
    Location loc;
    const void* type;
    unsigned char logAlignment;
    unsigned char kind;
};

struct AlignmentAssumptionData {
    Location loc;
    Location assumption;
    const void* type;
};

struct ImplicitConversionData {
    Location loc;
    const void* from;
    const void* to;
    unsigned char kind;
};

struct InvalidBuiltinData {
    Location loc;
    unsigned char kind;
};

struct NonNullArgData {
    Location loc;
    Location attribute;
    int index;
};

struct DynamicTypeCacheMissData {
    Location loc;
    const void* type;
    const void* typeInfo;
    unsigned char kind;
};

struct FunctionTypeMismatchData {
    Location loc;
    const void* type;
};

struct OldTypeMismatchData {
    Location loc;
    const void* type;
    std::uintptr_t alignment;
    unsigned char kind;
};

struct OldNonNullReturnData {
    Location loc;
    Location attribute;
};

struct FloatCastV1 {
    const void* from;
    const void* to;
};

static_assert(sizeof(Location) == 16);
static_assert(offsetof(TypeMismatchData, logAlignment) == 24 && offsetof(TypeMismatchData, kind) == 25);
static_assert(offsetof(AlignmentAssumptionData, type) == 32);
static_assert(offsetof(ImplicitConversionData, kind) == 32);
static_assert(offsetof(InvalidBuiltinData, kind) == 16);
static_assert(offsetof(NonNullArgData, index) == 32);
static_assert(offsetof(DynamicTypeCacheMissData, kind) == 32);
static_assert(offsetof(FunctionTypeMismatchData, type) == 16);
static_assert(offsetof(OldTypeMismatchData, alignment) == 24 && offsetof(OldTypeMismatchData, kind) == 32);
static_assert(offsetof(OldNonNullReturnData, attribute) == 16 && sizeof(OldNonNullReturnData) == 32);

constexpr auto Int = Integer(5, true, "'int'");
constexpr auto UInt = Integer(5, false, "'unsigned int'");
constexpr auto ULong = Integer(6, false, "'unsigned long'");
constexpr auto Long = Integer(6, true, "'long'");
constexpr auto Int128 = Integer(7, true, "'__int128'");
constexpr auto UChar = Integer(3, false, "'unsigned char'");
constexpr auto Bool = Integer(3, false, "'bool'");
constexpr auto Double = Float(64, "'double'");
constexpr auto FloatT = Float(32, "'float'");
constexpr auto LongDouble = Float(80, "'long double'");
constexpr auto IntArray = Type<9>{0xffff, 0, "'int[4]'"};

std::string Summary(const char* where) {
    return std::string("SUMMARY: UndefinedBehaviorSanitizer: undefined-behavior ") + where + " in \n";
}

std::uintptr_t Bits(std::int64_t value) {
    return static_cast<std::uintptr_t>(value);
}

void IntegerOverflows() {
    OverflowData add{{"t.c", 3, 5}, &Int};
    Expect(Run([&] {
               __ubsan_handle_add_overflow(&add, 0x7fffffff, 1);
               __ubsan_handle_add_overflow(&add, 0x7fffffff, 1);
           }),
           0,
           "t.c:3:5: runtime error: signed integer overflow: 2147483647 + 1 cannot be represented in type 'int'\n" + Summary("t.c:3:5"),
           "add reported once");

    OverflowData sub{{"t.c", 4, 0}, &UInt};
    Expect(Run([&] { __ubsan_handle_sub_overflow(&sub, 0, 1); }), 0,
           "t.c:4: runtime error: unsigned integer overflow: 0 - 1 cannot be represented in type 'unsigned int'\n" + Summary("t.c:4"),
           "sub without column");

    std::uint64_t big = 0xffffffffffffffffull;
    OverflowData mul{{"t.c", 5, 7}, &ULong};
    Expect(Run([&] { __ubsan_handle_mul_overflow(&mul, big, 2); }), 0,
           "t.c:5:7: runtime error: unsigned integer overflow: 18446744073709551615 * 2 cannot be represented in type 'unsigned long'\n" +
               Summary("t.c:5:7"),
           "mul 64-bit inline");

    __int128 wide = static_cast<__int128>(1) << 100;
    __int128 one = 1;
    OverflowData add128{{"w.c", 1, 1}, &Int128};
    Expect(Run([&] {
               __ubsan_handle_add_overflow(&add128, reinterpret_cast<std::uintptr_t>(&wide), reinterpret_cast<std::uintptr_t>(&one));
           }),
           0,
           "w.c:1:1: runtime error: signed integer overflow: 0x00000010000000000000000000000000 + 1 cannot be represented in type '__int128'\n" +
               Summary("w.c:1:1"),
           "128-bit values by pointer");

    OverflowData negate{{"n.c", 2, 3}, &Int};
    Expect(Run([&] { __ubsan_handle_negate_overflow(&negate, 0x80000000u); }), 0,
           "n.c:2:3: runtime error: negation of -2147483648 cannot be represented in type 'int'; cast to an unsigned type to negate this value to "
           "itself\n" + Summary("n.c:2:3"),
           "negate signed");

    OverflowData negateUnsigned{{"n.c", 3, 3}, &UInt};
    Expect(Run([&] { __ubsan_handle_negate_overflow(&negateUnsigned, 5); }), 0,
           "n.c:3:3: runtime error: negation of 5 cannot be represented in type 'unsigned int'\n" + Summary("n.c:3:3"),
           "negate unsigned");

    OverflowData divide{{"d.c", 1, 2}, &Long};
    Expect(Run([&] { __ubsan_handle_divrem_overflow(&divide, Bits(INT64_MIN), Bits(-1)); }), 0,
           "d.c:1:2: runtime error: division of -9223372036854775808 by -1 cannot be represented in type 'long'\n" + Summary("d.c:1:2"),
           "divide by -1");

    OverflowData zero{{"d.c", 2, 2}, &Int};
    Expect(Run([&] { __ubsan_handle_divrem_overflow(&zero, 7, 0); }), 0,
           "d.c:2:2: runtime error: division by zero\n" + Summary("d.c:2:2"), "divide by zero");

    OverflowData abortAdd{{"a.c", 9, 9}, &Int};
    Expect(Run([&] {
               __ubsan_handle_add_overflow_abort(&abortAdd, 1, 2);
               std::fputs("returned\n", stderr);
           }),
           1, "a.c:9:9: runtime error: signed integer overflow: 1 + 2 cannot be represented in type 'int'\n" + Summary("a.c:9:9"),
           "abort variant exits 1");

    OverflowData abortTwice{{"a.c", 10, 1}, &Int};
    Expect(Run([&] {
               __ubsan_handle_add_overflow(&abortTwice, 1, 2);
               __ubsan_handle_add_overflow_abort(&abortTwice, 3, 4);
           }),
           1,
           "a.c:10:1: runtime error: signed integer overflow: 1 + 2 cannot be represented in type 'int'\n" + Summary("a.c:10:1") +
               "a.c:10:4294967295: runtime error: signed integer overflow: 3 + 4 cannot be represented in type 'int'\n" +
               Summary("a.c:10:4294967295"),
           "abort variant reports a disabled location");
}

void Shifts() {
    TwoTypeData shift{{"s.c", 1, 1}, &Int, &Int};
    Expect(Run([&] { __ubsan_handle_shift_out_of_bounds(&shift, 1, Bits(-2)); }), 0,
           "s.c:1:1: runtime error: shift exponent -2 is negative\n" + Summary("s.c:1:1"), "negative exponent");
    TwoTypeData large{{"s.c", 2, 1}, &Int, &ULong};
    Expect(Run([&] { __ubsan_handle_shift_out_of_bounds(&large, 1, 40); }), 0,
           "s.c:2:1: runtime error: shift exponent 40 is too large for 32-bit type 'int'\n" + Summary("s.c:2:1"), "exponent too large");
    TwoTypeData negative{{"s.c", 3, 1}, &Int, &Int};
    Expect(Run([&] { __ubsan_handle_shift_out_of_bounds(&negative, 0xffffffffu, 1); }), 0,
           "s.c:3:1: runtime error: left shift of negative value -1\n" + Summary("s.c:3:1"), "negative base");
    TwoTypeData base{{"s.c", 4, 1}, &Int, &Int};
    Expect(Run([&] { __ubsan_handle_shift_out_of_bounds(&base, 0x40000000, 2); }), 0,
           "s.c:4:1: runtime error: left shift of 1073741824 by 2 places cannot be represented in type 'int'\n" + Summary("s.c:4:1"),
           "base overflow");
}

void Bounds() {
    TwoTypeData index{{"b.c", 6, 10}, &IntArray, &Long};
    Expect(Run([&] { __ubsan_handle_out_of_bounds(&index, 5); }), 0,
           "b.c:6:10: runtime error: index 5 out of bounds for type 'int[4]'\n" + Summary("b.c:6:10"), "out of bounds");

    OverflowData vla{{"v.c", 2, 9}, &Int};
    Expect(Run([&] { __ubsan_handle_vla_bound_not_positive(&vla, 0xfffffffdu); }), 0,
           "v.c:2:9: runtime error: variable length array bound evaluates to non-positive value -3\n" + Summary("v.c:2:9"), "vla bound");

    Location unreachable{"u.c", 7, 1};
    Expect(Run([&] { __ubsan_handle_builtin_unreachable(&unreachable); }), 1,
           "u.c:7:1: runtime error: execution reached an unreachable program point\n" + Summary("u.c:7:1"), "unreachable");
    Location missing{"u.c", 9, 1};
    Expect(Run([&] { __ubsan_handle_missing_return(&missing); }), 1,
           "u.c:9:1: runtime error: execution reached the end of a value-returning function without returning a value\n" + Summary("u.c:9:1"),
           "missing return");
}

void Floats() {
    double huge = 1e20;
    std::uint64_t hugeBits;
    std::memcpy(&hugeBits, &huge, sizeof(hugeBits));
    TwoTypeData cast{{"f.c", 1, 5}, &Double, &Int};
    Expect(Run([&] { __ubsan_handle_float_cast_overflow(&cast, hugeBits); }), 0,
           "f.c:1:5: runtime error: 1e+20 is outside the range of representable values of type 'int'\n" + Summary("f.c:1:5"),
           "float cast v2");

    float negative = -3.5f;
    std::uint32_t negativeBits;
    std::memcpy(&negativeBits, &negative, sizeof(negativeBits));
    FloatCastV1 old{&FloatT, &UInt};
    const Outcome v1 = Run([&] { __ubsan_handle_float_cast_overflow(&old, negativeBits); });
    Require(ExitedWith(v1, 0), "float cast v1 status");
    const bool unknownModule = v1.output.rfind("0x", 0) == 0;
    Require(unknownModule || v1.output.rfind("(", 0) == 0, "float cast v1 caller is a module location or an address");
    Require(v1.output.find(": runtime error: -3.5 is outside the range of representable values of type 'unsigned int'\n"
                           "SUMMARY: UndefinedBehaviorSanitizer: undefined-behavior (") != std::string::npos,
            "float cast v1 text and symbolized summary");
    Require(!unknownModule || v1.output.find("undefined-behavior (<unknown module>) ") != std::string::npos,
            "an unresolved caller summarizes as an unknown module");
    if (!unknownModule) {
        const std::string module = v1.output.substr(0, v1.output.find(':'));
        Require(v1.output.find("undefined-behavior " + module + " ") != std::string::npos, "the summary repeats the caller module location");
    }

    unsigned char extended[16] = {0, 0, 0, 0, 0, 0, 0, 0xc0, 0xff, 0x3f};
    TwoTypeData longCast{{"f.c", 2, 5}, &LongDouble, &Int};
    Expect(Run([&] { __ubsan_handle_float_cast_overflow(&longCast, reinterpret_cast<std::uintptr_t>(extended)); }), 0,
           "f.c:2:5: runtime error: 1.5 is outside the range of representable values of type 'int'\n" + Summary("f.c:2:5"),
           "80-bit long double by pointer");

    unsigned char beyondDouble[16] = {0, 0, 0, 0, 0, 0, 0, 0x80, 0x7f, 0x7e};
    Expect(Run([&] { __ubsan_handle_float_cast_overflow(&longCast, reinterpret_cast<std::uintptr_t>(beyondDouble)); }), 0,
           "f.c:2:5: runtime error: 3.01947e+4816 is outside the range of representable values of type 'int'\n" + Summary("f.c:2:5"),
           "80-bit long double beyond the double range");
}

void Values() {
    OverflowData invalid{{"l.c", 1, 2}, &Bool};
    Expect(Run([&] { __ubsan_handle_load_invalid_value(&invalid, 2); }), 0,
           "l.c:1:2: runtime error: load of value 2, which is not a valid value for type 'bool'\n" + Summary("l.c:1:2"), "invalid bool");

    ImplicitConversionData conversion{{"i.c", 3, 4}, &Int, &UChar, 1};
    Expect(Run([&] { __ubsan_handle_implicit_conversion(&conversion, 300, 44); }), 0,
           "i.c:3:4: runtime error: implicit conversion from type 'int' of value 300 (32-bit, signed) to type 'unsigned char' changed the "
           "value to 44 (8-bit, unsigned)\n" + Summary("i.c:3:4"),
           "implicit conversion");

    InvalidBuiltinData ctz{{"z.c", 1, 1}, 0};
    InvalidBuiltinData clz{{"z.c", 2, 1}, 1};
    Expect(Run([&] {
               __ubsan_handle_invalid_builtin(&ctz);
               __ubsan_handle_invalid_builtin(&ctz);
               __ubsan_handle_invalid_builtin(&clz);
           }),
           0,
           "z.c:1:1: runtime error: passing zero to ctz(), which is not a valid argument\n" + Summary("z.c:1:1") +
               "z.c:1:4294967295: runtime error: passing zero to ctz(), which is not a valid argument\n" + Summary("z.c:1:4294967295") +
               "z.c:2:1: runtime error: passing zero to clz(), which is not a valid argument\n" + Summary("z.c:2:1"),
           "invalid builtin is never deduplicated");
}

void Nullability() {
    Location attribute{"h.h", 1, 2};
    Location site{"r.c", 5, 3};
    Expect(Run([&] { __ubsan_handle_nonnull_return_v1(&attribute, &site); }), 0,
           "r.c:5:3: runtime error: null pointer returned from function declared to never return null\n"
           "h.h:1:2: note: returns_nonnull attribute specified here\n" + Summary("r.c:5:3"),
           "nonnull return");
    Location noAttribute{nullptr, 0, 0};
    Location site2{"r.c", 6, 3};
    Expect(Run([&] { __ubsan_handle_nullability_return_v1(&noAttribute, &site2); }), 0,
           "r.c:6:3: runtime error: null pointer returned from function declared to never return null\n" + Summary("r.c:6:3"),
           "nullability return without attribute");

    NonNullArgData argument{{"g.c", 8, 1}, {"g.h", 2, 3}, 2};
    Expect(Run([&] { __ubsan_handle_nonnull_arg(&argument); }), 0,
           "g.c:8:1: runtime error: null pointer passed as argument 2, which is declared to never be null\n"
           "g.h:2:3: note: nonnull attribute specified here\n" + Summary("g.c:8:1"),
           "nonnull arg");
    NonNullArgData nullability{{"g.c", 9, 1}, {"g.h", 3, 3}, 1};
    Expect(Run([&] { __ubsan_handle_nullability_arg(&nullability); }), 0,
           "g.c:9:1: runtime error: null pointer passed as argument 1, which is declared to never be null\n"
           "g.h:3:3: note: _Nonnull type annotation specified here\n" + Summary("g.c:9:1"),
           "nullability arg");
}

void Pointers() {
    Location zero{"p.c", 1, 1};
    Expect(Run([&] { __ubsan_handle_pointer_overflow(&zero, 0, 0); }), 0,
           "p.c:1:1: runtime error: applying zero offset to null pointer\n" + Summary("p.c:1:1"), "zero offset");
    Location nonZero{"p.c", 2, 1};
    Expect(Run([&] { __ubsan_handle_pointer_overflow(&nonZero, 0, 16); }), 0,
           "p.c:2:1: runtime error: applying non-zero offset 16 to null pointer\n" + Summary("p.c:2:1"), "offset on null");
    Location toNull{"p.c", 3, 1};
    Expect(Run([&] { __ubsan_handle_pointer_overflow(&toNull, 0x10, 0); }), 0,
           "p.c:3:1: runtime error: applying non-zero offset to non-null pointer 0x000000000010 produced null pointer\n" + Summary("p.c:3:1"),
           "result null");
    Location wrap{"p.c", 4, 1};
    Expect(Run([&] { __ubsan_handle_pointer_overflow(&wrap, 0x7ffffffffff0, 0x10); }), 0,
           "p.c:4:1: runtime error: addition of unsigned offset to 0x7ffffffffff0 overflowed to 0x000000000010\n" + Summary("p.c:4:1"),
           "addition wrap");
    Location sign{"p.c", 5, 1};
    Expect(Run([&] { __ubsan_handle_pointer_overflow(&sign, 0x10, 0xfffffffffffffff0ull); }), 0,
           "p.c:5:1: runtime error: pointer index expression with base 0x000000000010 overflowed to 0xfffffffffffffff0\n" + Summary("p.c:5:1"),
           "sign change");

    TypeMismatchData null{{"m.c", 1, 1}, &Int, 2, 0};
    Expect(Run([&] { __ubsan_handle_type_mismatch_v1(&null, 0); }), 0,
           "m.c:1:1: runtime error: load of null pointer of type 'int'\n" + Summary("m.c:1:1"), "null load");
    TypeMismatchData misaligned{{"m.c", 2, 1}, &Long, 3, 1};
    Expect(Run([&] { __ubsan_handle_type_mismatch_v1(&misaligned, 0x1004); }), 0,
           "m.c:2:1: runtime error: store to misaligned address 0x000000001004 for type 'long', which requires 8 byte alignment\n"
           "0x000000001004: note: pointer points here\n" + Summary("m.c:2:1"),
           "misaligned store");
    TypeMismatchData small{{"m.c", 3, 1}, &Int, 0, 4};
    Expect(Run([&] { __ubsan_handle_type_mismatch_v1(&small, 0x2000); }), 0,
           "m.c:3:1: runtime error: member call on address 0x000000002000 with insufficient space for an object of type 'int'\n"
           "0x000000002000: note: pointer points here\n" + Summary("m.c:3:1"),
           "insufficient space");

    AlignmentAssumptionData assume{{"q.c", 1, 1}, {"q.c", 0, 0}, &Int};
    Expect(Run([&] { __ubsan_handle_alignment_assumption(&assume, 0x1004, 16, 0); }), 0,
           "q.c:1:1: runtime error: assumption of 16 byte alignment for pointer of type 'int' failed\n"
           "q.c: note: alignment assumption was specified here\n"
           "0x000000001004: note: address is 4 aligned, misalignment offset is 4 bytes\n" + Summary("q.c:1:1"),
           "alignment assumption");
    AlignmentAssumptionData offset{{"q.c", 2, 1}, {nullptr, 0, 0}, &Int};
    Expect(Run([&] { __ubsan_handle_alignment_assumption(&offset, 0x1006, 8, 2); }), 0,
           "q.c:2:1: runtime error: assumption of 8 byte alignment (with offset of 2 byte) for pointer of type 'int' failed\n"
           "0x000000001004: note: offset address is 4 aligned, misalignment offset is 4 bytes\n" + Summary("q.c:2:1"),
           "alignment assumption with offset");
}

void UnknownLocation() {
    OverflowData unknown{{nullptr, 0, 0}, &Int};
    Expect(Run([&] { __ubsan_handle_add_overflow(&unknown, 1, 1); }), 0,
           "<unknown>: runtime error: signed integer overflow: 1 + 1 cannot be represented in type 'int'\n"
           "SUMMARY: UndefinedBehaviorSanitizer: undefined-behavior\n",
           "unknown location");
}

void Faults() {
    ImplicitConversionData floating{{"x.c", 1, 1}, &Double, &Int, 1};
    Expect(Run([&] {
               try {
                   __ubsan_handle_implicit_conversion(&floating, 0, 0);
               } catch (const std::invalid_argument&) {
                   std::fputs("threw\n", stderr);
               }
           }),
           0, "threw\n", "a failed report prints nothing");
    OverflowData nullType{{"x.c", 2, 1}, nullptr};
    Expect(Run([&] {
               try {
                   __ubsan_handle_add_overflow(&nullType, 1, 1);
               } catch (const std::invalid_argument&) {
                   std::fputs("threw\n", stderr);
               }
           }),
           0, "threw\n", "unreadable type descriptor");
    void* page = ::mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(page != MAP_FAILED, "mmap");
    auto* readOnly = static_cast<OverflowData*>(page);
    *readOnly = OverflowData{{"x.c", 3, 1}, &Int};
    Require(::mprotect(page, 4096, PROT_READ) == 0, "mprotect");
    Expect(Run([&] {
               try {
                   __ubsan_handle_add_overflow(readOnly, 0x7fffffff, 1);
               } catch (const std::invalid_argument&) {
                   std::fputs("threw\n", stderr);
               }
           }),
           0, "threw\n", "a read-only source location throws");
    ::munmap(page, 4096);
}

void Unaligned() {
    unsigned char bytes[16] = {};
    __sanitizer_unaligned_store16(bytes + 1, 0x1234);
    __sanitizer_unaligned_store32(bytes + 3, 0x89abcdefu);
    __sanitizer_unaligned_store64(bytes + 7, 0x0102030405060708ull);
    Require(__sanitizer_unaligned_load16(bytes + 1) == 0x1234, "load16");
    Require(__sanitizer_unaligned_load32(bytes + 3) == 0x89abcdefu, "load32");
    Require(__sanitizer_unaligned_load64(bytes + 7) == 0x0102030405060708ull, "load64");
    Require(bytes[1] == 0x34 && bytes[2] == 0x12 && bytes[0] == 0 && bytes[15] == 0, "store bytes");
    Require(std::strcmp(__ubsan_default_options(), "") == 0, "default options");
}

std::string Hex(const void* pointer) {
    char text[32];
    std::snprintf(text, sizeof(text), "0x%012llx", static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(pointer)));
    return text;
}

std::uintptr_t Address(const void* pointer) {
    return reinterpret_cast<std::uintptr_t>(pointer);
}

constexpr Type<11> VptrBaseType{0xffff, 0, "'VptrBase'"};
constexpr Type<16> VptrUnrelatedType{0xffff, 0, "'VptrUnrelated'"};

void DynamicTypes() {
    static const VptrDerived derived;
    static const VptrMulti multi;
    static const VptrUnrelated unrelated;
    static const VptrDiamond diamond;
    const auto* derivedBase = static_cast<const VptrBase*>(&derived);
    const auto* multiBase = static_cast<const VptrBase*>(&multi);
    const auto* diamondBase = static_cast<const VptrBase*>(&diamond);
    Require(Address(multiBase) != Address(&multi), "the second base sits at an offset");

    DynamicTypeCacheMissData match{{"v.c", 1, 1}, &VptrBaseType, &typeid(VptrBase), 11};
    DynamicTypeCacheMissData anyType{{"v.c", 3, 1}, &VptrUnrelatedType, &typeid(VptrUnrelated), 4};
    Expect(Run([&] {
               __ubsan_handle_dynamic_type_cache_miss(&match, Address(derivedBase), 0x10001);
               Require(__ubsan_vptr_type_cache_nid_postfix[0x10001 % 128] == 0x10001, "a matching type fills the cache");
               __ubsan_handle_dynamic_type_cache_miss(&match, Address(multiBase), 0x20002);
               Require(__ubsan_vptr_type_cache_nid_postfix[0x20002 % 128] == 0x20002, "a base at an offset matches");
               __ubsan_handle_dynamic_type_cache_miss(&match, Address(diamondBase), 0x30003);
               Require(__ubsan_vptr_type_cache_nid_postfix[0x30003 % 128] == 0x30003, "a virtual base matches");
               __ubsan_handle_dynamic_type_cache_miss(&anyType, Address(&diamond), 0x60006);
               Require(__ubsan_vptr_type_cache_nid_postfix[0x60006 % 128] == 0x60006, "a virtual base matches an unrelated requested type");
               __ubsan_vptr_type_cache_nid_postfix[0x10001 % 128] = 0;
               __ubsan_handle_dynamic_type_cache_miss(&match, Address(&unrelated), 0x10001);
               Require(__ubsan_vptr_type_cache_nid_postfix[0x10001 % 128] == 0x10001, "an evicted hash refills from the hash set");
               __ubsan_handle_dynamic_type_cache_miss(&match, Address(&unrelated), 0x40004);
           }),
           0,
           "v.c:1:1: runtime error: dynamic operation on address " + Hex(&unrelated) + " which does not point to an object of type 'VptrBase'\n" + Hex(&unrelated) +
               ": note: object is of type 'VptrUnrelated'\n" + Summary("v.c:1:1"),
           "a passing check leaves the location to the later mismatch");

    DynamicTypeCacheMissData subobject{{"v.c", 2, 1}, &VptrUnrelatedType, &typeid(VptrUnrelated), 4};
    Expect(Run([&] { __ubsan_handle_dynamic_type_cache_miss(&subobject, Address(multiBase), 0x50005); }), 0,
           "v.c:2:1: runtime error: member call on address " + Hex(multiBase) + " which does not point to an object of type 'VptrUnrelated'\n" + Hex(&multi) +
               ": note: object is base class subobject at offset " + std::to_string(Address(multiBase) - Address(&multi)) +
               " within object of type 'VptrMulti'\n" + Summary("v.c:2:1"),
           "base class subobject");

    static const std::uintptr_t noTypeInfo[3] = {0, 0, 0};
    static const std::uintptr_t* const invalid = &noTypeInfo[2];
    DynamicTypeCacheMissData broken{{"v.c", 3, 1}, &VptrBaseType, &typeid(VptrBase), 3};
    Expect(Run([&] { __ubsan_handle_dynamic_type_cache_miss(&broken, Address(&invalid), 0x60006); }), 0,
           "v.c:3:1: runtime error: member access within address " + Hex(&invalid) + " which does not point to an object of type 'VptrBase'\n" + Hex(&invalid) +
               ": note: object has invalid vptr\n" + Summary("v.c:3:1"),
           "invalid vptr");

    static const std::uintptr_t farTypeInfo[3] = {std::uintptr_t(1) << 21, Address(&typeid(VptrDerived)), 0};
    static const std::uintptr_t* const far = &farTypeInfo[2];
    DynamicTypeCacheMissData distant{{"v.c", 4, 1}, &VptrBaseType, &typeid(VptrBase), 3};
    Expect(Run([&] { __ubsan_handle_dynamic_type_cache_miss(&distant, Address(&far), 0x70007); }), 0,
           "v.c:4:1: runtime error: member access within address " + Hex(&far) + " which does not point to an object of type 'VptrBase'\n" + Hex(&far) +
               ": note: object has a possibly invalid vptr: abs(offset to top) too big\n" + Summary("v.c:4:1"),
           "offset to top too big");

    DynamicTypeCacheMissData quiet{{"v.c", 5, 1}, &VptrBaseType, &typeid(VptrBase), 4};
    Expect(Run([&] {
               __ubsan_handle_dynamic_type_cache_miss_abort(&quiet, Address(derivedBase), 0x80008);
               std::fputs("returned\n", stderr);
           }),
           0, "returned\n", "a matching abort check returns");
    DynamicTypeCacheMissData fatal{{"v.c", 6, 1}, &VptrBaseType, &typeid(VptrBase), 4};
    Expect(Run([&] {
               __ubsan_handle_dynamic_type_cache_miss_abort(&fatal, Address(&unrelated), 0x90009);
               std::fputs("returned\n", stderr);
           }),
           1,
           "v.c:6:1: runtime error: member call on address " + Hex(&unrelated) + " which does not point to an object of type 'VptrBase'\n" + Hex(&unrelated) +
               ": note: object is of type 'VptrUnrelated'\n" + Summary("v.c:6:1"),
           "cache miss abort exits 1");
}

void FunctionTypes() {
    FunctionTypeMismatchData call{{"c.c", 2, 3}, &Int};
    const std::uintptr_t first = Address(&typeid(void()));
    const std::uintptr_t second = Address(&typeid(int()));
    static const std::string copiedName = typeid(void()).name();
    static const std::uintptr_t copiedTypeInfo[2] = {0, Address(copiedName.c_str())};
    Expect(Run([&] { __ubsan_handle_function_type_mismatch_v1(&call, 0x4000, first, first); }), 0, "", "equal rtti stays silent");
    Expect(Run([&] { __ubsan_handle_function_type_mismatch_v1(&call, 0x4000, first, Address(copiedTypeInfo)); }), 0, "", "another module's record of the same type stays silent");
    Expect(Run([&] {
                __ubsan_handle_function_type_mismatch_v1_abort(&call, 0x4000, first, first);
                __ubsan_handle_function_type_mismatch_v1_abort(&call, 0x4000, first, Address(copiedTypeInfo));
                std::fputs("returned\n", stderr);
            }),
            0, "returned\n", "a matching function abort check returns");
    FunctionTypeMismatchData mismatch{{"c.c", 3, 3}, &Int};
    Expect(Run([&] { __ubsan_handle_function_type_mismatch_v1(&mismatch, 0x4000, first, second); }), 0,
           "c.c:3:3: runtime error: call to function (unknown) through pointer to incorrect function type 'int'\n"
           "0x000000004000: note: (unknown) defined here\n" + Summary("c.c:3:3"),
           "function type mismatch");
    FunctionTypeMismatchData fatal{{"c.c", 4, 3}, &Int};
    Expect(Run([&] {
                __ubsan_handle_function_type_mismatch_v1_abort(&fatal, 0x4000, first, second);
                std::fputs("returned\n", stderr);
            }),
            1,
            "c.c:4:3: runtime error: call to function (unknown) through pointer to incorrect function type 'int'\n"
            "0x000000004000: note: (unknown) defined here\n" + Summary("c.c:4:3"),
            "function mismatch abort exits 1");

    const auto callee = reinterpret_cast<std::uintptr_t>(&__ubsan_handle_add_overflow);
    Dl_info symbol{};
    const bool named = ::dladdr(reinterpret_cast<const void*>(callee), &symbol) != 0 && symbol.dli_sname != nullptr && symbol.dli_saddr != nullptr;
    const std::string name = named ? symbol.dli_sname : "(unknown)";
    FunctionTypeMismatchData real{{"c.c", 7, 3}, &Int};
    const Outcome namedCall = Run([&] { __ubsan_handle_function_type_mismatch_v1(&real, callee, first, second); });
    Require(ExitedWith(namedCall, 0), "symbolized callee status");
    Require(namedCall.output.rfind("c.c:7:3: runtime error: call to function " + name + " through pointer to incorrect function type 'int'\n", 0) == 0,
            "the callee prints as its symbol name");
    Require(namedCall.output.find(": note: " + name + " defined here\n") != std::string::npos, "the note names the callee");
    Require(namedCall.output.find("SUMMARY: UndefinedBehaviorSanitizer: undefined-behavior c.c:7:3 in \n") != std::string::npos,
            "a source location keeps the source summary");
}

void LegacyTypes() {
    OldTypeMismatchData null{{"m.c", 4, 1}, &Int, 4, 0};
    Expect(Run([&] { __ubsan_handle_type_mismatch(&null, 0); }), 0,
           "m.c:4:1: runtime error: load of null pointer of type 'int'\n" + Summary("m.c:4:1"), "legacy null load");
    OldTypeMismatchData misaligned{{"m.c", 5, 1}, &Long, 8, 1};
    Expect(Run([&] { __ubsan_handle_type_mismatch(&misaligned, 0x1004); }), 0,
           "m.c:5:1: runtime error: store to misaligned address 0x000000001004 for type 'long', which requires 8 byte alignment\n"
           "0x000000001004: note: pointer points here\n" + Summary("m.c:5:1"),
           "legacy misaligned store");
    OldTypeMismatchData small{{"m.c", 6, 1}, &Int, 0, 4};
    Expect(Run([&] { __ubsan_handle_type_mismatch(&small, 0x2000); }), 0,
           "m.c:6:1: runtime error: member call on address 0x000000002000 with insufficient space for an object of type 'int'\n"
           "0x000000002000: note: pointer points here\n" + Summary("m.c:6:1"),
           "legacy zero alignment");
    OldTypeMismatchData fatal{{"m.c", 7, 1}, &Int, 4, 0};
    Expect(Run([&] {
                __ubsan_handle_type_mismatch_abort(&fatal, 0);
                std::fputs("returned\n", stderr);
            }),
            1, "m.c:7:1: runtime error: load of null pointer of type 'int'\n" + Summary("m.c:7:1"),
            "legacy mismatch abort exits 1");

    FunctionTypeMismatchData call{{"c.c", 5, 3}, &Int};
    Expect(Run([&] { __ubsan_handle_function_type_mismatch(&call, 0x4000); }), 0,
           "c.c:5:3: runtime error: call to function (unknown) through pointer to incorrect function type 'int'\n"
           "0x000000004000: note: (unknown) defined here\n" + Summary("c.c:5:3"),
           "legacy function type mismatch");
    FunctionTypeMismatchData fatalCall{{"c.c", 6, 3}, &Int};
    Expect(Run([&] {
                __ubsan_handle_function_type_mismatch_abort(&fatalCall, 0x4000);
                std::fputs("returned\n", stderr);
            }),
            1,
            "c.c:6:3: runtime error: call to function (unknown) through pointer to incorrect function type 'int'\n"
            "0x000000004000: note: (unknown) defined here\n" + Summary("c.c:6:3"),
            "legacy function mismatch abort exits 1");

    OldNonNullReturnData nonnull{{"r.c", 7, 3}, {"h.h", 1, 2}};
    Expect(Run([&] { __ubsan_handle_nonnull_return(&nonnull); }), 0,
           "r.c:7:3: runtime error: null pointer returned from function declared to never return null\n"
           "h.h:1:2: note: returns_nonnull attribute specified here\n" + Summary("r.c:7:3"),
           "legacy nonnull return");
    OldNonNullReturnData fatalReturn{{"r.c", 8, 3}, {"h.h", 1, 2}};
    Expect(Run([&] {
                __ubsan_handle_nonnull_return_abort(&fatalReturn);
                std::fputs("returned\n", stderr);
            }),
            1,
            "r.c:8:3: runtime error: null pointer returned from function declared to never return null\n"
            "h.h:1:2: note: returns_nonnull attribute specified here\n" + Summary("r.c:8:3"),
            "legacy nonnull abort exits 1");
}

struct ReportData {
    const char* kind = nullptr;
    const char* message = nullptr;
    const char* file = nullptr;
    unsigned line = 1;
    unsigned column = 1;
    char* address = reinterpret_cast<char*>(1);
};

ReportData CurrentReport() {
    ReportData data;
    __ubsan_get_current_report_data(&data.kind, &data.message, &data.file, &data.line, &data.column, &data.address);
    return data;
}

void ExpectReport(const char* kind, const char* message, const char* file, unsigned line, unsigned column, const char* what) {
    const ReportData data = CurrentReport();
    if (std::strcmp(data.kind, kind) == 0 && std::strcmp(data.message, message) == 0 && data.file == file && data.line == line && data.column == column &&
        data.address == nullptr)
        return;
    std::fprintf(stdout, "%s: kind %s, message %s, line %u, column %u\n", what, data.kind, data.message, data.line, data.column);
    std::fflush(stdout);
    std::abort();
}

void CurrentReportData() {
    const Outcome outcome = Run([] {
        ReportData data;
        try {
            __ubsan_get_current_report_data(nullptr, &data.message, &data.file, &data.line, &data.column, &data.address);
            Require(false, "null output throws");
        } catch (const std::invalid_argument&) {
        }
        try {
            CurrentReport();
            Require(false, "no report throws");
        } catch (const std::logic_error&) {
        }

        static const char overflowFile[] = "o.c";
        OverflowData add{{overflowFile, 3, 5}, &Int};
        __ubsan_handle_add_overflow(&add, 0x7fffffff, 1);
        ExpectReport("signed-integer-overflow", "Signed integer overflow: 2147483647 + 1 cannot be represented in type 'int'", overflowFile, 3, 5,
                     "signed overflow");
        ExpectReport("signed-integer-overflow", "Signed integer overflow: 2147483647 + 1 cannot be represented in type 'int'", overflowFile, 3, 5,
                     "a second read returns the same report");
        OverflowData sub{{overflowFile, 4, 6}, &UInt};
        __ubsan_handle_sub_overflow(&sub, 0, 1);
        ExpectReport("unsigned-integer-overflow", "Unsigned integer overflow: 0 - 1 cannot be represented in type 'unsigned int'", overflowFile, 4, 6,
                     "unsigned overflow");

        static const char divideFile[] = "d.c";
        OverflowData divide{{divideFile, 1, 1}, &Double};
        __ubsan_handle_divrem_overflow(&divide, 0, 0);
        ExpectReport("float-divide-by-zero", "Division by zero", divideFile, 1, 1, "float division by zero");
        OverflowData integerDivide{{divideFile, 2, 1}, &Int};
        __ubsan_handle_divrem_overflow(&integerDivide, 7, 0);
        ExpectReport("integer-divide-by-zero", "Division by zero", divideFile, 2, 1, "integer division by zero");

        static const char valueFile[] = "v.c";
        TwoTypeData shift{{valueFile, 1, 1}, &Int, &Int};
        __ubsan_handle_shift_out_of_bounds(&shift, 1, 40);
        ExpectReport("invalid-shift-exponent", "Shift exponent 40 is too large for 32-bit type 'int'", valueFile, 1, 1, "shift exponent");
        OverflowData boolean{{valueFile, 2, 1}, &Bool};
        __ubsan_handle_load_invalid_value(&boolean, 2);
        ExpectReport("invalid-bool-load", "Load of value 2, which is not a valid value for type 'bool'", valueFile, 2, 1, "invalid bool");
        OverflowData enumeration{{valueFile, 3, 1}, &UChar};
        __ubsan_handle_load_invalid_value(&enumeration, 9);
        ExpectReport("invalid-enum-load", "Load of value 9, which is not a valid value for type 'unsigned char'", valueFile, 3, 1, "invalid enum");

        static const char conversionFile[] = "i.c";
        ImplicitConversionData legacy{{conversionFile, 1, 1}, &UInt, &UChar, 0};
        __ubsan_handle_implicit_conversion(&legacy, 300, 44);
        ExpectReport("implicit-unsigned-integer-truncation",
                     "Implicit conversion from type 'unsigned int' of value 300 (32-bit, unsigned) to type 'unsigned char' changed the value to 44 (8-bit, "
                     "unsigned)",
                     conversionFile, 1, 1, "legacy unsigned truncation");
        ImplicitConversionData legacySigned{{conversionFile, 2, 1}, &Int, &UChar, 0};
        __ubsan_handle_implicit_conversion(&legacySigned, 300, 44);
        ExpectReport("implicit-signed-integer-truncation",
                     "Implicit conversion from type 'int' of value 300 (32-bit, signed) to type 'unsigned char' changed the value to 44 (8-bit, unsigned)",
                     conversionFile, 2, 1, "legacy signed truncation");
        ImplicitConversionData both{{conversionFile, 3, 1}, &Int, &UChar, 4};
        __ubsan_handle_implicit_conversion(&both, 300, 44);
        ExpectReport("implicit-signed-integer-truncation-or-sign-change",
                     "Implicit conversion from type 'int' of value 300 (32-bit, signed) to type 'unsigned char' changed the value to 44 (8-bit, unsigned)",
                     conversionFile, 3, 1, "truncation or sign change");
        ImplicitConversionData unknownKind{{conversionFile, 4, 1}, &Int, &UChar, 9};
        __ubsan_handle_implicit_conversion(&unknownKind, 300, 44);
        ExpectReport("undefined-behavior",
                     "Implicit conversion from type 'int' of value 300 (32-bit, signed) to type 'unsigned char' changed the value to 44 (8-bit, unsigned)",
                     conversionFile, 4, 1, "unknown conversion kind");

        static const char pointerFile[] = "p.c";
        TypeMismatchData assign{{pointerFile, 1, 1}, &Int, 2, 10};
        __ubsan_handle_type_mismatch_v1(&assign, 0);
        ExpectReport("null-pointer-use", "_Nonnull binding to null pointer of type 'int'", pointerFile, 1, 1, "nonnull assign");
        TypeMismatchData load{{pointerFile, 2, 1}, &Int, 2, 0};
        __ubsan_handle_type_mismatch_v1(&load, 0);
        ExpectReport("null-pointer-use", "Load of null pointer of type 'int'", pointerFile, 2, 1, "null load");
        TypeMismatchData misaligned{{pointerFile, 3, 1}, &Long, 3, 1};
        __ubsan_handle_type_mismatch_v1(&misaligned, 0x1004);
        ExpectReport("misaligned-pointer-use", "Store to misaligned address 0x000000001004 for type 'long', which requires 8 byte alignment", pointerFile, 3, 1,
                     "misaligned store");
        NonNullArgData argument{{pointerFile, 4, 1}, {nullptr, 0, 0}, 1};
        __ubsan_handle_nullability_arg(&argument);
        ExpectReport("invalid-null-argument", "Null pointer passed as argument 1, which is declared to never be null", pointerFile, 4, 1, "nullability arg");
        OverflowData pointer{{pointerFile, 5, 1}, nullptr};
        __ubsan_handle_pointer_overflow(&pointer, 0, 0);
        ExpectReport("nullptr-with-offset", "Applying zero offset to null pointer", pointerFile, 5, 1, "null pointer offset");

        TypeMismatchData nowhere{{nullptr, 0, 0}, &Int, 2, 0};
        __ubsan_handle_type_mismatch_v1(&nowhere, 0);
        static const char unknown[] = "<unknown>";
        const ReportData caller = CurrentReport();
        Require(std::strcmp(caller.kind, "null-pointer-use") == 0 && std::strcmp(caller.file, unknown) == 0 && caller.line == 0 && caller.column == 0 &&
                    caller.address == nullptr,
                "a caller location reports an unknown file");
    });
    if (ExitedWith(outcome, 0)) return;
    std::fprintf(stdout, "current report data: status %d, output:\n%s---\n", outcome.status, outcome.output.c_str());
    std::fflush(stdout);
    std::abort();
}

void ReportFd() {

    int channel[2] = {-1, -1};
    Require(::pipe(channel) == 0, "pipe");
    __sanitizer_set_report_fd(reinterpret_cast<void*>(static_cast<std::uintptr_t>(channel[1])));
    __sanitizer_print_stack_trace();
    __sanitizer_set_report_fd(reinterpret_cast<void*>(static_cast<std::uintptr_t>(2)));
    Require(::close(channel[1]) == 0, "close");
    std::string output;
    char buffer[512];
    for (ssize_t count; (count = ::read(channel[0], buffer, sizeof(buffer))) > 0;) output.append(buffer, static_cast<std::size_t>(count));
    Require(::close(channel[0]) == 0, "close");
    Require(output.rfind("    #0 0x", 0) == 0, "stack trace to fd");
    Require(output.size() >= 2 && output.compare(output.size() - 2, 2, "\n\n") == 0, "stack trace ending");
    try {
        __sanitizer_set_report_fd(reinterpret_cast<void*>(static_cast<std::uintptr_t>(0x100000000ull)));
        Require(false, "wide descriptor throws");
    } catch (const std::invalid_argument&) {
    }
}

}

int main() {
    IntegerOverflows();
    Shifts();
    Bounds();
    Floats();
    Values();
    Nullability();
    Pointers();
    UnknownLocation();
    Faults();
    Unaligned();
    DynamicTypes();
    FunctionTypes();
    LegacyTypes();
    CurrentReportData();
    ReportFd();
    std::puts("guest_ubsan_handlers passed");
    return 0;
}
