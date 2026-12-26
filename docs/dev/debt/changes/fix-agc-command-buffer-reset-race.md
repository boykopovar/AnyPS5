# libSceAgc

## change [Command buffer cursors]

- [Command buffer cursors](../../../core/libs/prx/libSceAgc/Command/src/Packet.cpp) (libSceAgc) - a null `cursor_down` is taken as a buffer without downward allocations, whose limit is `top`. PPSA16064 builds one-packet buffers of 8 dwords that way; the console's handling is unconfirmed. PPSA26344 moves the cursors with its own code while another of its threads appends, so cursors that do not fit together are read again for up to 100 ms before the append throws; which storage the console writes the packet to in that case is unknown
