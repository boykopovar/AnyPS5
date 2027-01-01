#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <stdexcept>

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL3 X509_EXTENSION accessors check failed at line %u\n", location.line());
    std::abort();
}

template <typename Call>
void Rejects(Call call) {
    bool rejected = false;
    try {
        call();
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    Require(rejected);
}

}

int main() {
    const auto* bad = reinterpret_cast<const LibreSsl3X509Extension*>(std::uintptr_t{0x10});

    Require(X509_EXTENSION_get_object_nid_disambig1_nid_postfix(nullptr) == nullptr);
    Require(X509_EXTENSION_get_data_nid_disambig1_nid_postfix(nullptr) == nullptr);
    Require(X509_EXTENSION_get_critical_nid_disambig1_nid_postfix(nullptr) == 0);

    LibreSslAsn1Object object{};
    Asn1String value{};
    LibreSsl3X509Extension extension{};
    extension.object = &object;
    extension.value = &value;

    extension.critical = 1;
    Require(X509_EXTENSION_get_object_nid_disambig1_nid_postfix(&extension) == &object);
    Require(X509_EXTENSION_get_data_nid_disambig1_nid_postfix(&extension) == &value);
    Require(X509_EXTENSION_get_critical_nid_disambig1_nid_postfix(&extension) == 1);

    extension.critical = 0;
    Require(X509_EXTENSION_get_critical_nid_disambig1_nid_postfix(&extension) == 0);

    extension.critical = 7;
    Require(X509_EXTENSION_get_critical_nid_disambig1_nid_postfix(&extension) == 1);

    extension.critical = -3;
    Require(X509_EXTENSION_get_critical_nid_disambig1_nid_postfix(&extension) == 0);

    extension.object = nullptr;
    extension.value = nullptr;
    Require(X509_EXTENSION_get_object_nid_disambig1_nid_postfix(&extension) == nullptr);
    Require(X509_EXTENSION_get_data_nid_disambig1_nid_postfix(&extension) == nullptr);

    errno = EINVAL;
    Rejects([&] { X509_EXTENSION_get_object_nid_disambig1_nid_postfix(bad); });
    Require(errno == EINVAL);
    Rejects([&] { X509_EXTENSION_get_data_nid_disambig1_nid_postfix(bad); });
    Require(errno == EINVAL);
    Rejects([&] { X509_EXTENSION_get_critical_nid_disambig1_nid_postfix(bad); });
    Require(errno == EINVAL);
}
