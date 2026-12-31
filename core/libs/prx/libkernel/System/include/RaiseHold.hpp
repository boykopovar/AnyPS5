#ifndef CORE_LIBS_PRX_LIBKERNEL_SYSTEM_RAISEHOLD_HPP
#define CORE_LIBS_PRX_LIBKERNEL_SYSTEM_RAISEHOLD_HPP

#include <type_traits>

struct PthreadPrivate;

constexpr int RaisedSignal = 30;

bool HoldRaisedException(PthreadPrivate& thread);
#ifdef _WIN32
bool HoldBlockedDelivery();
#endif
bool TakeUnblockedRaise();
bool RunRaiseHandler(void (*run)(void*), void* argument);
template <typename Call>
bool RunRaiseHandler(Call&& call) {
    using Function = std::remove_reference_t<Call>;
    return RunRaiseHandler([](void* argument) { (*static_cast<Function*>(argument))(); }, &call);
}
void DeliverHeldException(int guest);

#endif
