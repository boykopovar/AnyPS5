# libSceNKWebKit

## add Functional

- [Inspector::InspectorTarget](../../../core/libs/prx/libSceNKWebKit/src/InspectorTarget.cpp) (libSceNKWebKit) - not compared with a console module; the functions and the vtable were compared with a build of WebKit 610.2.8, whose source is the same as [613.1.17](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/inspector/InspectorTarget.cpp#L33-L59). `resume` calls the callback before it clears it. A null object or a callback without a vtable throws `std::invalid_argument` where upstream would crash. Closes when: compared with a console module.

## remove | `_ZN9Inspector15InspectorTarget6resumeEv` | `XiMnw9g4tsI` |
