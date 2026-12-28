# libSceAgcDriver

## change [indirect buffer](

- An [indirect buffer](../../../core/libs/prx/libSceAgcDriver/Execution/src/Driver/Queues/Submission.cpp) (INDIRECT_BUFFER or COND_INDIRECT_BUFFER) is copied at submit and read again at execution only while queued GPU work writes its range; queued address-based readers count, since address-based stores are noted only as reads. One only the CPU rewrote runs as copied, even behind a WAIT_REG_MEM, where the CP would read the new contents. So do a chained or predicated buffer, one holding a flip, an EOP flip release or a REWIND (its flips were not reserved at submit), and one whose new contents fail to expand or validate. A rewritten buffer's rendering waits cover the flips the GPU queues have reached when they run; the copy stays if their output or buffer is not registered. Its label writes count as its submission's; its own waits are never held at submit.
