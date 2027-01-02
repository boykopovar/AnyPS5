#pragma once

#include "prx/libSceNKWebKit/src/LoadError.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace NKWebKit {

struct LocalFile {
    std::vector<std::uint8_t> bytes;
    std::optional<LoadError> error;
};

class OpenFile {
public:
    explicit OpenFile(const WtfAbi::String& path);
    OpenFile(const OpenFile&) = delete;
    OpenFile& operator=(const OpenFile&) = delete;
    ~OpenFile();

    bool IsOpen() const;
    bool IsDevice() const;
    std::optional<std::size_t> Read(void* buffer, std::size_t size) const;
    std::vector<std::uint8_t> ReadAll() const;

private:
    int handle;
};

bool IsDeviceFile(const WtfAbi::String& path);
bool IsLocalFile(const WtfAbi::URL& url);
std::optional<std::string> PathOfLocalFile(const WtfAbi::URL& url);
std::string MimeTypeOfLocalFile(const WtfAbi::URL& url);
LocalFile ReadLocalFile(const WtfAbi::URL& url, const char* caller);

}  // namespace NKWebKit
