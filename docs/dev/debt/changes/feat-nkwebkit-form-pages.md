# libSceNKWebKit

## add Functional

- [Forms of loaded documents](../../../core/libs/prx/libSceNKWebKit/src/MixedContent.cpp) (libSceNKWebKit) - below 6.00 and from 9.00 on a document with a form and a visible input, a button, a `<select>` or a `<textarea>`, even outside the form, throws: not compared with 610.2.8 and 616.1.27. On an https page an insecure form `action` goes to the page state client as upstream, without its console message. A load throws where this is unknown: a `blob:` action (in `<noscript>`, if scripts go off after the load call, only after its start), an insecure `action` on a `blob:` page, and a nonblank `action` after a `<base>` that a content security policy may forbid. A few hosts, such as `http://a.xn--a/`, are invalid upstream (so secure) and valid here, or vice versa. `autofocus` focuses nothing, so there `WKPageIsContentEditable` answers false, upstream true. Not compared with a console module. Closes when: all three versions are compared, blob addresses are kept, and rendering updates run.

## change [Process pool URL scheme registration]

- [Process pool URL scheme registration](../../../core/libs/prx/libSceNKWebKit/src/ContextURLSchemes.cpp) (libSceNKWebKit) - `WKContextRegisterURLSchemeAsBypassingContentSecurityPolicy`, `WKContextRegisterURLSchemeAsCachePartitioned`, `WKContextRegisterURLSchemeAsCanDisplayOnlyIfCanRequest`, `WKContextRegisterURLSchemeAsEmptyDocument` and `WKContextRegisterURLSchemeAsSecure` record registered scheme names on the host `ProcessPool`. Only the last one has an effect: a form `action` with such a scheme counts as secure on an https page. Nothing else reads the names, neither a network process nor another policy.
