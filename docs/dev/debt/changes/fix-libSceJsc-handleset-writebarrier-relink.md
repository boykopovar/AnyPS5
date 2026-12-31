# libSceJsc

## add Functional

- [JSC::HandleSet::writeBarrier link update](../../../core/libs/prx/libSceJsc/src/HandleSet.cpp) (libSceJsc) - a concurrent guest protection change between the preflight check and a link store can still interrupt the six-word relink; the stores are rolled back with the saved words when a store is rejected, but the rollback is best-effort and the console's behaviour for such an interrupted relink is unverified. Closes when: compared with the console.
