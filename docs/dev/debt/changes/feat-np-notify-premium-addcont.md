# libSceNpManager

## remove [sceNpUnknown_8weiQyIdI3A](

## remove [sceNpUnknown_WxLcN76q19o](

## add Silent stubs

- [sceNpSetNotifyPremiumAddcontEntitlement, sceNpClearNotifyPremiumAddcontEntitlement](../../../core/libs/prx/libSceNpManager/Export.cpp) (libSceNpManager) - accept the call and keep nothing. The names come from their NIDs (`8weiQyIdI3A`, `WxLcN76q19o`); no document or console run describes them. By name and by the calls in PPSA01649, the first stores the label of the premium add-on whose use `sceNpNotifyPremiumFeature` reports and the second forgets it. That notice goes nowhere here, so the label has no reader. As read for the throwing stubs of #6056, the firmware checks the label's first byte and sends both requests through IPC; what the service answers for a signed-out user is not measured. User id -1 and a null pointer give `INVALID_ARGUMENT` like the sibling call; an unreadable label is refused as a host-safety fallback. PPSA01649 ignores both results. Closes when: an NP service answers the module's requests.
