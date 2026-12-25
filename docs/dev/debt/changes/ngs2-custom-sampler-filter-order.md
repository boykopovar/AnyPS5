# libSceNgs2.native

## add Functional

- [NGS2 ordered custom sampler filters](../../../core/libs/prx/libSceNgs2.native/src/Custom.cpp) (libSceNgs2) run at their module position after preceding effects, consistent with the PS4 11.00 results cited in the PS4 custom filter entry. The PS5-native sampler path still throws for that topology. The render regression sets a filter after a UserFx module that replaces the input grain. Coefficient history when replacing a live filter and behavior across pause or stop are unmeasured for this topology.
