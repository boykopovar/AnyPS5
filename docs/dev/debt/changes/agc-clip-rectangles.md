# libSceAgcDriver

## add Functional

- [Clip rectangle rules](../../../core/libs/prx/libSceAgcDriver/Graphics/src/State.cpp) (libSceAgcDriver) - a draw throws when the pixels selected by `PA_SC_CLIPRECT_RULE` within one viewport scissor form a region with a hole or separated pieces, or otherwise require more than one rectangle. A missing rectangle also causes a rejection if its bounds could change coverage. The mapping of the four inside flags to the rule bits has not been measured on the console.
