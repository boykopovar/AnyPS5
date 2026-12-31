#pragma once

#include "prx/libSceNKWebKit/src/LocalFile.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace NKWebKit {

struct RequestBody {
    struct Part {
        std::vector<std::uint8_t> bytes;
        std::optional<std::string> filePath;
    };

    std::vector<Part> parts;
    std::uint64_t length = 0;
    bool isStream = false;
};

class RequestBodyReader {
public:
    explicit RequestBodyReader(const RequestBody& source) : body(source) {}
    std::optional<std::size_t> Read(char* buffer, std::size_t size);

private:
    std::optional<std::size_t> readPart(const RequestBody::Part& part, char* buffer, std::size_t size);

    const RequestBody& body;
    std::size_t position = 0;
    std::size_t offset = 0;
    std::optional<OpenFile> file;
};

}  // namespace NKWebKit
