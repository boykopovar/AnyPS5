#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <numeric>
#include <string>
#include <vector>

namespace {

using LongDouble = long double;
using Wide = __int128;

struct Unit {
    int segmentBits;
    int squareShift;
    std::int64_t coarse;
    std::int64_t narrow;
    std::int64_t wide;
    int switchBits;
    int extensionBits;
    int cubicBits;
    int keep;
    int reference;
};

constexpr Unit ReciprocalUnit{18, 1, 64, 32, 64, 29, 6, 2, 18, -1};
constexpr Unit RootReciprocalUnit{18, 1, 128, 32, 64, 29, 6, 2, 17, -1};
constexpr Unit RootUnit{19, 2, 64, 64, 128, 30, 5, 1, 17, 0};

const Unit& UnitOf(const std::string& op) {
    if (op == "rcp") return ReciprocalUnit;
    if (op == "rsq") return RootReciprocalUnit;
    if (op == "sqrt") return RootUnit;
    std::fprintf(stderr, "unknown operation %s\n", op.c_str());
    std::exit(2);
}

Wide FloorDiv(Wide value, Wide divisor) { return value >= 0 ? value / divisor : -((-value + divisor - 1) / divisor); }
std::int64_t FloorDiv64(std::int64_t value, std::int64_t divisor) { return value >= 0 ? value / divisor : -((-value + divisor - 1) / divisor); }

Wide RoundEven(Wide value, Wide divisor) {
    const Wide quotient = FloorDiv(value, divisor);
    const Wide remainder = value - quotient * divisor;
    const Wide half = divisor / 2;
    if (remainder > half) return quotient + 1;
    if (remainder < half) return quotient;
    return (quotient & 1) ? quotient + 1 : quotient;
}

void Solve(std::vector<std::vector<LongDouble>> a, std::vector<LongDouble> b, std::vector<LongDouble>& x) {
    const int n = static_cast<int>(b.size());
    for (int column = 0; column < n; ++column) {
        int pivot = column;
        for (int row = column + 1; row < n; ++row) {
            if (fabsl(a[row][column]) > fabsl(a[pivot][column])) pivot = row;
        }
        std::swap(a[column], a[pivot]);
        std::swap(b[column], b[pivot]);
        for (int row = 0; row < n; ++row) {
            if (row == column) continue;
            const LongDouble factor = a[row][column] / a[column][column];
            for (int k = column; k < n; ++k) a[row][k] -= factor * a[column][k];
            b[row] -= factor * b[column];
        }
    }
    x.resize(n);
    for (int i = 0; i < n; ++i) x[i] = b[i] / a[i][i];
}

struct Fit {
    std::int64_t base = 0;
    std::int64_t slope = 0;
    std::int64_t divisor = 0;
    std::int64_t step = 0;
    std::int64_t cubic = 0;
    std::int64_t phase = 0;
    std::int64_t curve = 0;
};

class Solver {
public:
    Solver(const Unit& unit, std::vector<std::int64_t> values) : unit(unit), values(std::move(values)), segment(1u << unit.segmentBits) {}

    std::int64_t Square(std::uint32_t t) const {
        const std::uint64_t root = t >> unit.squareShift;
        return static_cast<std::int64_t>((root * root) >> 10);
    }

    std::int64_t Coarse(std::int64_t base, std::int64_t slope, std::uint32_t t) const {
        const Wide product = static_cast<Wide>(slope) * t;
        const Wide magnitude = product < 0 ? -product : product;
        const std::int64_t quantum = magnitude < (static_cast<Wide>(1) << (unit.switchBits + unit.segmentBits)) ? unit.narrow : unit.wide;
        const Wide linear = RoundEven(product, static_cast<Wide>(quantum) << unit.segmentBits) * quantum;
        return static_cast<std::int64_t>(RoundEven(static_cast<Wide>(base) + linear, unit.coarse)) * unit.coarse;
    }

