#include "ResourceLocale.hpp"
#include "unicode/uloc.h"
#include <utility>

namespace {

thread_local const char* resourceLocale = nullptr;

const char* ResourceDefaultLocale() {
    return resourceLocale ? resourceLocale : uloc_getDefault();
}

}

Icu::ResourceLocale::ResourceLocale(const char* locale) : previous(std::exchange(resourceLocale, locale)) {}
Icu::ResourceLocale::~ResourceLocale() {
    resourceLocale = previous;
}

#undef uloc_getDefault
#define uloc_getDefault ResourceDefaultLocale
#include "uresbund.cpp"
#undef uloc_getDefault
