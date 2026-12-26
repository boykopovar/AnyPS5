# libSceNKWebKit

## add Functional

- [Address fragments and scale factors below SDK version 5.00](../../../core/libs/prx/libSceNKWebKit/src/WtfUrlParser.cpp) (libSceNKWebKit) - programs below 5.00 get some answers of a later WebKit. Spaces, double quotes, `<`, `>` and backticks in the fragment of an address are escaped, and `WKPageSetPageZoomFactor` ignores a factor of 0 or less. In the source texts that Sony published for 3.00 and 4.00 the fragment stays as it is and the factor is taken; the text for 5.00 is the first with the later behaviour. `WKViewGetPageScaleFactor` and `WKViewGetViewScaleFactor`, which 5.00 no longer has, give 1 there while no web process runs, here the value that was set. Closes when: these answers follow the SDK version of the program.
