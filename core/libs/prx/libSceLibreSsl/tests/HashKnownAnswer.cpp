#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "failed: %s\n", message);
    std::abort();
}

long allocations = 0;

void* APS5_VABI Allocate(std::size_t size) { void* p = std::malloc(size ? size : 1); if (p) ++allocations; return p; }
void APS5_VABI Release(void* pointer) { if (pointer) --allocations; std::free(pointer); }
void* APS5_VABI Callocate(std::size_t count, std::size_t size) { void* p = std::calloc(count ? count : 1, size ? size : 1); if (p) ++allocations; return p; }
void* APS5_VABI Reallocate(void* pointer, std::size_t size) { if (!pointer) return Allocate(size); return std::realloc(pointer, size); }
void* APS5_VABI Align(std::size_t, std::size_t) { throw std::runtime_error("unexpected aligned allocation"); }
void* APS5_VABI Realign(void*, std::size_t) { throw std::runtime_error("unexpected aligned reallocation"); }
int APS5_VABI PosixAlign(void**, std::size_t, std::size_t) { throw std::runtime_error("unexpected posix_memalign"); }

void RegisterHeap() {
    std::array<void*, 10> api{reinterpret_cast<void*>(Allocate), reinterpret_cast<void*>(Release),
        reinterpret_cast<void*>(Callocate), reinterpret_cast<void*>(Reallocate), reinterpret_cast<void*>(Align),
        reinterpret_cast<void*>(Realign), reinterpret_cast<void*>(PosixAlign)};
    ApplicationHeapRegister_nid_no_patch(api.data());
}

std::vector<unsigned char> FromHex(const char* hex) {
    std::vector<unsigned char> bytes;
    for (std::size_t index = 0; hex[index] != '\0' && hex[index + 1] != '\0'; index += 2) {
        const auto nibble = [](char digit) -> unsigned char {
            if (digit >= '0' && digit <= '9') return static_cast<unsigned char>(digit - '0');
            if (digit >= 'a' && digit <= 'f') return static_cast<unsigned char>(digit - 'a' + 10);
            return static_cast<unsigned char>(digit - 'A' + 10);
        };
        bytes.push_back(static_cast<unsigned char>((nibble(hex[index]) << 4) | nibble(hex[index + 1])));
    }
    return bytes;
}

const unsigned char Abc[] = {'a', 'b', 'c'};

void CheckMd5() {
    Md5Context context{};
    unsigned char digest[16]{};
    Require(MD5_Init_nid_postfix(&context) == 1, "MD5 init");
    Require(MD5_Final_nid_postfix(digest, &context) == 1, "MD5 final for the empty string");
    Require(std::memcmp(digest, FromHex("d41d8cd98f00b204e9800998ecf8427e").data(), 16) == 0, "MD5 of the empty string");
    Require(MD5_Init_nid_postfix(&context) == 1, "MD5 init again");
    Require(MD5_Update_nid_postfix(&context, Abc, 3) == 1, "MD5 update");
    Require(MD5_Final_nid_postfix(digest, &context) == 1, "MD5 final");
    Require(std::memcmp(digest, FromHex("900150983cd24fb0d6963f7d28e17f72").data(), 16) == 0, "MD5 of abc");
}

void CheckSha1() {
    Sha1Context context{};
    unsigned char digest[20]{};
    Require(SHA1_Init_nid_postfix(&context) == 1, "SHA1 init");
    Require(SHA1_Final_nid_postfix(digest, &context) == 1, "SHA1 final for the empty string");
    Require(std::memcmp(digest, FromHex("da39a3ee5e6b4b0d3255bfef95601890afd80709").data(), 20) == 0, "SHA1 of the empty string");
    Require(SHA1_Init_nid_postfix(&context) == 1, "SHA1 init again");
    Require(SHA1_Update_nid_postfix(&context, Abc, 3) == 1, "SHA1 update");
    Require(SHA1_Final_nid_postfix(digest, &context) == 1, "SHA1 final");
    Require(std::memcmp(digest, FromHex("a9993e364706816aba3e25717850c26c9cd0d89d").data(), 20) == 0, "SHA1 of abc");
}

void CheckSha224() {
    Sha256Context context{};
    unsigned char digest[28]{};
    Require(SHA224_Init_nid_postfix(&context) == 1, "SHA224 init");
    Require(SHA224_Final_nid_postfix(digest, &context) == 1, "SHA224 final for the empty string");
    Require(std::memcmp(digest, FromHex("d14a028c2a3a2bc9476102bb288234c415a2b01f828ea62ac5b3e42f").data(), 28) == 0, "SHA224 of the empty string");
    Require(SHA224_Init_nid_postfix(&context) == 1, "SHA224 init again");
    Require(SHA224_Update_nid_postfix(&context, Abc, 3) == 1, "SHA224 update");
    Require(SHA224_Final_nid_postfix(digest, &context) == 1, "SHA224 final");
    Require(std::memcmp(digest, FromHex("23097d223405d8228642a477bda255b32aadbce4bda0b3f7e36c9da7").data(), 28) == 0, "SHA224 of abc");
}

