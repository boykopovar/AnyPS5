#include "prx/libSceLibreSsl/include/Error.hpp"
#include "prx/libSceLibreSsl/libSceLibreSsl.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"

#include "X509Derivation.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

constexpr int LineLength = 64;
constexpr char Base64Alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

const char* const Function = "PEM_write_bio_X509";

std::string Encode(const unsigned char* data, std::size_t length) {
    std::string text;
    text.reserve((length + 2) / 3 * 4);
    for (std::size_t offset = 0; offset < length; offset += 3) {
        const std::size_t remaining = length - offset;
        const std::uint32_t first = data[offset];
        const std::uint32_t second = remaining > 1 ? data[offset + 1] : 0;
        const std::uint32_t third = remaining > 2 ? data[offset + 2] : 0;
        const std::uint32_t value = (first << 16) | (second << 8) | third;
        text.push_back(Base64Alphabet[(value >> 18) & 0x3f]);
        text.push_back(Base64Alphabet[(value >> 12) & 0x3f]);
        text.push_back(remaining > 1 ? Base64Alphabet[(value >> 6) & 0x3f] : '=');
        text.push_back(remaining > 2 ? Base64Alphabet[value & 0x3f] : '=');
    }
    return text;
}

std::string Wrap(const std::string& text) {
    std::string wrapped;
    for (std::size_t offset = 0; offset < text.size(); offset += LineLength) {
        const std::size_t count = text.size() - offset < static_cast<std::size_t>(LineLength) ? text.size() - offset : static_cast<std::size_t>(LineLength);
        wrapped.append(text, offset, count);
        wrapped.push_back('\n');
    }

    return wrapped;
}

}

extern "C" {

int APS5_VABI PEM_write_bio_X509_nid_postfix(LibreSsl::Bio* bio, LibreSslX509* certificate) {
    if (!bio) throw std::invalid_argument(std::string(Function) + ": null BIO");
    if (!certificate) throw std::invalid_argument(std::string(Function) + ": null certificate");
    const std::vector<unsigned char> der = LibreSsl::FullCertificateDer(certificate, Function);
    if (der.empty()) NotImplemented_nid_no_patch("PEM_write_bio_X509: a certificate without a cached TBSCertificate");
    std::string text("-----BEGIN CERTIFICATE-----\n");
    text += Wrap(Encode(der.data(), der.size()));
    text += "-----END CERTIFICATE-----\n";
    auto* buffer = static_cast<char*>(malloc_nid_postfix(text.size()));
    if (!buffer) {
        LibreSslPutError_nid_no_patch(9, 0xfff, 65, __FILE__, __LINE__);
        return 0;
    }
    std::memcpy(buffer, text.data(), text.size());
    const int result = LibreSslBioWrite_nid_no_patch(bio, buffer, static_cast<int>(text.size()));
    free_nid_postfix(buffer);
    if (result == static_cast<int>(text.size())) return 1;
    LibreSslPutError_nid_no_patch(9, 0xfff, 7, __FILE__, __LINE__);
    return 0;
}

}
