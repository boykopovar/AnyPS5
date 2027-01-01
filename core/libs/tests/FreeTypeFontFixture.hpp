#ifndef CORE_LIBS_TESTS_FREETYPEFONTFIXTURE_HPP
#define CORE_LIBS_TESTS_FREETYPEFONTFIXTURE_HPP

#include <cstdint>
#include <initializer_list>
#include <utility>
#include <vector>

static void Put16(std::vector<unsigned char>& out, std::uint32_t value) {
    out.push_back(static_cast<unsigned char>(value >> 8));
    out.push_back(static_cast<unsigned char>(value));
}

static void Put32(std::vector<unsigned char>& out, std::uint32_t value) {
    Put16(out, value >> 16);
    Put16(out, value & 0xFFFFu);
}

static void PutAll16(std::vector<unsigned char>& out, std::initializer_list<int> values) {
    for (const int value : values) Put16(out, static_cast<std::uint32_t>(static_cast<std::uint16_t>(value)));
}

static std::vector<unsigned char> SquareGlyphFont(std::uint32_t codepoint, int width, bool symbolMap = false,
                                                 const std::vector<unsigned char>* gasp = nullptr, int squares = 1) {
    std::vector<unsigned char> head;
    Put32(head, 0x00010000u);
    Put32(head, 0x00010000u);
    Put32(head, 0);
    Put32(head, 0x5F0F3CF5u);
    PutAll16(head, {0x000B, 1000, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, width, 800, 0, 8, 2, 0, 0});
    std::vector<unsigned char> hhea;
    Put32(hhea, 0x00010000u);
    PutAll16(hhea, {800, -200, 0, width, 0, 0, width, 1, 0, 0, 0, 0, 0, 0, 0, 2});
    std::vector<unsigned char> maxp;
    Put32(maxp, 0x00010000u);
    PutAll16(maxp, {2, 4 * squares, squares, 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0});
    std::vector<unsigned char> hmtx;
    PutAll16(hmtx, {width, 0, width, 100});
    std::vector<unsigned char> glyf;
    if (squares == 1) {
        PutAll16(glyf, {1, 100, 0, width - 100, 700, 3, 0});
        glyf.insert(glyf.end(), {1, 1, 1, 1});
        PutAll16(glyf, {100, 0, width - 200, 0, 0, 700, 0, -700});
    } else {
        constexpr int columns = 46;
        const int rows = (squares + columns - 1) / columns;
        PutAll16(glyf, {squares, 0, 0, columns * 150, rows * 150});
        for (int i = 0; i < squares; ++i) PutAll16(glyf, {4 * i + 3});
        PutAll16(glyf, {0});
        glyf.insert(glyf.end(), static_cast<std::size_t>(4 * squares), static_cast<unsigned char>(1));
        std::vector<int> xs;
        std::vector<int> ys;
        for (int i = 0; i < squares; ++i) {
            const int x = (i % columns) * 150;
            const int y = (i / columns) * 150;
            xs.insert(xs.end(), {x, x + 100, x + 100, x});
            ys.insert(ys.end(), {y, y, y + 100, y + 100});
        }
        int previous = 0;
        for (const int x : xs) {
            PutAll16(glyf, {x - previous});
            previous = x;
        }
        previous = 0;
        for (const int y : ys) {
            PutAll16(glyf, {y - previous});
            previous = y;
        }
    }
    std::vector<unsigned char> loca;
    PutAll16(loca, {0, 0, static_cast<int>(glyf.size() / 2)});
    std::vector<unsigned char> cmap;
    PutAll16(cmap, {0, symbolMap ? 2 : 1, 3, 1});
    Put32(cmap, symbolMap ? 20 : 12);
    if (symbolMap) {
        PutAll16(cmap, {3, 0});
        Put32(cmap, 52);
    }
    PutAll16(cmap, {4, 32, 0, 4, 4, 1, 0, static_cast<int>(codepoint), 0xFFFF, 0, static_cast<int>(codepoint), 0xFFFF, 1 - static_cast<int>(codepoint), 1, 0, 0});
    if (symbolMap) {
        const int symbol = static_cast<int>(codepoint + 0xF000);
        PutAll16(cmap, {4, 32, 0, 4, 4, 1, 0, symbol, 0xFFFF, 0, symbol, 0xFFFF, 1 - symbol, 1, 0, 0});
    }
    std::vector<std::pair<const char*, const std::vector<unsigned char>*>> tables = {
        {"cmap", &cmap}, {"glyf", &glyf}, {"head", &head}, {"hhea", &hhea}, {"hmtx", &hmtx}, {"loca", &loca}, {"maxp", &maxp}};
    if (gasp) tables.insert(tables.begin() + 1, {"gasp", gasp});
    unsigned power = 1;
    unsigned selector = 0;
    while (power <= tables.size() / 2) {
        power *= 2;
        ++selector;
    }
    std::vector<unsigned char> font;
    Put32(font, 0x00010000u);
    PutAll16(font, {static_cast<int>(tables.size()), static_cast<int>(power * 16), static_cast<int>(selector),
                    static_cast<int>(tables.size() * 16 - power * 16)});
    std::uint32_t offset = 12 + static_cast<std::uint32_t>(tables.size()) * 16;
    for (const auto& [tag, data] : tables) {
        font.insert(font.end(), tag, tag + 4);
        Put32(font, 0);
        Put32(font, offset);
        Put32(font, static_cast<std::uint32_t>(data->size()));
        offset += (static_cast<std::uint32_t>(data->size()) + 3u) & ~3u;
    }
    for (const auto& [tag, data] : tables) {
        font.insert(font.end(), data->begin(), data->end());
        font.resize((font.size() + 3u) & ~std::size_t{3});
    }
    return font;
}

#endif
