#pragma once

struct sockaddr_storage;

namespace GuestSceNetTest {
using ReceivePeerOverride = void (*)(sockaddr_storage& peer);
void SetReceivePeerOverrideForTests_nid_no_patch(ReceivePeerOverride override) noexcept;
}
