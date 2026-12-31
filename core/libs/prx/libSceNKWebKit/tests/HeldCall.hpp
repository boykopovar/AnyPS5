#pragma once

#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"

#include <future>
#include <thread>

class HeldCall {
public:
    void Hold() {
        if (_ZN3WTF13isMainRunLoopEv() || isHeld) return;
        isHeld = true;
        begun.set_value();
        mayReturn.get_future().wait();
    }

    template <typename TCall, typename TWhileHeld>
    [[nodiscard]] bool Run(TCall&& call, TWhileHeld&& whileHeld) {
        caller = std::thread([&] {
            call();
            if (!isHeld) begun.set_value();
        });
        begun.get_future().wait();
        if (isHeld) whileHeld();
        Return();
        return isHeld;
    }

    void Return() {
        if (!caller.joinable()) return;
        if (isHeld) mayReturn.set_value();
        caller.join();
    }

private:
    std::thread caller;
    std::promise<void> begun;
    std::promise<void> mayReturn;
    bool isHeld = false;
};
