# libSceNKWebKit

## remove `_ZN7WebCore24ImmutableStylePropertiesD1Ev`

## remove `_ZN7WebCore24ImmutableStylePropertiesD2Ev`

## add Functional

- [WebCore::ImmutableStyleProperties::~ImmutableStyleProperties](../../../core/libs/prx/libSceNKWebKit/src/ImmutableStyleProperties.cpp) (libSceNKWebKit) - follows [PS5-WebKit-11.x ImmutableStyleProperties.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/css/ImmutableStyleProperties.cpp), reading 48-bit little-endian `PackedPtr<CSSValue>` slots after `m_arraySize` 2-byte metadata entries and decrementing each `CSSValue::m_refCount` by 2. When a refcount reaches 0 it calls the 0-arg `_ZN7WebCore8CSSValue7destroyEv` stub without passing the value pointer; pass `value` when `CSSValue::destroy` is implemented. Calls `GuestFault_nid_no_patch` for null/unreadable object, slot, or `CSSValue`, `m_isMutable` set, address overflow, null `PackedPtr`, or non-writable `m_refCount`. Closes when: compared with a console module.
