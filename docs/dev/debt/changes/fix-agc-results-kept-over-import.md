# libSceAgcDriver

## add Functional

- [CPU stores while a host import is made](../../../core/libs/prx/libSceAgcDriver/Execution/src/GuestMemory.cpp) (libSceAgcDriver) - making an import marks pages as written that no one stored to, so a page counts as stored by the CPU meanwhile only if its bytes changed. A store of the values the page already held is not seen, and a storage image write-back puts its pending results over that page.
