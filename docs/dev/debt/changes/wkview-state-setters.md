# libSceNKWebKit

## add Functional

- [WKView state setters](../../../core/libs/prx/libSceNKWebKit/src/View.cpp) (libSceNKWebKit) - of the activation, focus, dimensions and visibility of a view only the focus has an effect: `WKPageGetFocusedFrame` has no frame until the view had it. Nothing reads the others yet, so no page visibility, slower timers or paused painting follow, and native windowing and compositor integration are unmodeled. Follows PlayStation [WKView.cpp](https://github.com/WebKit/WebKit/blob/26b3c24e92fec44326a54753af61a511e737d34d/Source/WebKit/UIProcess/API/C/playstation/WKView.cpp). In a program below SDK version 5.00 a view starts without focus, inactive and hidden, otherwise with all three on. That is `PlayStationWebView` in the 3.00, 4.00 and 5.00 packages of [Sony's page](https://www.playstation.com/en-us/oss/ps5/webkit/), older ones were not read, and no run has shown it. Closes when: a page is laid out and painted for its view, and the start is compared with a console module.

## remove mZQNSovP058

## remove eYcl-oTV7Ng

## remove 1DkPR0np8Xc

## remove 8j9ZB-vGetc
