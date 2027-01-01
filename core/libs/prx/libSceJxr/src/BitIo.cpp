#include "prx/libSceJxr/libSceJxr.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <cerrno>
#include <cstdint>
#include <stdexcept>
#include <string>

extern "C" {
std::uint32_t JxrPeekBit16_nid_no_patch(void* io, std::uint32_t bits);
std::uint32_t JxrFlushBit16_nid_no_patch(void* io, std::uint32_t bits);
std::uint32_t JxrGetBit16_nid_no_patch(void* io, std::uint32_t bits);
std::uint32_t JxrGetBool16_nid_no_patch(void* io);
std::int32_t JxrGetBit16s_nid_no_patch(void* io, std::uint32_t bits);
std::uint32_t JxrGetBit32_nid_no_patch(void* io, std::uint32_t bits);
std::uint32_t JxrFlushToByte_nid_no_patch(void* io);
void JxrPutBit16z_nid_no_patch(void* io, std::uint32_t value, std::uint32_t bits);
void JxrFillToByte_nid_no_patch(void* io);
std::uint32_t JxrGetSizeRead_nid_no_patch(void* io);
std::uint32_t JxrGetSizeWrite_nid_no_patch(void* io);
std::uint32_t JxrGetPosRead_nid_no_patch(void* io);
std::uint8_t JxrDquantBits_nid_no_patch(std::uint8_t qp);
}

namespace {

void Require(bool condition, const char* function, const char* message) {
    if (!condition) throw std::invalid_argument(std::string(function) + ": " + message);
}

void* State(Jxr::BitIo* io, const char* function) {
    Require(io != nullptr, function, "null bit state");
    return io;
}

Jxr::BitIo LoadBitIo(const Jxr::BitIo* io, const char* function) {
    Require(io != nullptr, function, "null bit state");
    Jxr::BitIo guestIo{};
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&guestIo, io, sizeof(guestIo));
    errno = savedErrno;
    Require(copied, function, "unreadable bit state");
    return guestIo;
}

void* Stream(Jxr::BitIo* io, const char* function, Jxr::BitIo& guestIo) {
    guestIo = LoadBitIo(io, function);
    Require(guestIo.current != nullptr, function, "null current pointer");
    return io;
}

void* Read(Jxr::BitIo* io, std::uint32_t bits, std::uint32_t limit, const char* function) {
    Jxr::BitIo guestIo{};
    Stream(io, function, guestIo);
    Require(bits <= limit, function, "bit count over the jxrlib limit");
    Require((guestIo.mask & 1) == 0, function, "odd read wrap mask");
    return io;
}

void* Write(Jxr::BitIo* io, std::uint32_t bits, std::uint32_t limit, const char* function) {
    Jxr::BitIo guestIo{};
    Stream(io, function, guestIo);
    Require(bits <= limit, function, "bit count over the jxrlib limit");
    Require(guestIo.bitsUsed < 16, function, "write position outside the 16-bit word");
    Require(reinterpret_cast<std::uintptr_t>(guestIo.current) % alignof(std::uint16_t) == 0, function,
            "unaligned write position");
    return io;
}

std::uint32_t ZeroBitRead(Jxr::BitIo* io) {
    JxrFlushBit16_nid_no_patch(io, 0);
    return 0;
}

std::uint32_t LoadBigEndian(const std::uint8_t* bytes) {
    return (std::uint32_t{bytes[0]} << 24) | (std::uint32_t{bytes[1]} << 16) |
        (std::uint32_t{bytes[2]} << 8) | bytes[3];
}

void PutMasked(Jxr::BitIo* io, std::uint32_t value, std::uint32_t bits, const char* function) {
    const auto guestIo = LoadBitIo(io, function);
    if (bits == 0 && guestIo.bitsUsed == 0) return;
    JxrPutBit16z_nid_no_patch(io, value & (0xffffu >> (16 - bits)), bits);
}

} // namespace

