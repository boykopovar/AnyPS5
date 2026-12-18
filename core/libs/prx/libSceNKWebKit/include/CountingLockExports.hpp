#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/CountingLockAbi.hpp"

extern "C" {

void APS5_VABI _ZN3WTF12CountingLock8lockSlowEv(NKWebKit::WtfAbi::CountingLock* self);
void APS5_VABI _ZN3WTF12CountingLock10unlockSlowEv(NKWebKit::WtfAbi::CountingLock* self);

}
