# libScePad

## change scePadGetControllerInformation reports connectedCount

- [scePadGetControllerInformation](../../../core/libs/prx/libScePad/Export.cpp) (libScePad) - behaviour across multiple open controller handles is not measured on hardware; connected follows the connection state of the handle's own port and connectedCount counts that port's connections, as in the scePadRead connected_count entry
