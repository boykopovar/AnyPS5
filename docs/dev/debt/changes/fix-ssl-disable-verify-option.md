# libSceSsl

## add Unknown function info

- [sceSslDisableVerifyOption 0x2000](../../../core/libs/prx/libSceSsl/Export.cpp) (libSceSsl) - this build accepts bit 0x2000 and ignores it, although a PS5 on system software 13.40 returned `SSL_ERROR_INVALID_VALUE` for bits outside 0x3F to a payload. Gran Turismo 7 (PPSA01317) disables 0x2018 on each connection and never calls `sceSslConnect` when that fails. What the bit means and what a console returns to a title process are unknown. `sceSslEnableVerifyOption` still refuses it.
