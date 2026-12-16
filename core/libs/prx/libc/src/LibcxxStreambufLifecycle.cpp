#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestPtr.hpp"
#include "prx/libc/include/LibcxxStreambufTransfer.hpp"

namespace {

struct StreambufVtable {
    std::ptrdiff_t offsetToTop;
    const LibcException::ClassTypeRecord* type;
    LibcxxStreambufVtable methods;
};

static_assert(offsetof(StreambufVtable, methods) == 0x10);
static_assert(sizeof(StreambufVtable) == 0x80);

void APS5_VABI DeleteStreambuf(LibcxxStreambuf* self) {
    _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEED2Ev_nid_postfix(self);
    _ZdlPv_nid_postfix(self);
}

constinit const StreambufVtable BaseVtable{
    0,
    &_ZTINSt3__115basic_streambufIcNS_11char_traitsIcEEEE_nid_postfix,
    {
        .destroy = _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEED2Ev_nid_postfix,
        .deleteObject = DeleteStreambuf,
        .imbue = _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE5imbueERKNS_6localeE_nid_postfix,
        .setbuf = _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE6setbufEPcl_nid_postfix,
        .seekoff = _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE7seekoffExNS_8ios_base7seekdirEj_nid_postfix,
        .seekpos = _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE7seekposENS_4fposI11__mbstate_tEEj_nid_postfix,
        .sync = _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE4syncEv_nid_postfix,
        .showmanyc = _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE9showmanycEv_nid_postfix,
        .xsgetn = _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE6xsgetnEPcl_nid_postfix,
        .underflow = _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE9underflowEv_nid_postfix,
        .uflow = _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE5uflowEv_nid_postfix,
        .pbackfail = _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE9pbackfailEi_nid_postfix,
        .xsputn = _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE6xsputnEPKcl_nid_postfix,
        .overflow = _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE8overflowEi_nid_postfix,
    },
};

}

extern "C" void APS5_VABI _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEEC2Ev_nid_postfix(LibcxxStreambuf* self) {
    if (self == nullptr) APS5_INVALID_ARG_EX;
    const GuestArena::HostWrite write(self, sizeof(*self));
    if (!write.Open() || !GuestWritable_nid_no_patch(self, sizeof(*self))) APS5_INVALID_ARG_EX;

    LibcxxStreambuf initialized{};
    initialized.vtable = &BaseVtable.methods;
    _ZNSt3__16localeC1Ev_nid_postfix(&initialized.locale);
    if (!GuestPtr<LibcxxStreambuf>(self).CopyOut(initialized)) {
        _ZNSt3__16localeD1Ev_nid_postfix(&initialized.locale);
        APS5_INVALID_ARG_EX;
    }
}

extern "C" void APS5_VABI _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEED2Ev_nid_postfix(LibcxxStreambuf* self) {
    if (self == nullptr) APS5_INVALID_ARG_EX;
    GuestLocale::LibcxxLocale locale{};
    if (!GuestPtr<const GuestLocale::LibcxxLocale>(&self->locale).CopyIn(locale) || locale.imp == nullptr ||
        !GuestPtr<const LibcxxStreambufVtable*>(&self->vtable).CopyOut(&BaseVtable.methods)) APS5_INVALID_ARG_EX;
    _ZNSt3__16localeD1Ev_nid_postfix(&locale);
}
