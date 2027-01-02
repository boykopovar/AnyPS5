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

using Block = std::array<unsigned char, 16>;
using Data = std::array<unsigned char, 64>;

const std::array<unsigned char, 16> Aes128Key = {
    0x2b, 0x7e, 0x15, 0x16, 0x28, 0xae, 0xd2, 0xa6, 0xab, 0xf7, 0x15, 0x88, 0x09, 0xcf, 0x4f, 0x3c};

const Block InitialVector = {
    0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f};

const Data Plaintext = {
    0x6b, 0xc1, 0xbe, 0xe2, 0x2e, 0x40, 0x9f, 0x96, 0xe9, 0x3d, 0x7e, 0x11, 0x73, 0x93, 0x17, 0x2a,
    0xae, 0x2d, 0x8a, 0x57, 0x1e, 0x03, 0xac, 0x9c, 0x9e, 0xb7, 0x6f, 0xac, 0x45, 0xaf, 0x8e, 0x51,
    0x30, 0xc8, 0x1c, 0x46, 0xa3, 0x5c, 0xe4, 0x11, 0xe5, 0xfb, 0xc1, 0x19, 0x1a, 0x0a, 0x52, 0xef,
    0xf6, 0x9f, 0x24, 0x45, 0xdf, 0x4f, 0x9b, 0x17, 0xad, 0x2b, 0x41, 0x7b, 0xe6, 0x6c, 0x37, 0x10};

const Data CfbCiphertext = {
    0x3b, 0x3f, 0xd9, 0x2e, 0xb7, 0x2d, 0xad, 0x20, 0x33, 0x34, 0x49, 0xf8, 0xe8, 0x3c, 0xfb, 0x4a,
    0xc8, 0xa6, 0x45, 0x37, 0xa0, 0xb3, 0xa9, 0x3f, 0xcd, 0xe3, 0xcd, 0xad, 0x9f, 0x1c, 0xe5, 0x8b,
    0x26, 0x75, 0x1f, 0x67, 0xa3, 0xcb, 0xb1, 0x40, 0xb1, 0x80, 0x8c, 0xf1, 0x87, 0xa4, 0xf4, 0xdf,
    0xc0, 0x4b, 0x05, 0x35, 0x7c, 0x5d, 0x1c, 0x0e, 0xea, 0xc4, 0xc6, 0x6f, 0x9f, 0xf7, 0xf2, 0xe6};

const Block CounterBlock = {
    0xf0, 0xf1, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8, 0xf9, 0xfa, 0xfb, 0xfc, 0xfd, 0xfe, 0xff};

const Data CtrCiphertext = {
    0x87, 0x4d, 0x61, 0x91, 0xb6, 0x20, 0xe3, 0x26, 0x1b, 0xef, 0x68, 0x64, 0x99, 0x0d, 0xb6, 0xce,
    0x98, 0x06, 0xf6, 0x6b, 0x79, 0x70, 0xfd, 0xff, 0x86, 0x17, 0x18, 0x7b, 0xb9, 0xff, 0xfd, 0xff,
    0x5a, 0xe4, 0xdf, 0x3e, 0xdb, 0xd5, 0xd3, 0x5e, 0x5b, 0x4f, 0x09, 0x02, 0x0d, 0xb0, 0x3e, 0xab,
    0x1e, 0x03, 0x1d, 0xda, 0x2f, 0xbe, 0x03, 0xd1, 0x79, 0x21, 0x70, 0xa0, 0xf3, 0x00, 0x9c, 0xee};

void CheckCfb() {
    AesKey encryptKey{};
    Require(AES_set_encrypt_key_nid_postfix(Aes128Key.data(), 128, &encryptKey) == 0, "the CFB key is set");
    Data encrypted{};
    Block iv = InitialVector;
    int num = 0;
    AES_cfb128_encrypt_nid_postfix(Plaintext.data(), encrypted.data(), Plaintext.size(), &encryptKey, iv.data(), &num, 1);
    Require(encrypted == CfbCiphertext, "the CFB128 ciphertext matches SP 800-38A");
    Require(num == 0, "a whole number of blocks leaves no pending CFB byte");
    Require(std::memcmp(iv.data(), CfbCiphertext.data() + CfbCiphertext.size() - iv.size(), iv.size()) == 0,
            "the CFB feedback register holds the last ciphertext block");

    Data decrypted{};
    Block restore = InitialVector;
    int decryptNum = 0;
    AES_cfb128_encrypt_nid_postfix(CfbCiphertext.data(), decrypted.data(), CfbCiphertext.size(), &encryptKey, restore.data(), &decryptNum, 0);
    Require(decrypted == Plaintext, "the CFB128 decryption matches SP 800-38A");

    Data split{};
    Block splitIv = InitialVector;
    int splitNum = 0;
    AES_cfb128_encrypt_nid_postfix(Plaintext.data(), split.data(), 16, &encryptKey, splitIv.data(), &splitNum, 1);
    AES_cfb128_encrypt_nid_postfix(Plaintext.data() + 16, split.data() + 16, 48, &encryptKey, splitIv.data(), &splitNum, 1);
    Require(split == CfbCiphertext, "split CFB calls continue the stream");
}

void CheckCtr() {
    AesKey encryptKey{};
    Require(AES_set_encrypt_key_nid_postfix(Aes128Key.data(), 128, &encryptKey) == 0, "the CTR key is set");
    Data encrypted{};
    Block counter = CounterBlock;
    Block scratch{};
    unsigned num = 0;
    AES_ctr128_encrypt_nid_postfix(Plaintext.data(), encrypted.data(), Plaintext.size(), &encryptKey, counter.data(), scratch.data(), &num);
    Require(encrypted == CtrCiphertext, "the CTR128 ciphertext matches SP 800-38A");
    Require(num == 0, "a whole number of blocks leaves no pending CTR byte");

    Data decrypted{};
    Block restore = CounterBlock;
    Block restoreScratch{};
    unsigned decryptNum = 0;
    AES_ctr128_encrypt_nid_postfix(CtrCiphertext.data(), decrypted.data(), CtrCiphertext.size(), &encryptKey, restore.data(), restoreScratch.data(), &decryptNum);
    Require(decrypted == Plaintext, "the CTR128 decryption matches SP 800-38A");

    Data split{};
    Block splitCounter = CounterBlock;
    Block splitScratch{};
    unsigned splitNum = 0;
    AES_ctr128_encrypt_nid_postfix(Plaintext.data(), split.data(), 16, &encryptKey, splitCounter.data(), splitScratch.data(), &splitNum);
    AES_ctr128_encrypt_nid_postfix(Plaintext.data() + 16, split.data() + 16, 48, &encryptKey, splitCounter.data(), splitScratch.data(), &splitNum);
    Require(split == CtrCiphertext, "split CTR calls continue the stream");
}

void Run() {
    const long baseline = allocations;
    CheckCfb();
    CheckCtr();
    Require(allocations == baseline, "the stream mode checks allocate nothing");
}

}

int main() {
    RegisterHeap();
    try {
        Run();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "AES stream mode tests threw: %s\n", error.what());
        return 1;
    }
    std::puts("libSceLibreSsl AES stream mode tests passed");
    return 0;
}
