# libSceIcu

## add Functional

- [`UnicodeSet::applyPropertyAlias`](../../../core/libs/prx/libSceIcu/UnicodeSetObject.cpp) forwards to bundled ICU 78.1 with its Unicode 17.0 property and character-name tables, whereas the 3.20 `icu_68` module uses ICU 68.2 (Unicode 13.0): code point memberships follow Unicode 17.0, and post-68.2 properties/values such as `Identifier_Type` and `Basic_Emoji`–`RGI_Emoji` succeed instead of returning `U_ILLEGAL_ARGUMENT_ERROR`. `Name`/`na` uses the embedded `unames.icu` from the pinned ICU submodule. Frozen sets and failing incoming statuses return without changing the set or status, matching ICU 68.2 and 78.1; null or inaccessible arguments throw `std::invalid_argument`. Unverified on a console. Closes when: compared with the console.
