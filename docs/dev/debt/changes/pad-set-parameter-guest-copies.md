# libScePad

## add Functional

- [scePadSetLightBar, scePadSetVibration, scePadSetVibrationForce, scePadSetVolumeGain and scePadDeviceClassParseData](../../../core/libs/prx/libScePad/Export.cpp) (libScePad) - the light bar, vibration, volume and device-class parameter records are read through `GuestCopyIn_nid_no_patch` and the parsed device-class record is stored through `GuestCopyOut_nid_no_patch`; a non-null guest pointer that cannot be accessed calls `GuestFault_nid_no_patch` with `errno` preserved, since the firmware faults on those pointers. Not measured on a console.
