# libSceJsc

## add Functional

- [WTF::Persistence::Coder guest pointer validation](../../../core/libs/prx/libSceJsc/src/WtfSha1.cpp) (libSceJsc) - `Coder<SHA1::Digest>::decode`, `Coder<SHA1::Digest>::encode`, `Coder<CString>::decode` and `Coder<String>::decode` read and write guest `Decoder`, `Encoder`, digest, payload and return storage through fault-safe guest copies; unreadable, unwritable or overflowing spans throw `std::invalid_argument` while preserving `errno`, avoiding allocation before input/output preflight and rolling back allocated buffers on failure where WebKit faults. Closes when: console behavior on invalid pointers is measured.
