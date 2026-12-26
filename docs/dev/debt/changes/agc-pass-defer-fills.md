# libSceAgcDriver

## add Opt-in draw paths

- [Fills deferred past the open render pass](../../../core/libs/prx/libSceAgcDriver/Execution/src/VulkanDevice.cpp) (`APS5_PASS_DEFER_FILLS`) - opt-in. A fill disjoint from the open pass's guest ranges and from live storage images is recorded at the pass's end instead of ending the pass. A fill over direct memory that is mapped at a second address is recorded at once, but a second mapping made while a deferred fill waits for the pass end is not checked. Its speed effect is not measured on any title, and only fills are deferred: dispatches, copies, write-backs, uploads and metadata stores still end the pass. Closes when: a trace summary of main and of the switch on the same scene shows fewer passes per present and no rendering change.
