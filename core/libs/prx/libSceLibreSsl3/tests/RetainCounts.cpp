#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl3/include/Ssl.hpp"
#include "prx/libSceLibreSsl/include/Bio.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <source_location>
#include <stdexcept>

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL3 retain count check failed at line %u\n", location.line());
    std::abort();
}

template<typename TAction>
void RequireInvalidArgument(TAction action, std::source_location location = std::source_location::current()) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    Require(false, location);
}

template<typename TAction>
void RequireOverflow(TAction action, std::source_location location = std::source_location::current()) {
    try {
        action();
    } catch (const std::overflow_error&) {
        return;
    }
    Require(false, location);
}

template<typename TObject, typename TField, typename TAction>
void CheckRetain(TObject& object, TField TObject::* field, TAction action) {
    object.*field = 1;
    Require(action(&object) == 1);
    Require(object.*field == 2);
    object.*field = 0;
    Require(action(&object) == 0);
    Require(object.*field == 1);
    object.*field = -5;
    Require(action(&object) == 0);
    Require(object.*field == -4);
    object.*field = std::numeric_limits<std::int32_t>::max();
    RequireOverflow([&] { action(&object); });
    Require(object.*field == std::numeric_limits<std::int32_t>::max());
    RequireInvalidArgument([&] { action(nullptr); });
}

}

int main() {
    LibreSsl3EcKey ecKey{};
    CheckRetain(ecKey, &LibreSsl3EcKey::references, EC_KEY_up_ref_nid_postfix);

    LibreSsl::Bio bio{};
    CheckRetain(bio, &LibreSsl::Bio::references, BIO_up_ref_nid_postfix);

    LibreSslCtx context{};
    CheckRetain(context, &LibreSslCtx::references, SSL_CTX_up_ref_nid_postfix);

    LibreSsl3SslSession session{};
    CheckRetain(session, &LibreSsl3SslSession::references, SSL_SESSION_up_ref_nid_postfix);

    LibreSslSsl ssl{};
    CheckRetain(ssl, &LibreSslSsl::references, SSL_up_ref_nid_postfix);

    std::puts("LibreSSL3 retain count tests passed");
}
