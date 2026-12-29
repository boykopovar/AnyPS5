#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestPtr.hpp"
#include "prx/libc/include/LibcxxStreambufTransfer.hpp"

#include <utility>

namespace {

template <typename TChar>
struct StreambufVtable {
    std::ptrdiff_t offsetToTop;
    const LibcException::ClassTypeRecord* type;
    LibcxxBasicStreambufVtable<TChar> methods;
};

static_assert(offsetof(StreambufVtable<char>, methods) == 0x10);
static_assert(sizeof(StreambufVtable<char>) == 0x80);

void APS5_VABI DeleteStreambuf(LibcxxStreambuf* self) {
    _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEED2Ev_nid_postfix(self);
    _ZdlPv_nid_postfix(self);
}

void APS5_VABI DeleteWideStreambuf(LibcxxWideStreambuf* self) {
    _ZNSt3__115basic_streambufIwNS_11char_traitsIwEEED2Ev_nid_postfix(self);
    _ZdlPv_nid_postfix(self);
}

int APS5_VABI WideEndOfFile(void*) {
    return -1;
}

int APS5_VABI WideRejected(void*, int) {
    return -1;
}

constinit const StreambufVtable<char> BaseVtable{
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

constinit const StreambufVtable<char16_t> WideBaseVtable{
    0,
    &_ZTINSt3__115basic_streambufIwNS_11char_traitsIwEEEE_nid_postfix,
    {
        .destroy = _ZNSt3__115basic_streambufIwNS_11char_traitsIwEEED2Ev_nid_postfix,
        .deleteObject = DeleteWideStreambuf,
        .imbue = _ZNSt3__115basic_streambufIwNS_11char_traitsIwEEE5imbueERKNS_6localeE_nid_postfix,
        .setbuf = _ZNSt3__115basic_streambufIwNS_11char_traitsIwEEE6setbufEPwl_nid_postfix,
        .seekoff = _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE7seekoffExNS_8ios_base7seekdirEj_nid_postfix,
        .seekpos = _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE7seekposENS_4fposI11__mbstate_tEEj_nid_postfix,
        .sync = _ZNSt3__115basic_streambufIwNS_11char_traitsIwEEE4syncEv_nid_postfix,
        .showmanyc = _ZNSt3__115basic_streambufIwNS_11char_traitsIwEEE9showmanycEv_nid_postfix,
        .xsgetn = _ZNSt3__115basic_streambufIwNS_11char_traitsIwEEE6xsgetnEPwl_nid_postfix,
        .underflow = WideEndOfFile,
        .uflow = _ZNSt3__115basic_streambufIwNS_11char_traitsIwEEE5uflowEv_nid_postfix,
        .pbackfail = WideRejected,
        .xsputn = _ZNSt3__115basic_streambufIwNS_11char_traitsIwEEE6xsputnEPKwl_nid_postfix,
        .overflow = WideRejected,
    },
};

template <typename TChar>
void Construct(LibcxxBasicStreambuf<TChar>* self, const LibcxxBasicStreambufVtable<TChar>* vtable) {
    if (self == nullptr) APS5_INVALID_ARG_EX;
    const GuestArena::HostWrite write(self, sizeof(*self));
    if (!write.Open() || !GuestWritable_nid_no_patch(self, sizeof(*self))) APS5_INVALID_ARG_EX;

    LibcxxBasicStreambuf<TChar> initialized{};
    initialized.vtable = vtable;
    _ZNSt3__16localeC1Ev_nid_postfix(&initialized.locale);
    if (!GuestPtr<LibcxxBasicStreambuf<TChar>>(self).CopyOut(initialized)) {
        _ZNSt3__16localeD1Ev_nid_postfix(&initialized.locale);
        APS5_INVALID_ARG_EX;
    }
}

template <typename TChar>
void Destroy(LibcxxBasicStreambuf<TChar>* self, const LibcxxBasicStreambufVtable<TChar>* vtable) {
    if (self == nullptr) APS5_INVALID_ARG_EX;
    GuestLocale::LibcxxLocale locale{};
    if (!GuestPtr<const GuestLocale::LibcxxLocale>(&self->locale).CopyIn(locale) || locale.imp == nullptr ||
        !GuestPtr<const LibcxxBasicStreambufVtable<TChar>*>(&self->vtable).CopyOut(vtable)) APS5_INVALID_ARG_EX;
    _ZNSt3__16localeD1Ev_nid_postfix(&locale);
}

template <typename TChar>
void Swap(LibcxxBasicStreambuf<TChar>* self, LibcxxBasicStreambuf<TChar>* other) {
    const GuestPtr<LibcxxBasicStreambuf<TChar>> left(self);
    const GuestPtr<LibcxxBasicStreambuf<TChar>> right(other);
    LibcxxBasicStreambuf<TChar> first{};
    LibcxxBasicStreambuf<TChar> second{};
    if (!left.CopyIn(first) || !right.CopyIn(second)) APS5_INVALID_ARG_EX;
    std::swap(first.vtable, second.vtable);
    const bool leftWritten = left.CopyOut(second);
    if (leftWritten && right.CopyOut(first)) return;
    std::swap(first.vtable, second.vtable);
    if (leftWritten) right.CopyOut(second);
    left.CopyOut(first);
    APS5_INVALID_ARG_EX;
}

}

extern "C" {

void APS5_VABI _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEEC2Ev_nid_postfix(LibcxxStreambuf* self) {
    Construct(self, &BaseVtable.methods);
}

void APS5_VABI _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEED2Ev_nid_postfix(LibcxxStreambuf* self) {
    Destroy(self, &BaseVtable.methods);
}

void APS5_VABI _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE4swapERS3__nid_postfix(LibcxxStreambuf* self, LibcxxStreambuf* other) {
    Swap(self, other);
}

void APS5_VABI _ZNSt3__115basic_streambufIwNS_11char_traitsIwEEEC2Ev_nid_postfix(LibcxxWideStreambuf* self) {
    Construct(self, &WideBaseVtable.methods);
}

void APS5_VABI _ZNSt3__115basic_streambufIwNS_11char_traitsIwEEED2Ev_nid_postfix(LibcxxWideStreambuf* self) {
    Destroy(self, &WideBaseVtable.methods);
}

void APS5_VABI _ZNSt3__115basic_streambufIwNS_11char_traitsIwEEE4swapERS3__nid_postfix(LibcxxWideStreambuf* self, LibcxxWideStreambuf* other) {
    Swap(self, other);
}

}
