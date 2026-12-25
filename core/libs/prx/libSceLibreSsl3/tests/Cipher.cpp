#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <source_location>
#include <stdexcept>

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL3 EVP_CIPHER check failed at line %u\n", location.line());
    std::abort();
}

template<typename TAction> void RequireInvalidArgument(TAction action, std::source_location location = std::source_location::current()) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    Require(false, location);
}

LibreSsl3EvpCipher Filled() {
    LibreSsl3EvpCipher cipher;
    std::memset(&cipher, 0xA5, sizeof(cipher));
    return cipher;
}

LibreSsl3EvpCipher Aes256Cbc() {
    LibreSsl3EvpCipher cipher {};
    cipher.nid = 427;
    cipher.blockSize = 16;
    cipher.keyLength = 32;
    cipher.ivLength = 16;
    cipher.flags = 2;
    cipher.contextSize = 264;
    return cipher;
}

template<typename TRead> void CheckField(TRead read, std::int32_t LibreSsl3EvpCipher::* field) {
    for (std::int32_t value : {0, 1, 8, 12, 16, 24, 32, 64, -1, std::numeric_limits<std::int32_t>::max(), std::numeric_limits<std::int32_t>::min()}) {
        LibreSsl3EvpCipher cipher = Filled();
        cipher.*field = value;
        LibreSsl3EvpCipher before;
        std::memcpy(&before, &cipher, sizeof(cipher));
        Require(read(&cipher) == value);
        Require(std::memcmp(&before, &cipher, sizeof(cipher)) == 0);
    }
    RequireInvalidArgument([&] { read(nullptr); });
}

void TestKeyLength() {
    CheckField(EVP_CIPHER_key_length_nid_postfix, &LibreSsl3EvpCipher::keyLength);
    const LibreSsl3EvpCipher cipher = Aes256Cbc();
    Require(EVP_CIPHER_key_length_nid_postfix(&cipher) == 32);
}

void TestIvLength() {
    CheckField(EVP_CIPHER_iv_length_nid_postfix, &LibreSsl3EvpCipher::ivLength);
    const LibreSsl3EvpCipher cipher = Aes256Cbc();
    Require(EVP_CIPHER_iv_length_nid_postfix(&cipher) == 16);
}

void TestBlockSize() {
    CheckField(EVP_CIPHER_block_size_nid_disambig1_nid_postfix, &LibreSsl3EvpCipher::blockSize);
    const LibreSsl3EvpCipher cipher = Aes256Cbc();
    Require(EVP_CIPHER_block_size_nid_disambig1_nid_postfix(&cipher) == 16);
    LibreSsl3EvpCipher stream = Filled();
    stream.blockSize = 1;
    Require(EVP_CIPHER_block_size_nid_disambig1_nid_postfix(&stream) == 1);
}

void TestSslCipherId() {
    Require(SSL_CIPHER_get_id_nid_postfix(nullptr) == 0);
    LibreSsl3Cipher cipher {};
    for (const std::uint64_t id : {0ULL, 1ULL, 0x03000035ULL, 0x0300c02fULL, 0x103000035ULL, 0xffffffffffffffffULL}) {
        cipher.id = id;
        LibreSsl3Cipher before;
        std::memcpy(&before, &cipher, sizeof(cipher));
        Require(SSL_CIPHER_get_id_nid_postfix(&cipher) == id);
        Require(std::memcmp(&before, &cipher, sizeof(cipher)) == 0);
    }
    std::memset(&cipher, 0x5A, sizeof(cipher));
    cipher.id = 0x0300c02fULL;
    cipher.valid = 0x1;
    cipher.keyExchange = 0x80ULL;
    cipher.authentication = 0x40ULL;
    cipher.encryption = 0x20ULL;
    cipher.mac = 0x10ULL;
    cipher.protocol = 0x08ULL;
    cipher.strengthFlags = 0x04ULL;
    cipher.extraFlags = 0x02ULL;
    cipher.strengthBits = 256;
    cipher.algorithmBits = 128;
    Require(SSL_CIPHER_get_id_nid_postfix(&cipher) == 0x0300c02fULL);
}

