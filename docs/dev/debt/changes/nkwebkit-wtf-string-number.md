# libSceNKWebKit

## add Functional

- [WTF::String number, numberToStringFixedPrecision and numberToStringFixedWidth](../../../core/libs/prx/libSceNKWebKit/src/WtfStringNumber.cpp) (libSceNKWebKit) - not compared with a console module and no title was seen calling them. They follow the pinned [WTFString.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/text/WTFString.cpp#L231-L259), [dtoa.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/dtoa.cpp#L26-L118) and the `ToShortest` and `ToPrecision` of [double-conversion.cc](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/dtoa/double-conversion.cc#L120-L373). The shortest digits come from the host `std::to_chars` and may break a tie between equally close shortest strings differently; precision digits are exact and rounded half up.

## remove | `_ZN3WTF6String24numberToStringFixedWidthEdj` | `EIwwRbyxZTM` |

## remove | `_ZN3WTF6String28numberToStringFixedPrecisionEdjNS_29TrailingZerosTruncatingPolicyE` | `KtgcveZxnco` |

## remove | `_ZN3WTF6String28numberToStringFixedPrecisionEfjNS_29TrailingZerosTruncatingPolicyE` | `16H0tI43iL8` |

## remove | `_ZN3WTF6String6numberEd` | `I6gS9R3DurY` |

## remove | `_ZN3WTF6String6numberEf` | `7qx9ZPDsDq4` |
