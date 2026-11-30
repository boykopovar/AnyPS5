#pragma once

#include "SceTypes.hpp"

#include <cstddef>
#include <cstdint>

extern "C" {

bool APS5_VABI _ZN3WTF15AutomaticThread9isWaitingERKNS_14AbstractLockerE(const void* self, const void*);
void APS5_VABI _ZN3WTF24AutomaticThreadConditionC1Ev(void* self);
void APS5_VABI _ZN3WTF24AutomaticThreadConditionC2Ev(void* self);
void APS5_VABI _ZN3WTF10StringView16GraphemeClusters8IteratorC1EOS2_(void* self, void* other);
void APS5_VABI _ZN3WTF10StringView16GraphemeClusters8IteratorC2EOS2_(void* self, void* other);

}
