# libwebrtc

## add Public source implementations

- [rtc::Thread constructors taking a unique_ptr](../../../core/libs/prx/libwebrtc/src/Thread.cpp) (libwebrtc) - the guest parameter layout and virtual dispatch have not been checked on a console. As in [M134 thread.cc](https://webrtc.googlesource.com/src/+/8d78f5de6c27b2c793039989ea381f1428fb0100/rtc_base/thread.cc#315), the one-argument form first moves the indirect unique_ptr argument into a temporary. The bool overload attaches the queue before taking the server. The existing thread model keeps the owner in host state, skips naming and the manager list, and calls the server's deleting destructor in slot 1 after queue teardown. Invalid owners, missing methods and construction over a registered thread throw. If attachment throws, the bool overload leaves its argument intact, while the delegating constructor deletes the temporary's server. Closes when: compared with the console.
