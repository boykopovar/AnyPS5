#include "prx/libReactNative.Modules.Vsh/include/InventoryExports.hpp"
#include "prx/libReactNative.Modules.Vsh.WebAppLauncher/include/InventoryExports.hpp"
#include <cstdint>
#include <cstdlib>

namespace {

constexpr int RN_REMOTEPLAY_ERROR_INVALID_ARG = static_cast<int>(0x80FC0001);
constexpr int RN_REMOTEPLAY_ERROR_NOT_INITIALIZED = static_cast<int>(0x80FC0004);
constexpr int RN_KERNEL_ERROR_EFAULT = static_cast<int>(0x8002000Eu);

void Require(bool value) {
    if (!value) std::abort();
}

void RemotePlayConnectionStatus() {
    Require(RemotePlayGetConnectionStatus(0, nullptr) == RN_REMOTEPLAY_ERROR_INVALID_ARG);
    int status = 0x5A5A5A5A;
    Require(RemotePlayGetConnectionStatus(0, &status) == RN_REMOTEPLAY_ERROR_NOT_INITIALIZED);
}

void ProcessTime() {
    Require(GetProcessTime(nullptr) == RN_KERNEL_ERROR_EFAULT);
    std::uint64_t value = 0;
    Require(GetProcessTime(&value) == 0);
}

void HmacRfc4231() {
    const unsigned char key[20] = {0x0B, 0x0B, 0x0B, 0x0B, 0x0B, 0x0B, 0x0B, 0x0B, 0x0B, 0x0B,
                                   0x0B, 0x0B, 0x0B, 0x0B, 0x0B, 0x0B, 0x0B, 0x0B, 0x0B, 0x0B};
    const unsigned char data[8] = {'H', 'i', ' ', 'T', 'h', 'e', 'r', 'e'};
    const unsigned char expected[32] = {0xB0, 0x34, 0x4C, 0x61, 0xD8, 0xDB, 0x38, 0x53,
                                        0x5C, 0xA8, 0xAF, 0xCE, 0xAF, 0x0B, 0xF1, 0x2B,
                                        0x88, 0x1D, 0xC2, 0x00, 0xC9, 0x83, 0x3D, 0xA7,
                                        0x26, 0xE9, 0x37, 0x6C, 0x2E, 0x32, 0xCF, 0xF7};
    unsigned char out[32] = {};
    Require(CryptographyGenerateHmacSha256(out, data, 8, key, 20) == 1);
    for (int i = 0; i < 32; ++i) Require(out[i] == expected[i]);
    Require(CryptographyGenerateHmacSha256(nullptr, data, 8, key, 20) == 0);
    Require(CryptographyGenerateHmacSha256(out, nullptr, 8, key, 20) == 0);
    Require(CryptographyGenerateHmacSha256(out, data, 8, nullptr, 20) == 0);
}

void GcmRoundTrip() {
    const unsigned char key[16] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
                                   0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F};
    const unsigned char iv[12] = {0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17,
                                  0x18, 0x19, 0x1A, 0x1B};
    const unsigned char aad[8] = {'A', 'A', 'D', 'd', 'a', 't', 'a', '!'};
    const unsigned char plain[16] = {'H', 'e', 'l', 'l', 'o', ',', ' ', 'P', 'S', '5', '!', 0, 1, 2, 3, 4};
    unsigned char cipher[16] = {};
    unsigned char tag[16] = {};
    unsigned char recovered[16] = {};
    Require(CryptographyEncryptAES128GCM(cipher, tag, plain, 16, aad, 8, key, iv) == 16);
    Require(CryptographyDecryptAES128GCM(recovered, cipher, 16, aad, 8, key, iv, tag) == 16);
    for (int i = 0; i < 16; ++i) Require(recovered[i] == plain[i]);
    unsigned char badTag[16];
    for (int i = 0; i < 16; ++i) badTag[i] = static_cast<unsigned char>(tag[i] ^ 0xFF);
    Require(CryptographyDecryptAES128GCM(recovered, cipher, 16, aad, 8, key, iv, badTag) == 0);
    Require(CryptographyEncryptAES128GCM(nullptr, tag, plain, 16, aad, 8, key, iv) == 0);
    Require(CryptographyDecryptAES128GCM(nullptr, cipher, 16, aad, 8, key, iv, tag) == 0);
}

}

