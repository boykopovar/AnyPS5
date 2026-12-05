# libSceNKWebKit

## add Functional

- [WTF::PrintStream printf, printfVariableFormat, printInternal overloads and dumpCharacter](../../../core/libs/prx/libSceNKWebKit/src/WtfPrintStream.cpp) (libSceNKWebKit) - not compared with a console module and no title was seen calling them. They follow the pinned [PrintStream.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/PrintStream.cpp#L38-L216) through the stream's `vprintf` slot; a non-null `String` goes through the existing `printInternal(PrintStream&, const StringImpl*)`. `printInternal(PrintStream&, ClockType)` in [WtfTimeDump.cpp](../../../core/libs/prx/libSceNKWebKit/src/WtfTimeDump.cpp) follows [ClockType.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/ClockType.cpp) and throws for a value outside the enum.

## remove | `_ZN3WTF11PrintStream20printfVariableFormatEPKcz` | `wdbdMn2JHZc` |

## remove | `_ZN3WTF11PrintStream6printfEPKcz` | `Idp+8dpnrr8` |

## remove | `_ZN3WTF13dumpCharacterERNS_11PrintStreamEc` | `rpsD9ynfjc0` |

## remove | `_ZN3WTF13printInternalERNS_11PrintStreamENS_10RawPointerE` | `bwThPa6WtDc` |

## remove | `_ZN3WTF13printInternalERNS_11PrintStreamENS_9ClockTypeE` | `6cO1aKnHM64` |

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