extern "C" {

std::int64_t APS5_VABI attachISRead_nid_postfix(Jxr::BitIo* io, Jxr::Stream* stream, void* codec) {
    static_cast<void>(codec);
    Require(io != nullptr, __func__, "null bit state");
    Require(stream != nullptr, __func__, "null stream");
    GuestArena::HostWrite ioWrite(io, sizeof(Jxr::BitIo));
    Require(ioWrite.Open() && GuestWritable_nid_no_patch(io, sizeof(Jxr::BitIo)), __func__, "unwritable bit state");
    Jxr::Stream guestStream{};
    const int streamReadErrno = errno;
    const bool copiedStream = GuestCopyIn_nid_no_patch(&guestStream, stream, sizeof(guestStream));
    errno = streamReadErrno;
    Require(copiedStream, __func__, "unreadable stream");
    Require(guestStream.getPosition != nullptr, __func__, "null get-position callback");
    const auto ioAddress = reinterpret_cast<std::uintptr_t>(io);
    auto* const referenceOffset = reinterpret_cast<std::size_t*>(ioAddress + offsetof(Jxr::BitIo, referenceOffset));
    guestStream.getPosition(stream, referenceOffset);
    Require(ioAddress >= 8192, __func__, "bit state address underflows the packet buffer");
    auto* const start = reinterpret_cast<std::uint8_t*>(ioAddress - 8192);
    auto localIo = LoadBitIo(io, __func__);
    localIo.start = start;
    localIo.current = start;
    {
        const int pointerWriteErrno = errno;
        const bool wrotePointers = GuestCopyOut_nid_no_patch(io, &localIo, sizeof(localIo));
        errno = pointerWriteErrno;
        Require(wrotePointers, __func__, "unwritable bit state");
    }
    const int setPositionErrno = errno;
    const bool copiedSetPosition = GuestCopyIn_nid_no_patch(&guestStream, stream, sizeof(guestStream));
    errno = setPositionErrno;
    Require(copiedSetPosition, __func__, "unreadable stream");
    Require(guestStream.setPosition != nullptr, __func__, "null set-position callback");
    guestStream.setPosition(stream, localIo.referenceOffset);
    const int readErrno = errno;
    const bool copiedRead = GuestCopyIn_nid_no_patch(&guestStream, stream, sizeof(guestStream));
    errno = readErrno;
    Require(copiedRead, __func__, "unreadable stream");
    Require(guestStream.read != nullptr, __func__, "null read callback");
    localIo = LoadBitIo(io, __func__);
    guestStream.read(stream, localIo.start, 8192);
    localIo = LoadBitIo(io, __func__);
    localIo.referenceOffset += 8192;
    localIo.accumulator = LoadBigEndian(localIo.start);
    localIo.bitsUsed = 0;
    localIo.mask = ~static_cast<std::int32_t>(8192) & ~std::int32_t{1};
    localIo.stream = stream;
    const int ioWriteErrno = errno;
    const bool wroteIo = GuestCopyOut_nid_no_patch(io, &localIo, sizeof(localIo));
    errno = ioWriteErrno;
    Require(wroteIo, __func__, "unwritable bit state");
    return 0;
}

std::int64_t APS5_VABI attachISWrite_nid_postfix(Jxr::BitIo* io, Jxr::Stream* stream) {
    Require(io != nullptr, __func__, "null bit state");
    Jxr::BitIo guestIo{};
    const int ioReadErrno = errno;
    const bool copiedIo = GuestCopyIn_nid_no_patch(&guestIo, io, sizeof(guestIo));
    errno = ioReadErrno;
    Require(copiedIo, __func__, "unreadable bit state");
    Require(stream != nullptr, __func__, "null stream");
    Jxr::Stream guestStream{};
    const int streamReadErrno = errno;
    const bool copiedStream = GuestCopyIn_nid_no_patch(&guestStream, stream, sizeof(guestStream));
    errno = streamReadErrno;
    Require(copiedStream && guestStream.getPosition != nullptr, __func__, "missing stream position callback");
    const auto address = reinterpret_cast<std::uintptr_t>(io);
    Require(address >= 8192, __func__, "bit state address underflows the packet buffer");
    auto* const referenceOffset = reinterpret_cast<std::size_t*>(address + offsetof(Jxr::BitIo, referenceOffset));
    guestStream.getPosition(stream, referenceOffset);
    guestIo.start = reinterpret_cast<std::uint8_t*>(address - 8192);
    guestIo.current = guestIo.start;
    guestIo.accumulator = 0;
    guestIo.bitsUsed = 0;
    guestIo.mask = ~8192;
    guestIo.stream = stream;
    const int ioWriteErrno = errno;
    const bool wroteIo = GuestCopyOut_nid_no_patch(
        reinterpret_cast<void*>(address + offsetof(Jxr::BitIo, accumulator)),
        &guestIo.accumulator,
        offsetof(Jxr::BitIo, referenceOffset) - offsetof(Jxr::BitIo, accumulator));
    errno = ioWriteErrno;
    Require(wroteIo, __func__, "unwritable bit state");
    return 0;
}

std::uint32_t APS5_VABI peekBit16_nid_postfix(Jxr::BitIo* io, std::uint32_t bits) {
    Read(io, bits, 16, __func__);
    return bits == 0 ? 0 : JxrPeekBit16_nid_no_patch(io, bits);
}

std::uint32_t APS5_VABI flushBit16_nid_postfix(Jxr::BitIo* io, std::uint32_t bits) {
    return JxrFlushBit16_nid_no_patch(Read(io, bits, 16, __func__), bits);
}

std::uint32_t APS5_VABI getBit16_nid_postfix(Jxr::BitIo* io, std::uint32_t bits) {
    Read(io, bits, 16, __func__);
    return bits == 0 ? ZeroBitRead(io) : JxrGetBit16_nid_no_patch(io, bits);
}

std::uint32_t APS5_VABI getBool16_nid_postfix(Jxr::BitIo* io) {
    return JxrGetBool16_nid_no_patch(Read(io, 1, 16, __func__));
}

std::int32_t APS5_VABI getBit16s_nid_postfix(Jxr::BitIo* io, std::uint32_t bits) {
    return JxrGetBit16s_nid_no_patch(Read(io, bits, 15, __func__), bits);
}

std::uint32_t APS5_VABI getBit32_nid_postfix(Jxr::BitIo* io, std::uint32_t bits) {
    Read(io, bits, 32, __func__);
    return bits == 0 ? ZeroBitRead(io) : JxrGetBit32_nid_no_patch(io, bits);
}

std::uint32_t APS5_VABI flushToByte_nid_postfix(Jxr::BitIo* io) {
    return JxrFlushToByte_nid_no_patch(Read(io, 0, 16, __func__));
}

void APS5_VABI putBit16z_nid_postfix(Jxr::BitIo* io, std::uint32_t value, std::uint32_t bits) {
    Require(bits >= 32 || (value >> bits) == 0, __func__, "value wider than the bit count");
    Require(io != nullptr, __func__, "null bit state");
    Jxr::BitIo guestIo{};
    const bool copied = GuestCopyIn_nid_no_patch(&guestIo, io, sizeof(guestIo));
    Require(copied, __func__, "unreadable bit state");
    Require(guestIo.current != nullptr, __func__, "null current pointer");
    Require(bits <= 16, __func__, "bit count over the jxrlib limit");
    Require(guestIo.bitsUsed < 16, __func__, "write position outside the 16-bit word");
    Require(reinterpret_cast<std::uintptr_t>(guestIo.current) % alignof(std::uint16_t) == 0, __func__,
            "unaligned write position");
    if (bits == 0 && guestIo.bitsUsed == 0) return;
    const bool writable = GuestCopyOut_nid_no_patch(io, &guestIo, sizeof(guestIo));
    Require(writable, __func__, "unwritable bit state");
    JxrPutBit16z_nid_no_patch(io, value, bits);
}

void APS5_VABI putBit16_nid_postfix(Jxr::BitIo* io, std::uint32_t value, std::uint32_t bits) {
    Write(io, bits, 16, __func__);
    PutMasked(io, value, bits, __func__);
}

void APS5_VABI putBit32_nid_postfix(Jxr::BitIo* io, std::uint32_t value, std::uint32_t bits) {
    Write(io, bits, 32, __func__);
    if (bits > 16) {
        PutMasked(io, value >> (bits - 16), 16, __func__);
        bits -= 16;
    }
    PutMasked(io, value, bits, __func__);
}

void APS5_VABI fillToByte_nid_postfix(Jxr::BitIo* io) {
    Require(io != nullptr, __func__, "null bit state");
    Jxr::BitIo guestIo{};
    const bool copied = GuestCopyIn_nid_no_patch(&guestIo, io, sizeof(guestIo));
    Require(copied, __func__, "unreadable bit state");
    Require(guestIo.current != nullptr, __func__, "null current pointer");
    Require(guestIo.bitsUsed < 16, __func__, "write position outside the 16-bit word");
    Require(reinterpret_cast<std::uintptr_t>(guestIo.current) % alignof(std::uint16_t) == 0, __func__,
            "unaligned write position");
    if (guestIo.bitsUsed == 0) return;
    const bool writable = GuestCopyOut_nid_no_patch(io, &guestIo, sizeof(guestIo));
    Require(writable, __func__, "unwritable bit state");
    JxrFillToByte_nid_no_patch(io);
}

std::uint32_t APS5_VABI getBit16_S_nid_postfix(void* codec, Jxr::BitIo* io, std::uint32_t bits) {
    const auto value = getBit16_nid_postfix(io, bits);
    readIS_nid_postfix(codec, io);
    return value;
}

std::uint32_t APS5_VABI getSizeRead_nid_postfix(Jxr::BitIo* io) {
    return JxrGetSizeRead_nid_no_patch(State(io, __func__));
}

std::uint32_t APS5_VABI getSizeWrite_nid_postfix(Jxr::BitIo* io) {
    return JxrGetSizeWrite_nid_no_patch(State(io, __func__));
}

std::uint32_t APS5_VABI getPosRead_nid_postfix(Jxr::BitIo* io) {
    return JxrGetPosRead_nid_no_patch(State(io, __func__));
}

std::uint8_t APS5_VABI dquantBits_nid_postfix(std::uint8_t qp) {
    return JxrDquantBits_nid_no_patch(qp);
}

} // extern "C"
