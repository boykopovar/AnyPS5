# libSceNKWebKit

## add Unknown function info

- [WTF::createIterator](../../../core/libs/prx/libSceNKWebKit/src/WtfCharacterIterator.cpp) (libSceNKWebKit) - the console ABI and callbacks are unmeasured. Follows [CollatorICU.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/unicode/icu/CollatorICU.cpp#L148-L243). The iterator borrows the view’s characters. UTF-16 uses libSceIcu’s string iterator. Latin-1 movement and state restoration leave the index unclamped. As a host safeguard, a Latin-1 character read outside the view returns the end sentinel and a failed guest copy throws. Lengths above INT32_MAX throw std::length_error to prevent a conversion to a negative ICU length.

## remove `_ZN3WTF14createIteratorENS_10StringViewE`
