#pragma once

namespace Icu {

class ResourceLocale {
    const char* previous;
public:
    explicit ResourceLocale(const char* locale);
    ~ResourceLocale();
    ResourceLocale(const ResourceLocale&) = delete;
    ResourceLocale& operator=(const ResourceLocale&) = delete;
};

}
