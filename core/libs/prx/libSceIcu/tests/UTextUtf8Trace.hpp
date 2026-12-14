#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

struct Utf8Case {
    std::string bytes;
    bool terminated;
};

std::vector<Utf8Case> Utf8Cases();

inline std::int64_t HashUnits(const char16_t* units, std::int64_t count) {
    std::uint64_t hash = 1469598103934665603ull;
    for (std::int64_t index = 0; index < count; ++index) hash = (hash ^ units[index]) * 1099511628211ull;
    return static_cast<std::int64_t>(hash);
}
std::vector<std::int64_t> HostUtf8Trace(const Utf8Case& item);
std::vector<std::int64_t> HostUtf8OpenTrace();

template<typename Api>
std::int64_t ExtraOffset(const typename Api::Text* text, const void* pointer) {
    if (!pointer || !text->pExtra) return -1;
    return static_cast<const char*>(pointer) - reinterpret_cast<const char*>(text->pExtra);
}

template<typename Api>
void AppendFields(const typename Api::Text* text, std::vector<std::int64_t>& out) {
    out.insert(out.end(), {text->chunkNativeStart, text->chunkNativeLimit, text->chunkOffset, text->chunkLength,
        text->nativeIndexingLimit, text->providerProperties, text->flags, text->extraSize, text->sizeOfStruct, text->a,
        text->b, text->c, ExtraOffset<Api>(text, text->p), ExtraOffset<Api>(text, text->q),
        ExtraOffset<Api>(text, text->chunkContents),
        HashUnits(reinterpret_cast<const char16_t*>(text->chunkContents), text->chunkLength)});
}

template<typename Api>
class Utf8Tracer {
public:
    explicit Utf8Tracer(std::vector<std::int64_t>& output) : out(output) {}

    void Open(const Utf8Case& item) {
        Close();
        std::int32_t status = 0;
        const auto length = item.terminated ? -1 : static_cast<std::int64_t>(item.bytes.size());
        text = Api::Open(item.terminated ? terminated.data() + Padding : item.bytes.data(), length, &status);
        out.push_back(status);
        Fields();
    }