    std::int64_t Model(const Fit& fit, std::uint32_t t) const {
        const std::int64_t weight = fit.curve + fit.step * FloorDiv64(fit.cubic * static_cast<std::int64_t>(t) + fit.phase, fit.divisor);
        const Wide product = static_cast<Wide>(weight) * Square(t);
        const Wide magnitude = product < 0 ? -product : product;
        int shift = 24;
        while (magnitude >= (static_cast<Wide>(1) << (shift + 24))) ++shift;
        return Coarse(fit.base, fit.slope, t) + static_cast<std::int64_t>(RoundEven(product, static_cast<Wide>(1) << shift) << (shift - 24));
    }

    bool Segment(std::uint32_t index, Fit& result, long& mismatches) const {
        const std::uint32_t first = index == 0;
        const auto value = [&](std::uint32_t t) { return values[index * segment + t]; };
        std::vector<std::vector<LongDouble>> a(4, std::vector<LongDouble>(4, 0));
        std::vector<LongDouble> b(4, 0), coefficients, v(4);
        for (std::uint32_t t = first; t < segment; ++t) {
            const LongDouble s = ldexpl(static_cast<LongDouble>(Square(t)), -24), u = static_cast<LongDouble>(t) / segment;
            v = {1, u, s, s * u};
            for (int i = 0; i < 4; ++i) {
                for (int j = 0; j < 4; ++j) a[i][j] += v[i] * v[j];
                b[i] += v[i] * value(t);
            }
        }
        Solve(a, b, coefficients);
        const auto smooth = [&](std::uint32_t t) {
            const LongDouble s = ldexpl(static_cast<LongDouble>(Square(t)), -24), u = static_cast<LongDouble>(t) / segment;
            return coefficients[2] * s + coefficients[3] * s * u;
        };
        LongDouble sx = 0, sy = 0;
        for (std::uint32_t t = first; t < 65536; ++t) {
            const LongDouble r = static_cast<LongDouble>(value(t)) - smooth(t);
            const LongDouble angle = 2 * M_PIl * (r / unit.coarse - floorl(r / unit.coarse));
            sx += cosl(angle);
            sy += sinl(angle);
        }
        const LongDouble phase = atan2l(sy, sx) / (2 * M_PIl) * unit.coarse;
        std::vector<std::int64_t> coarse(segment);
        std::vector<std::uint32_t> sure;
        for (std::uint32_t t = first; t < segment; ++t) {
            const LongDouble steps = (static_cast<LongDouble>(value(t)) - smooth(t) - phase) / unit.coarse;
            const std::int64_t nearest = llroundl(steps);
            coarse[t] = nearest * unit.coarse;
            if (fabsl(steps - nearest) < 0.3L && t < 65536) sure.push_back(t);
        }
        if (sure.size() < 1000) return false;
        std::vector<std::uint32_t> order = sure;
        for (std::size_t i = 0; i < order.size(); ++i) std::swap(order[i], order[(i * 2654435761ull) % order.size()]);
        const std::int64_t slopeGuess = llroundl(coefficients[1]);
        const std::int64_t baseGuess = (llroundl(coefficients[0]) / unit.coarse) * unit.coarse;
        std::int64_t slope = 0, base = 0;
        bool found = false;
        for (std::int64_t distance = 0; distance <= 3000 && !found; ++distance) {
            for (const int sign : {1, -1}) {
                const std::int64_t candidate = slopeGuess + sign * distance;
                if ((distance == 0 && sign == -1) || candidate % 256 != 0) continue;
                for (std::int64_t c0 = baseGuess - 256; c0 <= baseGuess + 256 && !found; ++c0) {
                    bool good = true;
                    int tried = 0;
                    for (const std::uint32_t t : order) {
                        if (Coarse(c0, candidate, t) != coarse[t]) {
                            good = false;
                            break;
                        }
                        if (++tried > 4000) break;
                    }
                    if (!good) continue;
                    if (std::all_of(sure.begin(), sure.end(), [&](std::uint32_t t) { return Coarse(c0, candidate, t) == coarse[t]; })) {
                        found = true;
                        slope = candidate;
                        base = c0;
                    }
                }
                if (found) break;
            }
        }
        if (!found) return false;
        const LongDouble cubicStep = coefficients[3] / segment;
        Fit best;
        long bestMismatches = 1L << 40;
        bool exact = false;
        std::vector<std::uint32_t> ts;
        std::vector<std::int64_t> weights;
        for (const std::int64_t granule : {1, 2, 4}) {
            if (exact) break;
            ts.clear();
            weights.clear();
            const std::uint32_t start = 150000u << (unit.segmentBits - 18);
            for (std::uint32_t t = start; t < start + 6000; ++t) {
                const std::int64_t rest = value(t) - Coarse(base, slope, t), s = Square(t);
                const Wide low = (static_cast<Wide>(rest) << 24) - (static_cast<Wide>(1) << 23);
                const Wide high = (static_cast<Wide>(rest) << 24) + (static_cast<Wide>(1) << 23);
                const auto least = static_cast<std::int64_t>(FloorDiv(low + static_cast<Wide>(s) * granule - 1, static_cast<Wide>(s) * granule));
                const auto most = static_cast<std::int64_t>(FloorDiv(high, static_cast<Wide>(s) * granule));
                if (least == most) {
                    ts.push_back(t);
                    weights.push_back(least * granule);
                }
            }
            std::int64_t gcd = 0;
            for (std::size_t i = 1; i < weights.size(); ++i) gcd = std::gcd(gcd, std::llabs(weights[i] - weights[i - 1]));
            if (ts.size() < 100 || gcd == 0) continue;
            for (const std::int64_t step : {gcd, static_cast<std::int64_t>(2), static_cast<std::int64_t>(1)}) {
                if (exact) break;
                if (gcd % step) continue;
                for (std::int64_t divisor = 64; divisor <= 4096 && !exact; divisor *= 2) {
                    const std::int64_t center = llroundl(cubicStep * divisor / step);
                    const std::int64_t reach = 2 + divisor / 512;
                    for (std::int64_t cubic = center - reach; cubic <= center + reach && !exact; ++cubic) {
                        for (std::int64_t offset = 0; offset < divisor && !exact; ++offset) {
                            const std::int64_t curve = weights[0] - step * FloorDiv64(cubic * static_cast<std::int64_t>(ts[0]) + offset, divisor);
                            bool consistent = true;
                            for (std::size_t i = 1; i < ts.size() && consistent; ++i) {
                                consistent = weights[i] - step * FloorDiv64(cubic * static_cast<std::int64_t>(ts[i]) + offset, divisor) == curve;
                            }
                            if (!consistent) continue;
                            const Fit fit{base, slope, divisor, step, cubic, offset, curve};
                            long bad = 0;
                            for (std::uint32_t t = first; t < segment; ++t) {
                                if (value(t) != Model(fit, t) && ++bad >= bestMismatches) break;
                            }
                            if (bad < bestMismatches) {
                                bestMismatches = bad;
                                best = fit;
                            }
                            exact = bad == 0;
                        }
                    }
                }
            }
        }
        if (best.divisor == 0) return false;
        result = best;
        mismatches = bestMismatches;
        return true;
    }

