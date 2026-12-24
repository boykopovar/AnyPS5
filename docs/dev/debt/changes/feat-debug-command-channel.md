# libc

## add Functional

- [NID command session](../../../core/libs/prx/libc/src/DebugNidCommands.cpp) (libc): the session reads `ANYPS5_DEBUG_CMD` at each stop, and no call path starts a stop, so nothing reads it yet. Output goes to stderr with no reply channel, so a client reads the log. There is no `step`: each armed hit already stops, so `continue` is the only resume. A FIFO path blocks the stop until a writer opens it, and a stop waits while its writer keeps the input open. A regular file is read from its first line at every stop, so its commands run again at each stop. A line longer than 256 bytes is ignored.
