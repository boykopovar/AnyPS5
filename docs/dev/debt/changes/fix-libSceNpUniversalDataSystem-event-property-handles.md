# libSceNpUniversalDataSystem

## change [The public event-property API]

- [The public event-property API](../../../core/libs/prx/libSceNpUniversalDataSystem/src/EventPropertyArray.cpp) (libSceNpUniversalDataSystem) - `sceNpUniversalDataSystemEventPropertyArraySet*` and `EventPropertyObjectSet*` accept an `array`/`object`/`value` handle only when it is a live root of this library's public registries, a child returned through `value_ptr`, or an event's property object; any other handle returns `0x8055311A` (`NULL_ARRAY`) or `0x80553119` (`NULL_OBJECT`), a host-safety fallback. The console's answer for a stale, destroyed or forged handle is not measured, and the codes are inferred from the sibling `Int*` record checks in `Record.cpp`. Handles the `Int*` record API creates are in a separate registry, so the public setters reject them.