    const Unit& unit;
    std::vector<std::int64_t> values;
    std::uint32_t segment;
};

std::vector<std::uint64_t> ReadWords(const char* path) {
    FILE* file = std::fopen(path, "rb");
    if (!file) {
        std::fprintf(stderr, "cannot open %s\n", path);
        std::exit(2);
    }
    std::vector<std::uint64_t> words;
    std::uint64_t word = 0;
    while (std::fread(&word, sizeof(word), 1, file) == 1) words.push_back(word);
    const bool complete = std::feof(file) && !std::ferror(file) && std::ftell(file) == static_cast<long>(words.size() * sizeof(word));
    std::fclose(file);
    if (!complete) {
        std::fprintf(stderr, "%s: read error or partial word\n", path);
        std::exit(2);
    }
    return words;
}

int SolveCommand(const std::string& op, const char* recording) {
    const Unit& unit = UnitOf(op);
    const auto outputs = ReadWords(recording);
    if (outputs.size() != (1u << 23)) {
        std::fprintf(stderr, "%s: expected 2^23 results, found %zu\n", recording, outputs.size());
        return 2;
    }
    std::vector<std::int64_t> values(outputs.size());
    for (std::size_t i = 0; i < outputs.size(); ++i) {
        const int exponent = static_cast<int>((outputs[i] >> 52) & 0x7ff) - 1023;
        const int shift = exponent - unit.reference;
        if ((outputs[i] >> 63) != 0 || shift < 0 || shift > 1) {
            std::fprintf(stderr, "%s: result %zu is %016llx, outside the range of a %s full sweep\n", recording, i, static_cast<unsigned long long>(outputs[i]), op.c_str());
            return 2;
        }
        if ((outputs[i] & ((1ull << unit.keep) - 1)) != 0) {
            std::fprintf(stderr, "%s: result %zu is %016llx, which sets bits below the %s datapath\n", recording, i, static_cast<unsigned long long>(outputs[i]), op.c_str());
            return 2;
        }
        const std::uint64_t significand = (outputs[i] & 0xfffffffffffffull) | (1ull << 52);
        values[i] = static_cast<std::int64_t>((significand >> unit.keep) << shift);
    }
    const Solver solver(unit, std::move(values));
    const std::uint32_t segments = 1u << (23 - unit.segmentBits);
    int failed = 0;
    for (std::uint32_t index = 0; index < segments; ++index) {
        Fit fit;
        long mismatches = 0;
        if (!solver.Segment(index, fit, mismatches) || mismatches != 0) {
            std::fprintf(stderr, "%s segment %u: no exact fit\n", recording, index);
            ++failed;
            continue;
        }
        if (std::printf("%u %lld %lld %lld %lld %lld %lld %lld\n", index, static_cast<long long>(fit.base), static_cast<long long>(fit.slope), static_cast<long long>(fit.curve),
                        static_cast<long long>(fit.step), static_cast<long long>(fit.cubic), static_cast<long long>(fit.phase), static_cast<long long>(fit.divisor)) < 0 ||
            std::fflush(stdout) != 0) {
            std::fprintf(stderr, "%s segment %u: cannot write the fitted row\n", recording, index);
            return 2;
        }
    }
    return failed == 0 ? 0 : 1;
}

struct Row {
    std::int64_t base, slope, curve, cubic, divisor;
};

constexpr std::uint64_t Sign = 1ull << 63, Infinity = 0x7ff0000000000000ull, Fraction = (1ull << 52) - 1, DefaultNan = 0xfff8000000000000ull;

std::int64_t Internal(const Row& row, const Unit& unit, std::int64_t t, std::int64_t extension, std::int64_t linearExtension) {
    const int k = unit.extensionBits;
    const std::int64_t product = row.slope * ((t << k) | linearExtension);
    const std::int64_t quantum = std::llabs(product) < (1ll << (unit.switchBits + unit.segmentBits + k)) ? unit.narrow : unit.wide;
    const std::int64_t coarse = static_cast<std::int64_t>(RoundEven(row.base + RoundEven(product, quantum << (unit.segmentBits + k)) * quantum, unit.coarse)) * unit.coarse;
    const std::int64_t root = t >> unit.squareShift, square = (root * root) >> 10;
    const std::int64_t step = ((t << k) | extension) >> (k - unit.cubicBits);
    const std::int64_t weight = row.curve + 2 * static_cast<std::int64_t>(RoundEven(row.cubic * (step + 1), row.divisor << unit.cubicBits));
    const std::int64_t product2 = weight * square;
    int shift = 24;
    while (std::llabs(product2) >= (1ll << (shift + 24))) ++shift;
    return coarse + (static_cast<std::int64_t>(RoundEven(product2, 1ll << shift)) << (shift - 24));
}

std::uint64_t Make(std::uint64_t sign, std::int64_t value, int power) {
    const auto bits = static_cast<std::uint64_t>(value);
    const int lead = 63 - __builtin_clzll(bits);
    const int exponent = lead + power;
    if (exponent > 1023) return sign | Infinity;
    if (exponent >= -1022) return sign | (static_cast<std::uint64_t>(exponent + 1023) << 52) | ((bits << (52 - lead)) & Fraction);
    const int shift = -1074 - power;
    if (shift >= 64) return sign;
    return sign | (shift <= 0 ? bits << -shift : bits >> shift);
}

std::uint64_t Nudge(std::uint64_t bits, bool up) {
    const std::uint64_t magnitude = bits & ~Sign;
    if (magnitude == 0 || magnitude == Infinity) return bits;
    return (bits & Sign) | (up ? magnitude + 1 : magnitude - 1);
}

struct Tables {
    std::vector<Row> reciprocal, rootReciprocal[2], root[2];
};

std::uint64_t Evaluate(const Tables& tables, const std::string& op, std::uint64_t x) {
    const std::uint64_t sign = x & Sign;
    const int field = static_cast<int>((x >> 52) & 0x7ff);
    std::uint64_t fraction = x & Fraction;
    if (field == 0x7ff && fraction) return x;
    const bool infinite = field == 0x7ff;
    int exponent = field - 1023;
    if (field == 0) {
        if (!fraction) return op == "sqrt" ? sign : sign | Infinity;
        const int shift = __builtin_clzll(fraction) - 11;
        fraction = (fraction << shift) & Fraction;
        exponent = -1022 - shift;
    }
    const auto top = static_cast<std::int64_t>(fraction >> 29);
    const bool lowOnly = (fraction >> 23) == 0 && fraction;
    if (op == "rcp") {
        if (infinite) return sign;
        if (lowOnly) return Nudge(Make(sign, 1, -exponent), false);
        if (fraction == Fraction) return Nudge(Make(sign, 1, -exponent - 1), true);
        const std::int64_t extension = (fraction >> 23) & 63;
        const std::int64_t value = fraction == 0 ? 1ll << 35 : Internal(tables.reciprocal[top >> 18], ReciprocalUnit, top & 0x3ffff, extension, extension);
        return Make(sign, value, -35 - exponent);
    }
    if (sign) return DefaultNan;
    const int parity = exponent & 1, half = (exponent - parity) / 2;
    if (op == "rsq") {
        if (infinite) return 0;
        if (parity == 0 && lowOnly) return Nudge(Make(0, 1, -half), false);
        const auto segment = static_cast<std::size_t>(top >> 18);
        const std::int64_t extension = (fraction >> 23) & 63;
        const std::int64_t value = (fraction == 0 && parity == 0) ? 1ll << 36 : Internal(tables.rootReciprocal[parity][segment], RootReciprocalUnit, top & 0x3ffff, extension, segment == 31 ? (extension & 15) : extension);
        return Make(0, value, -36 - half);
    }
    if (infinite) return Infinity;
    const std::int64_t extension = (fraction >> 24) & 31;
    return Make(0, Internal(tables.root[parity][top >> 19], RootUnit, top & 0x7ffff, extension, extension), -35 + half);
}

bool Denormal(std::uint64_t bits) { return (bits & Infinity) == 0 && (bits & Fraction) != 0; }

std::uint64_t EvaluateMode(const Tables& tables, const std::string& op, std::uint64_t x, bool keep) {
    if (keep) return Evaluate(tables, op, x);
    const std::uint64_t input = Denormal(x) ? x & Sign : x;
    const std::uint64_t result = Evaluate(tables, op, input);
    return Denormal(result) ? result & Sign : result;
}

Tables ReadTables(const char* path) {
    FILE* file = std::fopen(path, "r");
    if (!file) {
        std::fprintf(stderr, "cannot open %s\n", path);
        std::exit(2);
    }
    Tables tables;
    char name[16];
    int parity = 0;
    long long base, slope, curve, cubic, divisor;
    while (std::fscanf(file, "%15s %d %lld %lld %lld %lld %lld", name, &parity, &base, &slope, &curve, &cubic, &divisor) == 7) {
        const Row row{base, slope, curve, cubic, divisor};
        const std::string op = name;
        if ((op != "rcp" && op != "rsq" && op != "sqrt") || parity < 0 || parity > (op == "rcp" ? 0 : 1)) {
            std::fprintf(stderr, "%s: invalid row %s %d\n", path, name, parity);
            std::exit(2);
        }
        if (op == "rcp") tables.reciprocal.push_back(row);
        else if (op == "rsq") tables.rootReciprocal[parity].push_back(row);
        else tables.root[parity].push_back(row);
    }
    std::fclose(file);
    if (tables.reciprocal.size() != 32 || tables.rootReciprocal[0].size() != 32 || tables.rootReciprocal[1].size() != 32 || tables.root[0].size() != 16 || tables.root[1].size() != 16) {
        std::fprintf(stderr, "%s: expected 32 rcp, 2 x 32 rsq and 2 x 16 sqrt rows\n", path);
        std::exit(2);
    }
    return tables;
}

int CheckCommand(const char* tablePath, const std::string& op, bool keep, const char* recording, std::size_t samples) {
    const Tables tables = ReadTables(tablePath);
    const auto words = ReadWords(recording);
    if (samples == 0 || words.size() % 2 != 0 || words.size() / 2 != samples) {
        std::fprintf(stderr, "%s: expected %zu input and result pairs, found %zu words\n", recording, samples, words.size());
        return 2;
    }
    long mismatches = 0;
    for (std::size_t i = 0; i + 1 < words.size(); i += 2) {
        const std::uint64_t expected = EvaluateMode(tables, op, words[i], keep);
        if (expected != words[i + 1] && mismatches++ < 5) {
            std::fprintf(stderr, "%s x=%016llx hardware %016llx model %016llx\n", op.c_str(), static_cast<unsigned long long>(words[i]), static_cast<unsigned long long>(words[i + 1]),
                         static_cast<unsigned long long>(expected));
        }
    }
    std::printf("%s %s: %ld of %zu differ\n", op.c_str(), recording, mismatches, words.size() / 2);
    return mismatches == 0 ? 0 : 1;
}

}

