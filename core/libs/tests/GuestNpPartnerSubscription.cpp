#include "prx/libSceNpPartnerSubscription/libSceNpPartnerSubscription.hpp"

#include <cstdint>
#include <cstdlib>

namespace {

constexpr int ErrorNotInitialized = static_cast<int>(0x819D2001u);

void Require(bool value) {
    if (!value) std::abort();
}

}

int main() {
    Require(sceNpPartnerSubscriptionTerminate() == ErrorNotInitialized);
    Require(sceNpPartnerSubscriptionInitialize() == 0);
    Require(sceNpPartnerSubscriptionInitialize() == 0);
    Require(sceNpPartnerSubscriptionTerminate() == 0);
    Require(sceNpPartnerSubscriptionTerminate() == 0);
    return 0;
}
