# libSceLibreSsl3

## add Functional

- [ASN1_STRING_to_UTF8](../../../core/libs/prx/libSceLibreSsl3/src/Asn1.cpp) (libSceLibreSsl3) - nothing is checked on the console. On the 24-byte `Asn1String` it reads `length` at offset 0, `type` at offset 4 and `data` at offset 8, reads `length` bytes at `data`, and writes one host pointer to `*output`. It writes no guest string. A type other than 12, 19, 20, 22, 23, 24, 26, 28 or 30, a null output or string, an odd two-byte length, an odd four-byte length and a bad character answer -1 and keep `errno`. A null output returns before the string is read, as in LibreSSL 4.0.0. A null data with a negative or positive length and an unreadable string or string data throw `std::invalid_argument`. An unwritable output pointer throws a not-implemented `std::runtime_error`. Closes when: compared with the console.