int UnitsCommand(const std::string& op) {
    const Unit& unit = UnitOf(op);
    const auto log = [](std::int64_t value) { return 63 - __builtin_clzll(static_cast<unsigned long long>(value)); };
    if (std::printf("%d %d %d %d %d %d %d %d\n", unit.segmentBits, unit.squareShift, log(unit.coarse), log(unit.narrow), log(unit.wide), unit.switchBits, unit.extensionBits, unit.cubicBits) < 0 ||
        std::fflush(stdout) != 0) {
        return 2;
    }
    return 0;
}

int main(int argc, char** argv) {
    if (argc == 4 && std::strcmp(argv[1], "solve") == 0) return SolveCommand(argv[2], argv[3]);
    if (argc == 3 && std::strcmp(argv[1], "units") == 0) return UnitsCommand(argv[2]);
    if (argc == 7 && std::strcmp(argv[1], "check") == 0) return CheckCommand(argv[2], argv[3], std::strcmp(argv[4], "keep") == 0, argv[5], std::strtoull(argv[6], nullptr, 10));
    std::fprintf(stderr, "usage: solve solve <rcp|rsq|sqrt> <recording> | solve units <rcp|rsq|sqrt> | solve check <tables> <rcp|rsq|sqrt> <keep|flush> <pairs> <count>\n");
    return 2;
}
