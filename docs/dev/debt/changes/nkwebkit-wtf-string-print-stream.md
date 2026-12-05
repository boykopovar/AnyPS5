# libSceNKWebKit

## add Functional

- [WTF::StringPrintStream constructors, destructors, vprintf, toCString, toString, tryToString, toStringWithLatin1Fallback and reset](../../../core/libs/prx/libSceNKWebKit/src/WtfStringPrintStream.cpp) (libSceNKWebKit) - follow the pinned [StringPrintStream.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/StringPrintStream.cpp#L35-L135), with the field order of the pinned [StringPrintStream.h](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/StringPrintStream.h#L52-L55) after the vtable pointer. The constructor installs this project's own vtable, whose type-info slot is null, so `typeid` and `dynamic_cast` on the object are not supported. `vprintf` formats with this project's guest `vsnprintf` and throws if it reports a format error, which the pinned code does not check. Not compared with a console module and no title was seen calling them.

## remove | `_ZN3WTF17StringPrintStream11tryToStringEv` | `TrwAHMfEpsw` |

## remove | `_ZN3WTF17StringPrintStream26toStringWithLatin1FallbackEv` | `cE9rGwgKhic` |

## remove | `_ZN3WTF17StringPrintStream5resetEv` | `6PPm2rZiMcs` |

## remove | `_ZN3WTF17StringPrintStream7vprintfEPKcP13__va_list_tag` | `iXgnlJmCSP4` |

## remove | `_ZN3WTF17StringPrintStream8toStringEv` | `52xCgnSgAkY` |

## remove | `_ZN3WTF17StringPrintStream9toCStringEv` | `7RZABO0cMFI` |

## remove | `_ZN3WTF17StringPrintStreamC1Ev` | `wNhdQWqZALM` |

## remove | `_ZN3WTF17StringPrintStreamC2Ev` | `zQLVD+vqI0Y` |

## remove | `_ZN3WTF17StringPrintStreamD0Ev` | `eSdAHApUsso` |

## remove | `_ZN3WTF17StringPrintStreamD1Ev` | `EOmLhk6TiW4` |

## remove | `_ZN3WTF17StringPrintStreamD2Ev` | `DyzD9dy1J9M` |
