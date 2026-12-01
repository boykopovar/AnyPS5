# libSceLibcInternal

## remove `xdHqQoggdfo` |

## remove `f1ZGLUnQGgo` |

## remove `1LvbNeZZJ-o` |

## remove `CDm+TUClE7E` |

## remove `TEtyeXjcZ0w` |

## remove `yIn4l8OO1zA` |

## remove `1eVdDzPtzD4` |

## remove `1TaQLyPDJEY` |

## remove [_ZNKSt7num_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE5_FputES3_RSt8ios_basecPKcmmmm]

## remove [_ZNKSt7num_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE5_FputES3_RSt8ios_basewPKcmmmm]

## remove [_ZNSt10filesystem11_EquivalentEPKcS1_]

## add Functional

- [numpunct<char> and num_put<wchar_t>(size_t) constructors](../../../core/libs/prx/libSceLibcInternal/NumpunctConstruction.cpp) (libSceLibcInternal, NIDs `1LvbNeZZJ-o`, `CDm+TUClE7E`, `TEtyeXjcZ0w`, `yIn4l8OO1zA`, `1eVdDzPtzD4`, `xdHqQoggdfo`, `f1ZGLUnQGgo`) - the five `numpunct<char>` exports forward to libc's implementation of the same names, so they share its gaps; the two [`num_put<wchar_t>(size_t)`](../../../core/libs/prx/libSceLibcInternal/NumPutField.cpp) constructors set the vtable and reference count as its `_Locinfo` constructor does, Dinkumware's `_Init` being empty for `num_put`. Not compared with the console module.
- [std::locale::_Setgloballocale](../../../core/libs/prx/libSceLibcInternal/LocaleGlobal.cpp) (libSceLibcInternal, NID `1TaQLyPDJEY`) - stores the pointer as given, null included, as the global locale `std::locale::_Getgloballocale` returns, as Dinkumware's [crt.vc12 `locale0.cpp`](https://github.com/ganboing/crt.vc12/blob/f1d47126bf13d1c9dccaa6c53b72217fd0474968/src/locale0.cpp#L95-L109) does. The cleanup that version registers on first use, which deletes the global locale at exit, is not reproduced, and its `locale::_Init` rebuilds the C locale when the global is null where libc's `_Init` returns the null, so a later `std::locale()` gets a null `_Locimp` and a later `std::locale::global` throws `std::runtime_error` instead of installing its argument. Not measured on a console.
- [num_put<char> and num_put<wchar_t> _Fput with four sizes](../../../core/libs/prx/libSceLibcInternal/NumFacetExtensions.cpp) (libSceLibcInternal, NIDs `mNk6FfI8T7I` and `B6JXVOMDdlw`) - not measured on a console. They run microsoft/STL's one-size `_Fput` after inserting the before-point, after-point and trailing zeros where Dinkumware V6.00's four-size `_Fput` in [crt.vc12 `xlocnum`](https://github.com/ganboing/crt.vc12/blob/f1d47126bf13d1c9dccaa6c53b72217fd0474968/src/xlocnum#L1371-L1457) does, which also groups a field with no decimal point such as `inf`; the zero is widened with the range `do_widen`, not the single-character one. The point and exponent offsets are taken from the NUL-terminated buffer, so a buffer with no NUL within `count + 1` bytes, or an unreadable one, throws `std::invalid_argument`, and an insert offset beyond the text throws `std::out_of_range`. A locale without `ctype` widens as the classic one; one without `numpunct` uses no grouping and `.`.
- [filesystem::_Equivalent](../../../core/libs/prx/libSceLibcInternal/FilesystemEquivalent.cpp) (libSceLibcInternal, NID `XD9FmX1mavU`) - no module was read and no console measured. Its -1/0/1 result follows Dinkumware's [crt.vc12 `filesys.h`](https://github.com/ganboing/crt.vc12/blob/f1d47126bf13d1c9dccaa6c53b72217fd0474968/src/filesys.h#L432-L521) (-1 when neither name resolves, 0 when one does not or they differ, 1 for the same file). File identity is `stat`'s device and inode, following symbolic links; that is not from the cited source, whose `CreateFile` without `FILE_FLAG_BACKUP_SEMANTICS` fails on directories, so two names of one directory give 1 here where the cited code gives -1. The guest inode is 32 bits, so distinct files whose inodes agree in their low 32 bits compare equal.
