# libSceAgcDriver

## add Functional

- The [commands of a submission](../../../core/libs/prx/libSceAgcDriver/Execution/src/Driver/Queues/Submission.cpp) (libSceAgcDriver) are copied at submit. If their queue still had work then, they are copied again when it reaches them, provided GPU or driver work wrote their range since and the words differ; the CP reads them only then. Commands only the CPU rewrote run as copied, as do commands outside registered guest memory, which a caller may free after the submit. So does a changed submission whose copy holds a flip, as that was reserved at submit, or whose new rendering wait names a buffer a later submission flips; the driver reports the first eight of each. A flip only the second copy holds is reserved after those of later submissions. Commands that do not parse at submit are read when the queue reaches them if it still had work, where such a wait throws, and throw at submit otherwise.
