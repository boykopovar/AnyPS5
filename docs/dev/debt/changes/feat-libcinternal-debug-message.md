# libSceLibcInternal

## remove | `_ZSt14_Debug_messagePKcS0_j` | `Zn44KZgJtWY` |

## add Functional

- [std::_Debug_message](../../../core/libs/prx/libSceLibcInternal/InventoryExports.cpp) (libSceLibcInternal, NID `Zn44KZgJtWY`) follows the [PPSA21564 static analysis](https://github.com/boykopovar/AnyPS5/pull/25573) and the [retail review at 0x81f30](https://github.com/boykopovar/AnyPS5/pull/25573#pullrequestreview-6013252316). It flushes guest streams, writes `file(line) : error : message` and a newline to the fixed standard error stream, then aborts. [std::_Throw](https://github.com/boykopovar/AnyPS5/pull/23987) uses this path with `what()` as the file, line zero and `exception` as the message. Separate checked guest `fputs` calls can interleave with concurrent writes. A null or unreadable file or message encountered by `fputs` calls `GuestFault_nid_no_patch`. Invalid inputs and console execution are unverified.
