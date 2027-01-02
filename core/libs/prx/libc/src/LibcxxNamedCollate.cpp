#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestLocale.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>

namespace LibcException {
struct TypeInfoVtable;
}

extern "C" {
extern LibcException::TypeInfoVtable _ZTVN10__cxxabiv120__si_class_type_infoE_nid_postfix;
}

namespace GuestLocale {
LibcxxFacet* LibcxxClassicFacet_nid_no_patch(LibcxxLocaleId* id);
LibcxxFacet* LibcxxNamedCollate_nid_no_patch();
}

namespace {

using GuestLocale::LibcxxFacet;

struct CollateMethods {
    GuestLocale::LibcxxFacetVtable base;
    int (APS5_VABI *compare)(const LibcxxFacet*, const char*, const char*, const char*, const char*);
    void* (APS5_VABI *transform)(void*, const LibcxxFacet*, const char*, const char*);
    std::int64_t (APS5_VABI *hash)(const LibcxxFacet*, const char*, const char*);
};

struct NamedCollateVtable {
    std::intptr_t offsetToTop;
    const LibcException::TypeRecord* type;
    CollateMethods methods;
};

static_assert(offsetof(NamedCollateVtable, methods) == 0x10 && offsetof(CollateMethods, hash) == 0x28);

class TextReader {
public:
    TextReader(const char* first, const char* last) : first(first), next(first), last(last) {
        if ((first == nullptr) != (last == nullptr) || last < first) throw std::invalid_argument("libc++ collate_byname<char>: invalid range");
    }

    unsigned char Take() {
        if (index == size) {
            if (next == last) return 0;
            const auto room = buffer.size() - reinterpret_cast<std::uintptr_t>(next) % buffer.size();
            size = std::min(static_cast<std::size_t>(last - next), room);
            if (!GuestCopyIn_nid_no_patch(buffer.data(), next, size)) GuestFault_nid_no_patch("libc++ collate_byname<char>: unreadable range");
            next += size;
            index = 0;
        }
        const auto character = buffer[index++];
        if (character != 0) ++length;
        return character;
    }

    const char* TextEnd() {
        while (Take() != 0) {}
        return first + length;
    }

private:
    const char* first;
    const char* next;
    const char* last;
    std::array<unsigned char, 4096> buffer{};
    std::size_t size = 0;
    std::size_t index = 0;
    std::size_t length = 0;
};

const NamedCollateVtable& ClassicVtable() {
    const auto* const facet = GuestLocale::LibcxxClassicFacet_nid_no_patch(&_ZNSt3__17collateIcE2idE_nid_postfix);
    const auto address = reinterpret_cast<std::uintptr_t>(facet->vtable) - offsetof(NamedCollateVtable, methods);
    return *reinterpret_cast<const NamedCollateVtable*>(address);
}

int APS5_VABI Compare(const LibcxxFacet*, const char* first1, const char* last1, const char* first2, const char* last2) {
    TextReader left(first1, last1);
    TextReader right(first2, last2);
    while (true) {
        const int leftCharacter = left.Take();
        const int rightCharacter = right.Take();
        if (leftCharacter != rightCharacter) return leftCharacter < rightCharacter ? -1 : 1;
        if (leftCharacter == 0) return 0;
    }
}

void* APS5_VABI Transform(void* result, const LibcxxFacet* self, const char* first, const char* last) {
    return ClassicVtable().methods.transform(result, self, first, TextReader(first, last).TextEnd());
}

}

namespace GuestLocale {

LibcxxFacet* LibcxxNamedCollate_nid_no_patch() {
    static const LibcException::TypeRecord type{
        reinterpret_cast<const void* const*>(&_ZTVN10__cxxabiv120__si_class_type_infoE_nid_postfix) + 2,
        "NSt3__114collate_bynameIcEE", ClassicVtable().type,
    };
    static const NamedCollateVtable vtable{
        0, &type, {ClassicVtable().methods.base, Compare, Transform, ClassicVtable().methods.hash},
    };
    static LibcxxFacet facet{&vtable.methods.base, 1};
    return &facet;
}

}
