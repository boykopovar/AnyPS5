# libSceLibreSsl3

## add Functional

- [SSL_CIPHER_get_bits](../../../core/libs/prx/libSceLibreSsl3/src/Cipher.cpp) (libSceLibreSsl3) - nothing is checked on the console. It reads `strength_bits` and `alg_bits` at offsets 80 and 84 of the 88-byte `LibreSsl3Cipher` layout, which is the layout of the parent cipher objects that `SSL_get_current_cipher` forwards. It writes `algorithm_bits` first and reads `strength_bits` after the write, so an output that aliases the strength field gets the parent answer. A null cipher returns 0, as LibreSSL does. An unreadable cipher or an unwritable output pointer throws. LibreSSL 4.0.0 uses an 80-byte `SSL_CIPHER` with the same fields at offsets 72 and 76, so a console layout difference is not handled. Closes when: compared with the console.