void TestSslCipherVersion() {
    errno = 71;
    Require(std::strcmp(SSL_CIPHER_get_version_nid_disambig1_nid_postfix(nullptr), "(NONE)") == 0);
    Require(errno == 71);
    LibreSsl3Cipher cipher;
    std::memset(&cipher, 0xA5, sizeof(cipher));
    cipher.strengthBits = 256;
    cipher.algorithmBits = 128;
    const struct {
        std::uint64_t id;
        const char* version;
    } cases[] = {
        {0x03000035ULL, "TLSv1/SSLv3"},
        {0x0300c02fULL, "TLSv1/SSLv3"},
        {0x02ffffffULL, "TLSv1/SSLv3"},
        {0x02008000ULL, "TLSv1/SSLv3"},
        {0x00000000ULL, "TLSv1/SSLv3"},
        {0x01000000ULL, "TLSv1/SSLv3"},
        {0x103000035ULL, "TLSv1/SSLv3"},
        {0xffffffffffffffffULL, "TLSv1/SSLv3"},
    };
    for (const auto& testCase : cases) {
        cipher.id = testCase.id;
        LibreSsl3Cipher before;
        std::memcpy(&before, &cipher, sizeof(cipher));
        errno = 71;
        Require(std::strcmp(SSL_CIPHER_get_version_nid_disambig1_nid_postfix(&cipher), testCase.version) == 0);
        Require(errno == 71);
        Require(std::memcmp(&before, &cipher, sizeof(cipher)) == 0);
    }
    std::memset(&cipher, 0x5A, sizeof(cipher));
    cipher.id = 0x0300c02fULL;
    Require(std::strcmp(SSL_CIPHER_get_version_nid_disambig1_nid_postfix(&cipher), "TLSv1/SSLv3") == 0);
}

void TestSslCipherBits() {
    Require(SSL_CIPHER_get_bits_nid_disambig1_nid_postfix(nullptr, nullptr) == 0);
    LibreSsl3Cipher cipher;
    std::memset(&cipher, 0xA5, sizeof(cipher));
    cipher.strengthFlags = 0x1122334455667788ULL;
    cipher.extraFlags = 0x99AABBCCDDEEFF00ULL;
    cipher.algorithmBits = 128;
    for (const std::int32_t strength : {0, 1, 40, 128, 256, -1, std::numeric_limits<std::int32_t>::max(),
                                        std::numeric_limits<std::int32_t>::min()}) {
        cipher.strengthBits = strength;
        LibreSsl3Cipher before;
        std::memcpy(&before, &cipher, sizeof(cipher));
        std::int32_t algorithmBits = 0x7F7F7F7F;
        errno = 71;
        Require(SSL_CIPHER_get_bits_nid_disambig1_nid_postfix(&cipher, &algorithmBits) == strength);
        Require(errno == 71);
        Require(algorithmBits == 128);
        Require(std::memcmp(&before, &cipher, sizeof(cipher)) == 0);
        algorithmBits = 0x7F7F7F7F;
        Require(SSL_CIPHER_get_bits_nid_disambig1_nid_postfix(&cipher, nullptr) == strength);
        Require(algorithmBits == 0x7F7F7F7F);
    }
    for (const std::int32_t bits : {0, 1, 80, 128, 256, -1, std::numeric_limits<std::int32_t>::max(),
                                    std::numeric_limits<std::int32_t>::min()}) {
        cipher.algorithmBits = bits;
        std::int32_t algorithmBits = 0;
        Require(SSL_CIPHER_get_bits_nid_disambig1_nid_postfix(&cipher, &algorithmBits) == cipher.strengthBits);
        Require(algorithmBits == bits);
    }
    cipher.strengthBits = 256;
    cipher.algorithmBits = 128;
    std::int32_t algorithmBits = 0;
    Require(SSL_CIPHER_get_bits_nid_disambig1_nid_postfix(&cipher, &algorithmBits) == 256 && algorithmBits == 128);
    cipher.strengthBits = 256;
    cipher.algorithmBits = 128;
    Require(SSL_CIPHER_get_bits_nid_disambig1_nid_postfix(&cipher, &cipher.strengthBits) == 128);
    Require(cipher.strengthBits == 128);
    Require(cipher.algorithmBits == 128);
}

