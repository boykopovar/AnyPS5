# libSceNKWebKit

## add Functional

- [Forms of loaded documents](../../../core/libs/prx/libSceNKWebKit/src/MixedContent.cpp) (libSceNKWebKit) - on an https page an insecure form `action` goes to the page state client as upstream, without its console message. A load throws where this is unknown: a `blob:` action (in `<noscript>`, if scripts go off after the load call, only after its start), an insecure `action` on a `blob:` page, and there a nonblank `action` after a `<base>` that a policy may forbid. A few hosts, such as `http://a.xn--a/`, are invalid upstream (so secure) and valid here, or vice versa. `autofocus` focuses nothing, so there `WKPageIsContentEditable` answers false, upstream true. Compared with builds of 610.2.8, 613.1.17 and 616.1.27, not with a console module. Closes when: blob addresses are kept and rendering updates run.

## change [Process pool URL scheme registration]

- [Process pool URL scheme registration](../../../core/libs/prx/libSceNKWebKit/src/ContextURLSchemes.cpp) (libSceNKWebKit) - `WKContextRegisterURLSchemeAsBypassingContentSecurityPolicy`, `WKContextRegisterURLSchemeAsCachePartitioned`, `WKContextRegisterURLSchemeAsCanDisplayOnlyIfCanRequest`, `WKContextRegisterURLSchemeAsEmptyDocument` and `WKContextRegisterURLSchemeAsSecure` record scheme names. Two have an effect, also in web processes that another context starts later (upstream starts one at `WKContextWarmInitialProcess`, here it starts at the first load): policies of a loaded page let addresses with a scheme of the first one through unless `'strict-dynamic'` decides, and a form `action` with a scheme of the last one counts as secure on an https page. From 9.00 on a name must be registered in lowercase to have an effect, as upstream. Nothing else reads the names.
