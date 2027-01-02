# libSceLibcInternal

## change [Call-once invalid memory]

- [Call-once invalid memory](../../../core/libs/prx/libSceLibcInternal/CallOnce.cpp) calls `GuestFault_nid_no_patch` for an inaccessible flag read or write and for a null callback when the flag is zero, because the SDK module dereferences these inputs. The final flag write remains after the callback, so a read-only zero flag does not prevent callback side effects. Invalid executable callback addresses, guest cancellation, and host mutex-initialization failures are not modeled as console faults or SDK abort paths. Closes when guest fault delivery and cancellation semantics are established.

## change [Call-once target dispatch]

- [Call-once target dispatch](../../../core/libs/prx/libSceLibcInternal/CallOnce.cpp) has no console-run or newer-firmware verification. `_Do_call` follows `libc.prx`, SDK 10.00, at `0x15e94` and `0x15e97`: read the target's vtable pointer and invoke its first function with the original target as `this`. `target/include/mutex:605`, SDK 10.00, declares a void return and one target pointer. Inaccessible target or table memory and a null function pointer call `GuestFault_nid_no_patch`, because the module reads both pointers and calls the function without a check; invalid executable addresses are not modeled as console faults. Closes when verified on a console with guest fault delivery.
