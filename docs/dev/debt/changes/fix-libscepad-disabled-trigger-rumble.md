# libScePad

## change [scePadDisableTriggerEffect]

- [scePadDisableTriggerEffect](../../../core/libs/prx/libScePad/Export.cpp) (libScePad) - the boolean is stored per pad; disabling turns both trigger effect blocks off in the next output report, and stops the trigger rumble that stands in for them on controllers without trigger effects; enabling restores the last requested effects. The console's exact behavior, its return codes and whether it also affects effects requested by another process are unmeasured
