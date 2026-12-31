# libSceMouse

## change console driver's treatment of unread samples across disconnection is unknown

- [sceMouseReadAbsolutePosition](../../../core/libs/prx/libSceMouse/src/mouse_impl.cpp) (libSceMouse) - the console driver's handling of a full report queue and of unread samples across disconnection is unknown. The host drops metadata for the oldest report when the queue fills, but applies its motion under the current screen size and precision mode before processing the remaining reports. A position reset overrides this evicted motion, and a disconnect drops all unread motion while keeping the last committed pointer position.
