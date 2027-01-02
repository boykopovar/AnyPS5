#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_TOOLS_PASSSTREAM_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_TOOLS_PASSSTREAM_HPP

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace AgcDriver {

struct StreamedPass {
    struct Run {
        std::uint64_t address = 0;
        std::uint64_t bytes = 0;

        bool operator==(const Run&) const = default;
    };

    bool operator==(const StreamedPass&) const = default;

    std::vector<Run> runs;
    std::vector<std::byte> bytes;
};

class PassStream {
public:
    static PassStream Writer(const std::filesystem::path& target);
    static PassStream Reader(const std::filesystem::path& source);

    void Send(const std::string& name, const StreamedPass& pass);
    void Finish();
    StreamedPass Take(const std::string& name);
    void End();

private:
    struct Close {
        void operator()(std::FILE* file) const { std::fclose(file); }
    };

    explicit PassStream(std::FILE* opened);
    void write(const void* data, std::size_t bytes);
    template <class Value>
    bool read(std::vector<Value>& values, std::uint64_t count);
    std::optional<std::pair<std::string, StreamedPass>> next();

    std::unique_ptr<std::FILE, Close> file;
    std::map<std::string, StreamedPass> early;
    bool finished = false;
};

}

#endif
