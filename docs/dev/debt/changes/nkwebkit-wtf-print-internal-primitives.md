# libSceNKWebKit

## add Functional

- [WTF::printInternal for const char*, String, CString, bool, the integer types, float, double and RawPointer, and WTF::dumpCharacter](../../../core/libs/prx/libSceNKWebKit/src/WtfStringDump.cpp) (libSceNKWebKit) - not compared with a console module. Each passes its value to the stream's `vprintf` slot with the format of the pinned [PrintStream.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/PrintStream.cpp#L71-L216): `%s`, `%d` and `%u` (the char and short types widened to int), `%ld`, `%lu`, `%lld`, `%llu`, `%lf` (float widened to double), `%p` and `%c`. `CString` passes its data pointer unread. `String` prints the lenient UTF-8 of its copied characters, as the `StringImpl*` overload does. `bool` prints `true` or `false` on the stream the `begin` slot returns, then calls `end`, as `out.print(boolForPrinting(value))` does. Closes when: compared with a console module.

## remove | `_ZN3WTF13dumpCharacterERNS_11PrintStreamEc` | `rpsD9ynfjc0` |

## remove | `_ZN3WTF13printInternalERNS_11PrintStreamENS_10RawPointerE` | `bwThPa6WtDc` |

## remove | `_ZN3WTF13printInternalERNS_11PrintStreamEPKc` | `P-HGfOZxkgU` |

## remove | `_ZN3WTF13printInternalERNS_11PrintStreamERKNS_6StringE` | `KDRPZeaauUQ` |

## remove | `_ZN3WTF13printInternalERNS_11PrintStreamERKNS_7CStringE` | `dY5HI1HhX8Q` |

## remove | `_ZN3WTF13printInternalERNS_11PrintStreamEa` | `ejLjAkmwuMc` |

## remove | `_ZN3WTF13printInternalERNS_11PrintStreamEb` | `laF+cd2rvw8` |

## remove | `_ZN3WTF13printInternalERNS_11PrintStreamEd` | `yHE4d2C-Ius` |

## remove | `_ZN3WTF13printInternalERNS_11PrintStreamEf` | `Nvu+-KKztN4` |

## remove | `_ZN3WTF13printInternalERNS_11PrintStreamEh` | `j4qPZlQyJUc` |

## remove | `_ZN3WTF13printInternalERNS_11PrintStreamEi` | `YzM19lL-JGU` |

## remove | `_ZN3WTF13printInternalERNS_11PrintStreamEj` | `BEzuHMRRYIs` |

## remove | `_ZN3WTF13printInternalERNS_11PrintStreamEl` | `OwyHvMkCWP8` |

## remove | `_ZN3WTF13printInternalERNS_11PrintStreamEm` | `d4mB8nRN2tU` |

## remove | `_ZN3WTF13printInternalERNS_11PrintStreamEs` | `TGBn8YLhSro` |

## remove | `_ZN3WTF13printInternalERNS_11PrintStreamEt` | `7WVXLziXGtM` |

## remove | `_ZN3WTF13printInternalERNS_11PrintStreamEx` | `tTW6TdBv6wo` |

## remove | `_ZN3WTF13printInternalERNS_11PrintStreamEy` | `BiM6ri5fwo8` |