void TestSslCipherName() {
    Require(std::strcmp(SSL_CIPHER_get_name_nid_disambig1_nid_postfix(nullptr), "(NONE)") == 0);
    LibreSsl3Cipher cipher;
    std::memset(&cipher, 0xA5, sizeof(cipher));
    const char known[] = "ECDHE-RSA-AES256-GCM-SHA384";
    const char empty[] = "";
    cipher.name = known;
    LibreSsl3Cipher before;
    std::memcpy(&before, &cipher, sizeof(cipher));
    errno = 71;
    Require(SSL_CIPHER_get_name_nid_disambig1_nid_postfix(&cipher) == known);
    Require(errno == 71);
    Require(std::memcmp(&before, &cipher, sizeof(cipher)) == 0);
    cipher.name = empty;
    Require(SSL_CIPHER_get_name_nid_disambig1_nid_postfix(&cipher) == empty);
    Require(std::strcmp(SSL_CIPHER_get_name_nid_disambig1_nid_postfix(&cipher), "") == 0);
    cipher.name = nullptr;
    Require(SSL_CIPHER_get_name_nid_disambig1_nid_postfix(&cipher) == nullptr);
}

template<typename TAction>
void RequireRejected(TAction action, std::source_location location = std::source_location::current()) {
    errno = 71;
    bool rejected = false;
    try {
        action();
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    Require(rejected && errno == 71, location);
}

void TestGuestPointers() {
    auto* badEvpCipher = reinterpret_cast<const LibreSsl3EvpCipher*>(std::uintptr_t{0x10});
    auto* badSslCipher = reinterpret_cast<const LibreSsl3Cipher*>(std::uintptr_t{0x10});
    RequireRejected([&] { EVP_CIPHER_key_length_nid_postfix(nullptr); });
    RequireRejected([&] { EVP_CIPHER_iv_length_nid_postfix(nullptr); });
    RequireRejected([&] { EVP_CIPHER_block_size_nid_disambig1_nid_postfix(nullptr); });
    RequireRejected([&] { EVP_CIPHER_key_length_nid_postfix(badEvpCipher); });
    RequireRejected([&] { EVP_CIPHER_iv_length_nid_postfix(badEvpCipher); });
    RequireRejected([&] { EVP_CIPHER_block_size_nid_disambig1_nid_postfix(badEvpCipher); });
    RequireRejected([&] { SSL_CIPHER_get_id_nid_postfix(badSslCipher); });
    errno = 71;
    Require(std::strcmp(SSL_CIPHER_get_version_nid_disambig1_nid_postfix(badSslCipher), "TLSv1/SSLv3") == 0 && errno == 71);
    RequireRejected([&] { SSL_CIPHER_get_name_nid_disambig1_nid_postfix(badSslCipher); });
    RequireRejected([&] { SSL_CIPHER_get_bits_nid_disambig1_nid_postfix(badSslCipher, nullptr); });
    LibreSsl3Cipher cipher {};
    cipher.strengthBits = 256;
    cipher.algorithmBits = 128;
    auto* badOutput = reinterpret_cast<std::int32_t*>(std::uintptr_t{0x10});
    RequireRejected([&] { SSL_CIPHER_get_bits_nid_disambig1_nid_postfix(&cipher, badOutput); });
    errno = 71;
    Require(SSL_CIPHER_get_id_nid_postfix(nullptr) == 0 && errno == 71);
    Require(std::strcmp(SSL_CIPHER_get_version_nid_disambig1_nid_postfix(nullptr), "(NONE)") == 0 && errno == 71);
    Require(SSL_CIPHER_get_bits_nid_disambig1_nid_postfix(nullptr, badOutput) == 0 && errno == 71);
    RequireRejected([&] { SSL_CIPHER_get_name_nid_disambig1_nid_postfix(badSslCipher); });
    Require(std::strcmp(SSL_CIPHER_get_name_nid_disambig1_nid_postfix(nullptr), "(NONE)") == 0 && errno == 71);
}

}

int main() {
    TestKeyLength();
    TestIvLength();
    TestBlockSize();
    TestSslCipherId();
    TestSslCipherVersion();
    TestSslCipherBits();
    TestSslCipherName();
    TestGuestPointers();
    std::puts("LibreSSL3 EVP_CIPHER tests passed");
}
