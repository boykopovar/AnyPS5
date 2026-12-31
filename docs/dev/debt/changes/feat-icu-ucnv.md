# libSceIcu

## add Functional

- [Converters](../../../core/libs/prx/libSceIcu/Converter.cpp) are unverified on a console and open only what ICU 78.1 builds without conversion tables: the UTF-8/16/32 forms, UTF-7, CESU-8, IMAP-mailbox-name, SCSU, BOCU-1, ISCII, ISO-8859-1 and US-ASCII. Their aliases open too (`latin1`, `utf8`, `ascii`) because the build carries the alias table, and `ucnv_getCCSID` returns what ICU returns with success: 0 for UTF-7 and IMAP-mailbox-name, 4902 for ISCII,version=0. Table charsets (`cp1252`, `Shift_JIS`), HZ, ISO-2022, LMBCS and compound text need data files this build lacks; the exports throw where ICU reports `U_FILE_ACCESS_ERROR` or `U_MISSING_RESOURCE_ERROR`, for a null (default) name and for a non-ASCII `ucnv_openU` name. Behaviour is ICU 78.1's: `UBool` results are 0 or 1. The callback getters and the `ucnv_cb*` writers except `ucnv_cbFromUWriteSub` throw. The source and target ranges go to ICU unchecked. Closes when: compared with the console and the converter data is available.

## remove | `ucnv_close` | `JTIHqYZFMQE` |

## remove | `ucnv_convertEx` | `lPKKDtEmEgM` |

## remove | `ucnv_fromUnicode` | `6ZIjQAWKeRs` |

## remove | `ucnv_getName` | `7pCOClUrUmM` |

## remove | `ucnv_open` | `AKenFQbXGE0` |

## remove | `ucnv_reset` | `5O8bmW45o0U` |

## remove | `ucnv_setFallback` | `iEe61PaW1pg` |

## remove | `ucnv_setSubstChars` | `Ku0Rs703XaI` |

## remove | `ucnv_toUChars` | `LvSzmTZ0Mss` |

## remove | `ucnv_toUnicode` | `O1eMKYxVlTs` |