void CbcRoundTrip() {
    const unsigned char key[16] = {0x2B, 0x7E, 0x15, 0x16, 0x28, 0xAE, 0xD2, 0xA6,
                                   0xAB, 0xF7, 0x15, 0x88, 0x09, 0xCF, 0x4F, 0x3C};
    const unsigned char iv[16] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
                                  0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F};
    const unsigned char plain[16] = {'C', 'B', 'C', '-', 't', 'e', 's', 't', '!', '!', '!', '!', 0, 0, 0, 0};
    unsigned char cipher[32] = {};
    unsigned char recovered[32] = {};
    const int encrypted = CryptographyEncryptAES128CBC(cipher, plain, 16, key, iv);
    Require(encrypted == 32);
    Require(CryptographyDecryptAES128CBC(recovered, cipher, encrypted, key, iv) == 16);
    for (int i = 0; i < 16; ++i) Require(recovered[i] == plain[i]);
    Require(CryptographyEncryptAES128CBC(nullptr, plain, 16, key, iv) == 0);
    Require(CryptographyDecryptAES128CBC(nullptr, cipher, encrypted, key, iv) == 0);
}

void Hs256RoundTrip() {
    unsigned char keyMaterial[32];
    for (int i = 0; i < 32; ++i) keyMaterial[i] = static_cast<unsigned char>(i * 3 + 1);
    const unsigned char iv[16] = {0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17,
                                  0x18, 0x19, 0x1A, 0x1B, 0x1C, 0x1D, 0x1E, 0x1F};
    const unsigned char auth[8] = {'a', 'u', 't', 'h', 'd', 'a', 't', 'a'};
    const unsigned char plain[20] = {'H', 'S', '2', '5', '6', '-', 't', 'e', 's', 't',
                                     '0', '1', '2', '3', '4', '5', '6', '7', '8', '9'};
    unsigned char cipher[32] = {};
    unsigned char mac[16] = {};
    unsigned char recovered[32] = {};
    const int encrypted = CryptographyEncryptAES128CBC_HS256(cipher, mac, plain, 20, auth, 8, keyMaterial, iv);
    Require(encrypted == 32);
    Require(CryptographyDecryptAES128CBC_HS256(recovered, cipher, encrypted, auth, 8, keyMaterial, keyMaterial, mac) == 20);
    for (int i = 0; i < 20; ++i) Require(recovered[i] == plain[i]);
    unsigned char badMac[16];
    for (int i = 0; i < 16; ++i) badMac[i] = static_cast<unsigned char>(mac[i] ^ 0x01);
    Require(CryptographyDecryptAES128CBC_HS256(recovered, cipher, encrypted, auth, 8, keyMaterial, keyMaterial, badMac) == 0);
    Require(CryptographyEncryptAES128CBC_HS256(nullptr, mac, plain, 20, auth, 8, keyMaterial, iv) == 0);
    Require(CryptographyDecryptAES128CBC_HS256(nullptr, cipher, encrypted, auth, 8, keyMaterial, keyMaterial, mac) == 0);
}

void NetLibCycle() {
    Require(GetLibHttpCtxId() == 0);
    Require(GetAsmLibHttpCtxId() == 0);
    Require(TerminateNetLib() == 0);
    Require(GetLibHttpCtxId() == -1);
    const int http = InitializeNetLib();
    Require(http >= 0);
    Require(GetLibHttpCtxId() == http);
    Require(InitializeNetLib() == 0);
    Require(GetLibHttpCtxId() == http);
    Require(TerminateNetLib() == 0);
    Require(GetLibHttpCtxId() == -1);
}

int main() {
    RemotePlayConnectionStatus();
    ProcessTime();
    HmacRfc4231();
    GcmRoundTrip();
    CbcRoundTrip();
    Hs256RoundTrip();
    NetLibCycle();
}
