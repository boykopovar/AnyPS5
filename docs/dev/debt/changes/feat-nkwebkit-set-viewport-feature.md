# libSceNKWebKit

## add Functional

- [setViewportFeature](../../../core/libs/prx/libSceNKWebKit/src/WebCoreViewport.cpp) (libSceNKWebKit) - not compared with a console module. It follows [ViewportArguments.cpp](https://github.com/WebKit/WebKit/blob/e12a212a531aeddc11259e8515671cf5188e038d/Source/WebCore/dom/ViewportArguments.cpp#L292-L481). The exported name has the `viewportFitEnabled` flag of WebKit 610 and 613; 616.1.27 drops the flag and always parses `viewport-fit`. `ViewportArguments` has 60 bytes below SDK version 9.00, as in 610.2.2 and 613.1.17, and 56 from there on, as in 616.1.27. The `minimal-ui` key is reported as unrecognized because the iOS-only branch is not built for PlayStation. Error messages are 8-bit strings whenever every code unit fits in Latin-1, upstream only when the key and value are 8-bit; the text is the same. A null error handler skips the report instead of faulting. Closes when: compared with a console module.
