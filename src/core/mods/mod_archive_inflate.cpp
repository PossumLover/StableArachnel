#include <QByteArray>
#include <QByteArrayView>

#include <algorithm>
#include <array>
#include <span>

namespace arachnel::mods::archive {
namespace {

// ZIP method 8 is raw RFC 1951, without the zlib framing expected by qUncompress.
class Bits {
public:
    explicit Bits(QByteArrayView bytes) : data(bytes) {}

    int take(int count)
    {
        while (available < count) {
            if (pos == data.size()) {
                valid = false;
                return 0;
            }
            buffer |= quint32(quint8(data[pos++])) << available;
            available += 8;
        }
        const int value = buffer & ((1u << count) - 1);
        buffer >>= count;
        available -= count;
        return value;
    }

    void align() { take(available % 8); }
    bool done() const { return valid && pos == data.size(); }
    bool valid = true;

private:
    QByteArrayView data;
    qsizetype pos = 0;
    quint32 buffer = 0;
    int available = 0;
};

struct Codes {
    std::array<int, 16> counts{};
    std::array<int, 288> symbols{};

    bool build(std::span<const int> lengths, bool allowSingle = true)
    {
        for (int length : lengths)
            ++counts[length];
        int free = 1;
        std::array<int, 16> offsets{};
        for (int n = 1; n <= 15; ++n) {
            free = 2 * free - counts[n];
            if (free < 0)
                return false;
            if (n < 15)
                offsets[n + 1] = offsets[n] + counts[n];
        }
        if (free && !(allowSingle && counts[1] + counts[0] == int(lengths.size())))
            return false;
        for (int i = 0; i < int(lengths.size()); ++i) {
            if (lengths[i])
                symbols[offsets[lengths[i]]++] = i;
        }
        return true;
    }

    int decode(Bits& bits) const
    {
        // Canonical codes of each length form a contiguous range.
        int index = 0;
        int code = 0;
        for (int n = 1; n <= 15; ++n) {
            code = 2 * code + bits.take(1);
            if (code < counts[n])
                return symbols[index + code];
            index += counts[n];
            code -= counts[n];
        }
        return -1;
    }
};

bool dynamicCodes(Bits& bits, Codes& literals, Codes& distances)
{
    const int nl = 257 + bits.take(5);
    const int nd = 1 + bits.take(5);
    const int nc = 4 + bits.take(4);
    if (nl > 286 || nd > 32)
        return false;
    constexpr int order[] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    int sizes[19]{};
    for (int i = 0; i < nc; ++i)
        sizes[order[i]] = bits.take(3);
    Codes lengths;
    if (!lengths.build(sizes, false))
        return false;
    int table[318]{};
    for (int i = 0; i < nl + nd;) {
        const int symbol = lengths.decode(bits);
        if (symbol < 0 || (symbol == 16 && !i))
            return false;
        int repeat = 1;
        if (symbol == 16)
            repeat = 3 + bits.take(2);
        else if (symbol == 17)
            repeat = 3 + bits.take(3);
        else if (symbol == 18)
            repeat = 11 + bits.take(7);
        if (!bits.valid || repeat > nl + nd - i)
            return false;
        const int value = symbol == 16 ? table[i - 1] : (symbol < 16 ? symbol : 0);
        std::fill_n(table + i, repeat, value);
        i += repeat;
    }
    return table[256] && literals.build({table, size_t(nl)})
        && distances.build({table + nl, size_t(nd)});
}

void fixedCodes(Codes& literals, Codes& distances)
{
    int lengths[288];
    std::fill_n(lengths, 144, 8);
    std::fill_n(lengths + 144, 112, 9);
    std::fill_n(lengths + 256, 24, 7);
    std::fill_n(lengths + 280, 8, 8);
    literals.build(lengths);
    std::fill_n(lengths, 32, 5);
    distances.build({lengths, 32});
}

bool copyMatch(Bits& bits, const Codes& distances, int idx, QByteArray& out, qsizetype limit)
{
    constexpr int bases[] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27,
                             31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    const int length = bases[idx] + bits.take(idx < 8 || idx == 28 ? 0 : idx / 4 - 1);
    const int d = distances.decode(bits);
    if (d < 0 || d >= 30)
        return false;
    const int extra = d < 4 ? 0 : d / 2 - 1;
    const int back = d < 4 ? d + 1 : 1 + ((2 + d % 2) << extra) + bits.take(extra);
    if (!bits.valid || back > out.size() || length > limit - out.size())
        return false;
    // The source and destination can overlap (e.g. distance one repeats a byte).
    const qsizetype start = out.size();
    out.resizeForOverwrite(start + length);
    char* dest = out.data() + start;
    for (int i = 0; i < length; ++i)
        dest[i] = dest[i - back];
    return true;
}

bool compressedBlock(Bits& bits, int type, QByteArray& out, qsizetype limit)
{
    Codes literals, distances;
    if (type == 1)
        fixedCodes(literals, distances);
    else if (!dynamicCodes(bits, literals, distances))
        return false;
    while (bits.valid) {
        const int symbol = literals.decode(bits);
        if (symbol == 256)
            return bits.valid;
        if (symbol < 0 || symbol > 285 || out.size() >= limit)
            return false;
        if (symbol < 256)
            out.append(char(symbol));
        else if (!copyMatch(bits, distances, symbol - 257, out, limit))
            return false;
    }
    return false;
}

} // namespace

bool inflateRaw(QByteArrayView data, qsizetype expected, QByteArray& out)
{
    Bits bits(data);
    bool last = false;
    int blocks = 0;
    while (!last && bits.valid) {
        if (++blocks > 262144)
            return false;
        last = bits.take(1);
        const int type = bits.take(2);
        if (type == 3)
            return false;
        if (type) {
            if (!compressedBlock(bits, type, out, expected))
                return false;
        } else {
            bits.align();
            const int length = bits.take(16);
            if (bits.take(16) != (length ^ 0xffff) || length > expected - out.size())
                return false;
            for (int i = 0; i < length; ++i)
                out.append(char(bits.take(8)));
        }
    }
    return bits.done() && out.size() == expected;
}

} // namespace arachnel::mods::archive
