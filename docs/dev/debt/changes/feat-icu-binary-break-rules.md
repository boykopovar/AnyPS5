# libSceIcu

## add Functional

- [Binary break rules](../../../core/libs/prx/libSceIcu/BreakBinaryRules.cpp) follow the bundled ICU 78.1 format. The iterator borrows the caller's rule and text storage, which must stay alive and unchanged while the iterator or any clone uses it. The bridge checks guest memory and the rule section bounds. ICU consumes the compiled tables. Compatibility with PS5 rule files and console behavior for invalid pointers or malformed internal tables have not been verified.
