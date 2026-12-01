# libSceLibcInternal

## remove `xdHqQoggdfo` |

## remove `f1ZGLUnQGgo` |

## remove `1LvbNeZZJ-o` |

## remove `CDm+TUClE7E` |

## remove `TEtyeXjcZ0w` |

## remove `yIn4l8OO1zA` |

## remove `1eVdDzPtzD4` |

## remove `1TaQLyPDJEY` |

## remove `qEob3o53s2M` |

## remove [_ZNSt8numpunctIcED2Ev]

## remove [_ZNSt8numpunctIcED0Ev]

## remove [_ZNKSt7num_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE5_FputES3_RSt8ios_basecPKcmmmm]

## remove [_ZNKSt7num_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE5_FputES3_RSt8ios_basewPKcmmmm]

## remove [_ZNSt10filesystem11_EquivalentEPKcS1_]

## add Functional

- [numpunct<char> constructors, _Init and destructors](../../../core/libs/prx/libSceLibcInternal/NumpunctConstruction.cpp) (libSceLibcInternal, NIDs `1LvbNeZZJ-o`, `CDm+TUClE7E`, `TEtyeXjcZ0w`, `yIn4l8OO1zA`, `1eVdDzPtzD4`, `qEob3o53s2M`, `xFva4yxsVW8`, `Lf6h5krl2fA`) - forward to libc's implementation of the same names, so they share its gaps: `_Init` allocates the grouping, false and true names and the three destructors free them. This library's `_Tidy` (`fFnht9SPed8`) stays the bare `ret` of firmware 13.42 (see Empty facet and exception members), so a direct call leaves those buffers allocated. That `ret`, like the bare `D1` of the other facets, suggests the module's `numpunct<char>` may own no buffers; its constructors, `_Init` and destructors were not read.
- [num_put<wchar_t>(size_t) constructors](../../../core/libs/prx/libSceLibcInternal/NumPutField.cpp) (libSceLibcInternal, NIDs `xdHqQoggdfo`, `f1ZGLUnQGgo`) - set the vtable and reference count as its `_Locinfo` constructor does, Dinkumware's `_Init` being empty for `num_put`. Not compared with the console module.
- [std::locale::_Setgloballocale](../../../core/libs/prx/libSceLibcInternal/LocaleGlobal.cpp) (libSceLibcInternal, NID `1TaQLyPDJEY`) - stores the pointer as given, null included, as the global locale `std::locale::_Getgloballocale` returns, as Dinkumware's [crt.vc12 `locale0.cpp`](https://github.com/ganboing/crt.vc12/blob/f1d47126bf13d1c9dccaa6c53b72217fd0474968/src/locale0.cpp#L95-L109) does. The cleanup that version registers on first use, which deletes the global locale at exit, is not reproduced. After a null global, libc's `locale::_Init`, `locale::global` and facet lookups reinstall libc's classic locale as the global; that version's [`_Init`](https://github.com/ganboing/crt.vc12/blob/f1d47126bf13d1c9dccaa6c53b72217fd0474968/src/locale0.cpp#L144-L169) builds a new C `_Locimp` and makes it the classic locale too, so here `locale::classic()` keeps its object. Not measured on a console.
- [num_put<char> and num_put<wchar_t> _Fput with four sizes](../../../core/libs/prx/libSceLibcInternal/NumFacetExtensions.cpp) (libSceLibcInternal, NIDs `mNk6FfI8T7I` and `B6JXVOMDdlw`) - not measured on a console. They run microsoft/STL's one-size `_Fput` after inserting the before-point, after-point and trailing zeros where Dinkumware V6.00's four-size `_Fput` in [crt.vc12 `xlocnum`](https://github.com/ganboing/crt.vc12/blob/f1d47126bf13d1c9dccaa6c53b72217fd0474968/src/xlocnum#L1371-L1457) does, which also groups a field with no decimal point such as `inf`; the zero is widened with the range `do_widen`, not the single-character one. The point and exponent offsets are taken from the NUL-terminated buffer, so a buffer with no NUL within `count + 1` bytes, or an unreadable one, throws `std::invalid_argument`, and an insert offset beyond the text throws `std::out_of_range`. A locale without `ctype` widens as the classic one; one without `numpunct` uses no grouping and `.`.
- [filesystem::_Equivalent](../../../core/libs/prx/libSceLibcInternal/FilesystemEquivalent.cpp) (libSceLibcInternal, NID `XD9FmX1mavU`) - no module was read and no console measured. Its -1/0/1 result follows Dinkumware's [crt.vc12 `filesys.h`](https://github.com/ganboing/crt.vc12/blob/f1d47126bf13d1c9dccaa6c53b72217fd0474968/src/filesys.h#L432-L521) (-1 when neither name resolves, 0 when one does not or they differ, 1 for the same file). A name resolves when `stat` succeeds on it, following symbolic links, so two names of one directory give 1 here where the cited `CreateFile` without `FILE_FLAG_BACKUP_SEMANTICS` fails. Identity is the host's, not the 32-bit guest inode: device and inode on Unix; on Windows the volume serial number and 64-bit file index the cited code compares, which ReFS, with 128-bit file IDs, does not guarantee unique; the archive entry for a file read from app0.zar.
