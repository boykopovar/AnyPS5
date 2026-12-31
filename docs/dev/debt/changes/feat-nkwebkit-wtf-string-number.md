# libSceNKWebKit

## add Functional

- [WTF::String numeric formatting](../../../core/libs/prx/libSceNKWebKit/src/WtfNumberFormat.cpp) (libSceNKWebKit) - not compared with a console module. `WTF::String::number(double)`, `WTF::String::number(float)`, `WTF::String::numberToStringFixedPrecision(double, unsigned, TrailingZerosTruncatingPolicy)` and `WTF::String::numberToStringFixedPrecision(float, unsigned, TrailingZerosTruncatingPolicy)` reuse the existing `NKWebKit::WtfAbi::NumberToString` and `NumberToFixedPrecisionString` helpers (extended with a `truncateTrailingZeros` flag) backed by `std::to_chars`. Unknown `TrailingZerosTruncatingPolicy` values outside `{0, 1}` stop via `NotImplementedAt_nid_no_patch`. Closes when: compared with a console module.

## remove | `_ZN3WTF6String28numberToStringFixedPrecisionEdjNS_29TrailingZerosTruncatingPolicyE` | `KtgcveZxnco` |

## remove | `_ZN3WTF6String28numberToStringFixedPrecisionEfjNS_29TrailingZerosTruncatingPolicyE` | `16H0tI43iL8` |

## remove | `_ZN3WTF6String6numberEd` | `I6gS9R3DurY` |

## remove | `_ZN3WTF6String6numberEf` | `7qx9ZPDsDq4` |
