# libSceAgcDriver

## add Functional

- [Multisampled color targets under compute fills](../../../core/libs/prx/libSceAgcDriver/Graphics/src/MultisampleTarget.cpp) (libSceAgcDriver) - a dispatch that `MatchSgprPatternFill` recognizes claims every host-only multisampled color target whose color plane it overlaps and whose samples cannot be published (DCC, CMASK, compressed FMASK or an unsupported tile mode), whether or not it covers the plane. The claimed target is retired at the fill's own guard, as after a storage image store. A target the title still sampled after such a fill would lose its samples, and where the fill leaves the target's memory unwritten guest memory keeps what it held before the target. Other shader buffers over such a target are refused unless the shader stores to them over its color plane.
