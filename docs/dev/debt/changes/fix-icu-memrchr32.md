# libSceIcu

## add Functional

- [UTF-16 reverse memory search](../../../core/libs/prx/libSceIcu/Tokenize.cpp): console fault behavior is unverified. `u_memrchr32` follows the pinned ICU 78.1 backward search, including standalone surrogates and supplementary pairs. An unreadable page raises a guest fault when a search must read it. A match found in readable memory succeeds without reading an earlier page.
