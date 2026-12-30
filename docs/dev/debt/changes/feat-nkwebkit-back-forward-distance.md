# libSceNKWebKit

## add Functional

- [WebCore::BackForwardController::canGoBackOrForward](../../../core/libs/prx/libSceNKWebKit/src/BackForwardController.cpp) (libSceNKWebKit) - follows [WebKit 613](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/history/BackForwardController.cpp#L59-L68). Zero succeeds without querying the client. Positive distances use the forward count and negative distances the back count through the existing virtual delegates. For `INT_MIN` the unsigned magnitude is 2147483648. The source negates a signed int, so this edge is inferred. The count delegates require a valid client and vtable and throw on a null controller or client. Closes when: a console comparison confirms the distance limits and invalid receiver behavior.

## remove | `_ZNK7WebCore21BackForwardController18canGoBackOrForwardEi` | `No2407W5Jes` |
