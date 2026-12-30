# libSceNKWebKit

## add Unknown function info

- [Floating-point strings](../../../core/libs/prx/libSceNKWebKit/src/WtfNumberFormat.cpp) (libSceNKWebKit) - the console ABI and rounding are unmeasured. The two String::number and two AtomString::number overloads use the host shortest conversion at the input width. The two String::numberToStringFixedPrecision overloads use double precision and accept 1 to 100 significant digits for finite values. The behavior follows [WTFString.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/text/WTFString.cpp#L231-L253), [AtomString.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/text/AtomString.cpp#L108-L118) and that revision’s dtoa.cpp and dtoa/double-conversion.h. Atoms share the host thread’s existing table.

## remove `_ZN3WTF10AtomString6numberEd`

## remove `_ZN3WTF10AtomString6numberEf`

## remove `_ZN3WTF6String28numberToStringFixedPrecisionEdjNS_29TrailingZerosTruncatingPolicyE`

## remove `_ZN3WTF6String28numberToStringFixedPrecisionEfjNS_29TrailingZerosTruncatingPolicyE`

## remove `_ZN3WTF6String6numberEd`

## remove `_ZN3WTF6String6numberEf`
