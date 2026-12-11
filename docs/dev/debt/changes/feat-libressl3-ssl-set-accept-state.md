# libSceLibreSsl3

## add Functional

- [SSL_set_accept_state](../../../core/libs/prx/libSceLibreSsl3/ParentExports.cpp) - the export forwards to libSceLibreSsl's implementation like `SSL_set_connect_state`, so it acts on the parent's LibreSSL 2.5.4 layout rather than the 4.0 layout of this module's other SSL accessors: it sets `server`, clears `shutdown`, stores the accept-before state `0x6000` and the method's accept handler, and throws when a cipher or hash context is live. The PS5 layout, the forwarding contract and console behaviour are unverified. Closes when: compared with the console.

## remove `5BoCLZK9mGk`