    void Run(const Utf8Case& item) {
        terminated.assign(Padding, '\x80');
        terminated += item.bytes;
        terminated.push_back('\0');
        const auto size = static_cast<std::int64_t>(item.bytes.size());

        Open(item);
        out.push_back(Api::IsLengthExpensive(text));
        Extract(0, 5, 16);
        Extract(-1, 5, 16);
        out.push_back(Api::GetNativeIndex(text));
        Fields();

        Open(item);
        for (int step = 0; step <= size + 2; ++step) {
            out.push_back(Api::Next32(text));
            out.push_back(Api::GetNativeIndex(text));
            Fields();
        }
        out.push_back(Api::IsLengthExpensive(text));
        out.push_back(Api::NativeLength(text));

        Open(item);
        Api::SetNativeIndex(text, size + 1000);
        Fields();
        for (int step = 0; step <= size + 2; ++step) {
            out.push_back(Api::Previous32(text));
            out.push_back(Api::GetNativeIndex(text));
            Fields();
        }

        Open(item);
        for (std::int64_t index = -2; index <= size + 2; ++index) {
            out.push_back(Api::Char32At(text, index));
            out.push_back(Api::GetNativeIndex(text));
            out.push_back(Api::Next32From(text, index));
            out.push_back(Api::GetNativeIndex(text));
            Fields();
            out.push_back(Api::Previous32From(text, index));
            out.push_back(Api::GetNativeIndex(text));
            Fields();
            Api::SetNativeIndex(text, index);
            out.push_back(Api::GetNativeIndex(text));
            out.push_back(Api::Current32(text));
            out.push_back(Api::GetPreviousNativeIndex(text));
            Fields();
        }

        Open(item);
        std::uint32_t seed = 0x9e3779b9u ^ static_cast<std::uint32_t>(size * 2654435761u);
        const auto next = [&seed](std::uint32_t range) {
            seed = seed * 1664525u + 1013904223u;
            return static_cast<std::int64_t>((seed >> 8) % range);
        };
        const auto span = static_cast<std::uint32_t>(size + 6);
        for (int step = 0; step < 400; ++step) {
            const std::int64_t index = next(span) - 2;
            switch (next(9)) {
            case 0: out.push_back(Api::Next32(text)); break;
            case 1: out.push_back(Api::Previous32(text)); break;
            case 2: out.push_back(Api::MoveIndex32(text, static_cast<std::int32_t>(next(81)) - 40)); break;
            case 3: out.push_back(Api::Char32At(text, index)); break;
            case 4: out.push_back(Api::Next32From(text, index)); break;
            case 5: out.push_back(Api::Previous32From(text, index)); break;
            case 6: Api::SetNativeIndex(text, index); break;
            case 7: out.push_back(Api::GetPreviousNativeIndex(text)); break;
            default: Extract(index, index + next(40) - 4, static_cast<std::int32_t>(next(12))); break;
            }
            out.push_back(Api::GetNativeIndex(text));
            Fields();
        }

        Open(item);
        const std::int64_t stride = size > 40 ? size / 20 : 1;
        for (std::int64_t start = -1; start <= size + 1; start += stride) {
            for (std::int64_t limit = -1; limit <= size + 1; limit += stride) {
                for (const std::int32_t capacity : {0, 3, 80}) Extract(start, limit, capacity);
            }
        }

        for (const bool deep : {false, true}) {
            Open(item);
            Api::MoveIndex32(text, 7);
            std::int32_t status = 0;
            auto* copy = Api::Clone(text, deep, &status);
            out.push_back(status);
            out.push_back(Api::GetNativeIndex(copy));
            Api::Close(text);
            text = copy;
            Fields();
            for (int step = 0; step <= size + 2; ++step) out.push_back(Api::Next32(text));
            for (int step = 0; step <= size + 2; ++step) out.push_back(Api::Previous32(text));
            Fields();
        }
        Close();
    }

    ~Utf8Tracer() {
        Close();
    }

private:
    static constexpr std::size_t Padding = 4;

    void Close() {
        if (text) Api::Close(text);
        text = nullptr;
    }

    void Extract(std::int64_t start, std::int64_t limit, std::int32_t capacity) {
        char16_t units[80];
        for (auto& unit : units) unit = 0xfffe;
        std::int32_t status = 0;
        out.push_back(Api::Extract(text, start, limit, capacity ? units : nullptr, capacity, &status));
        out.push_back(status);
        out.push_back(HashUnits(units, 80));
        out.push_back(Api::GetNativeIndex(text));
        Fields();
    }

    void Fields() {
        if (!text) {
            out.push_back(-1);
            return;
        }
        Api::Fields(text, out);
    }

    std::vector<std::int64_t>& out;
    typename Api::Text* text = nullptr;
    std::string terminated;
};

template<typename Api>
std::vector<std::int64_t> Utf8OpenTrace() {
    std::vector<std::int64_t> out;
    const char bytes[] = "ab\xc3\xa9";
    const struct {
        const char* source;
        std::int64_t length;
        std::int32_t status;
    } cases[] = {
        {nullptr, 0, 0}, {nullptr, 5, 0}, {nullptr, -1, 0}, {bytes, -2, 0}, {bytes, 0x80000000ll, 0},
        {bytes, 0x7fffffffll, 0}, {bytes, 4, 0}, {bytes, -1, 0}, {bytes, 4, 15}, {bytes, 4, -124},
    };
    for (const auto& item : cases) {
        std::int32_t status = item.status;
        auto* text = Api::Open(item.source, item.length, &status);
        out.push_back(text != nullptr);
        out.push_back(status);
        if (text) {
            Api::Fields(text, out);
            out.push_back(Api::NativeLength(text));
            Api::Close(text);
        }
    }
    return out;
}
