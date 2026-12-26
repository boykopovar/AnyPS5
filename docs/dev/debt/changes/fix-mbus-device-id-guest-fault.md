# libSceMbus

## change [sceMbusConvertToLocalDeviceId, sceMbusConvertToMbusDeviceId and sceMbusConvertToLocalDeviceId2]

- [sceMbusConvertToLocalDeviceId, sceMbusConvertToMbusDeviceId and sceMbusConvertToLocalDeviceId2](../../../core/libs/prx/libSceMbus/PendingExports.cpp): A class mismatch in `sceMbusConvertToLocalDeviceId2` still throws because it needs the Mbus service. An unwritable class output in `sceMbusConvertToLocalDeviceId` still returns `0x809B0080` as a fallback. Neither case was measured. A [payload on firmware 11.60](https://github.com/boykopovar/AnyPS5/pull/32858#issuecomment-8088139426) confirmed the conversions read from 13.42, accepted null outputs and raised signal 11 for an unmapped ID output on valid conversions. All three report a guest fault on a failed ID write, including the zero written for an unsupported class. That last failure, other unwritable addresses and title processes are unmeasured.
