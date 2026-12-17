# libc

## add Functional

- [std::basic_stringbuf<char>::str](../../../core/libs/prx/libc/src/LibcxxStringbuf.cpp) (libc) - when the guest makes the result pages or the stream's highWater field unwritable or unreadable between the preflight and the copy, a rejected publication can leave a partially written result or high water mark; the previous bytes are restored best-effort, and the string allocation is retained when the restore fails so a torn result cannot point at freed storage. Closes when: the copy backend can publish a multi-word result atomically.