void CheckSha256() {
    Sha256Context context{};
    unsigned char digest[32]{};
    Require(SHA256_Init_nid_postfix(&context) == 1, "SHA256 init");
    Require(SHA256_Final_nid_postfix(digest, &context) == 1, "SHA256 final for the empty string");
    Require(std::memcmp(digest, FromHex("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855").data(), 32) == 0, "SHA256 of the empty string");
    Require(SHA256_Init_nid_postfix(&context) == 1, "SHA256 init again");
    Require(SHA256_Update_nid_postfix(&context, Abc, 3) == 1, "SHA256 update");
    Require(SHA256_Final_nid_postfix(digest, &context) == 1, "SHA256 final");
    Require(std::memcmp(digest, FromHex("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad").data(), 32) == 0, "SHA256 of abc");

    unsigned char oneShot[32]{};
    Require(SHA256_nid_postfix(Abc, 3, oneShot) == oneShot, "the one-shot returns the digest buffer");
    Require(std::memcmp(oneShot, digest, 32) == 0, "the one-shot matches the context form");

    Require(SHA256_Init_nid_postfix(&context) == 1, "SHA256 split init");
    Require(SHA256_Update_nid_postfix(&context, Abc, 1) == 1, "SHA256 split first update");
    Require(SHA256_Update_nid_postfix(&context, Abc + 1, 2) == 1, "SHA256 split second update");
    Require(SHA256_Final_nid_postfix(digest, &context) == 1, "SHA256 split final");
    Require(std::memcmp(digest, oneShot, 32) == 0, "split updates match the one-shot");
}

void CheckSha384() {
    Sha512Context context{};
    unsigned char digest[48]{};
    Require(SHA384_Init_nid_postfix(&context) == 1, "SHA384 init");
    Require(SHA384_Final_nid_postfix(digest, &context) == 1, "SHA384 final for the empty string");
    Require(std::memcmp(digest, FromHex("38b060a751ac96384cd9327eb1b1e36a21fdb71114be07434c0cc7bf63f6e1da274edebfe76f65fbd51ad2f14898b95b").data(), 48) == 0, "SHA384 of the empty string");
    Require(SHA384_Init_nid_postfix(&context) == 1, "SHA384 init again");
    Require(SHA384_Update_nid_postfix(&context, Abc, 3) == 1, "SHA384 update");
    Require(SHA384_Final_nid_postfix(digest, &context) == 1, "SHA384 final");
    Require(std::memcmp(digest, FromHex("cb00753f45a35e8bb5a03d699ac65007272c32ab0eded1631a8b605a43ff5bed8086072ba1e7cc2358baeca134c825a7").data(), 48) == 0, "SHA384 of abc");
}

void CheckSha512() {
    Sha512Context context{};
    unsigned char digest[64]{};
    Require(SHA512_Init_nid_postfix(&context) == 1, "SHA512 init");
    Require(SHA512_Final_nid_postfix(digest, &context) == 1, "SHA512 final for the empty string");
    Require(std::memcmp(digest, FromHex("cf83e1357eefb8bdf1542850d66d8007d620e4050b5715dc83f4a921d36ce9ce47d0d13c5d85f2b0ff8318d2877eec2f63b931bd47417a81a538327af927da3e").data(), 64) == 0, "SHA512 of the empty string");
    Require(SHA512_Init_nid_postfix(&context) == 1, "SHA512 init again");
    Require(SHA512_Update_nid_postfix(&context, Abc, 3) == 1, "SHA512 update");
    Require(SHA512_Final_nid_postfix(digest, &context) == 1, "SHA512 final");
    Require(std::memcmp(digest, FromHex("ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f").data(), 64) == 0, "SHA512 of abc");
}

void Run() {
    const long baseline = allocations;
    CheckMd5();
    CheckSha1();
    CheckSha224();
    CheckSha256();
    CheckSha384();
    CheckSha512();
    Require(allocations == baseline, "the digest checks allocate nothing");
}

}

int main() {
    RegisterHeap();
    try {
        Run();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "hash known-answer tests threw: %s\n", error.what());
        return 1;
    }
    std::puts("libSceLibreSsl hash known-answer tests passed");
    return 0;
}
