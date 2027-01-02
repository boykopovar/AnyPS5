# libSceLibreSsl3

## add ENGINE stubs
- [ENGINE_ctrl_cmd, ENGINE_finish, ENGINE_free, ENGINE_get_id, ENGINE_init, ENGINE_load_private_key and ENGINE_set_default](../../../core/libs/prx/libSceLibreSsl3/src/Engine.cpp) (libSceLibreSsl3) - nothing is checked on the console. They follow [LibreSSL 4.0.0 `engine_stubs.c`](https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/engine/engine_stubs.c): every argument is ignored, the integer exports return 0, `ENGINE_load_private_key` returns null, `ENGINE_get_id` returns an empty host string and nothing is queued. `ENGINE_ctrl`, `ENGINE_get_first` and `ENGINE_get_next`, which the 4.0.0 stubs do not define, still reach libSceLibreSsl. Closes when: compared with the console.
