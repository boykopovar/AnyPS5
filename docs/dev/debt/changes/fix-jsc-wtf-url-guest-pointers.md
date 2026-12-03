---
library: libSceJsc
section: Unknown function info
action: add
---
- [WTF URL, time, and StringBuilder guest pointer validation](../../../core/libs/prx/libSceJsc/src/WtfUrl.cpp) (libSceJsc) - console behavior for unreadable, guard-page, or wraparound guest `URL`, `StringImpl`, `StringView`, `TimeWithDynamicClockType`, `Seconds`, and `StringBuilder` pointers or inverted `URL` query offsets is unverified; invalid pointers and spans throw before dereferencing guest memory while preserving `errno`.
