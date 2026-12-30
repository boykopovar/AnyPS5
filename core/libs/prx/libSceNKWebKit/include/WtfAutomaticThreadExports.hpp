#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/WtfAutomaticThreadAbi.hpp"

extern "C" {

void APS5_VABI _ZN3WTF24AutomaticThreadConditionC1Ev(NKWebKit::WtfAbi::AutomaticThreadCondition* self);
void APS5_VABI _ZN3WTF24AutomaticThreadConditionC2Ev(NKWebKit::WtfAbi::AutomaticThreadCondition* self);
void APS5_VABI _ZN3WTF24AutomaticThreadConditionD1Ev(NKWebKit::WtfAbi::AutomaticThreadCondition* self);
void APS5_VABI _ZN3WTF24AutomaticThreadConditionD2Ev(NKWebKit::WtfAbi::AutomaticThreadCondition* self);
void APS5_VABI _ZN3WTF24AutomaticThreadCondition9notifyOneERKNS_14AbstractLockerE(NKWebKit::WtfAbi::AutomaticThreadCondition* self, const NKWebKit::WtfAbi::LockHolder* locker);
void APS5_VABI _ZN3WTF24AutomaticThreadCondition9notifyAllERKNS_14AbstractLockerE(NKWebKit::WtfAbi::AutomaticThreadCondition* self, const NKWebKit::WtfAbi::LockHolder* locker);
void APS5_VABI _ZN3WTF24AutomaticThreadCondition4waitERNS_4LockE(NKWebKit::WtfAbi::AutomaticThreadCondition* self, NKWebKit::WtfAbi::Lock* lock);
bool APS5_VABI _ZN3WTF24AutomaticThreadCondition7waitForERNS_4LockENS_7SecondsE(NKWebKit::WtfAbi::AutomaticThreadCondition* self, NKWebKit::WtfAbi::Lock* lock, double seconds);
void APS5_VABI _ZN3WTF15AutomaticThreadD0Ev(NKWebKit::WtfAbi::AutomaticThread* self);
void APS5_VABI _ZN3WTF15AutomaticThreadD1Ev(NKWebKit::WtfAbi::AutomaticThread* self);
void APS5_VABI _ZN3WTF15AutomaticThreadD2Ev(NKWebKit::WtfAbi::AutomaticThread* self);
bool APS5_VABI _ZN3WTF15AutomaticThread7tryStopERKNS_14AbstractLockerE(NKWebKit::WtfAbi::AutomaticThread* self, const NKWebKit::WtfAbi::LockHolder* locker);
bool APS5_VABI _ZN3WTF15AutomaticThread9isWaitingERKNS_14AbstractLockerE(NKWebKit::WtfAbi::AutomaticThread* self, const NKWebKit::WtfAbi::LockHolder* locker);
bool APS5_VABI _ZN3WTF15AutomaticThread6notifyERKNS_14AbstractLockerE(NKWebKit::WtfAbi::AutomaticThread* self, const NKWebKit::WtfAbi::LockHolder* locker);
void APS5_VABI _ZN3WTF15AutomaticThread4joinEv(NKWebKit::WtfAbi::AutomaticThread* self);
void APS5_VABI _ZN3WTF15AutomaticThread5startERKNS_14AbstractLockerE(NKWebKit::WtfAbi::AutomaticThread* self, const NKWebKit::WtfAbi::LockHolder* locker);
bool APS5_VABI _ZNK3WTF15AutomaticThread19hasUnderlyingThreadERKNS_14AbstractLockerE(const NKWebKit::WtfAbi::AutomaticThread* self, const NKWebKit::WtfAbi::LockHolder* locker);
const char* APS5_VABI _ZNK3WTF15AutomaticThread4nameEv(const NKWebKit::WtfAbi::AutomaticThread* self);

}
