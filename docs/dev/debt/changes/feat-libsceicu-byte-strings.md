# libSceIcu

## add Functional

- [icu::CharString, icu::MaybeStackArray<char, 40>, icu::StringPiece, icu::ByteSinkUtil, icu::Appendable and the icu::ByteSink classes](../../../core/libs/prx/libSceIcu/ByteStringObjects.cpp) (libSceIcu) follow the ICU 68.2 source and object layout and are not measured on a console. The file separator is assumed to be `/` with no alternative, as in ICU's POSIX configuration. The virtual tables have no RTTI record, and calling the abstract `ByteSink::Append` calls `GuestFault_nid_no_patch`, as does an object, text, callback or result that cannot be used.
