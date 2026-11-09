#include "zip_read.hpp"

#include <cstring>
#include <fstream>
#include <iterator>

namespace dsc::tracker {
namespace {

// Decoder for canonical Huffman codes, in the style of zlib's puff.c.
struct Huffman {
    uint16_t count[16];
    uint16_t symbol[320];

    // lengths[i] = code length of symbol i (0 = unused). False when the code is over-subscribed.
    bool build(const uint8_t* lengths, int n) {
        std::memset(count, 0, sizeof(count));
        for (int i = 0; i < n; i++) {
            count[lengths[i]]++;
        }
        int left = 1;
        for (int len = 1; len < 16; len++) {
            left <<= 1;
            left -= count[len];
            if (left < 0) {
                return false;
            }
        }
        uint16_t offs[16];
        offs[1] = 0;
        for (int len = 1; len < 15; len++) {
            offs[len + 1] = static_cast<uint16_t>(offs[len] + count[len]);
        }
        for (int i = 0; i < n; i++) {
            if (lengths[i] != 0) {
                symbol[offs[lengths[i]]++] = static_cast<uint16_t>(i);
            }
        }
        return true;
    }
};

struct Bits {
    const uint8_t* data;
    size_t size;
    size_t pos = 0;
    uint32_t buf = 0;
    int cnt = 0;
    bool bad = false;

    uint32_t get(int need) {
        uint32_t v = buf;
        while (cnt < need) {
            if (pos >= size) {
                bad = true;
                return 0;
            }
            v |= static_cast<uint32_t>(data[pos++]) << cnt;
            cnt += 8;
        }
        buf = v >> need;
        cnt -= need;
        return v & ((1u << need) - 1);
    }

    int decode(const Huffman& h) {
        int code = 0;
        int first = 0;
        int index = 0;
        for (int len = 1; len < 16; len++) {
            code |= static_cast<int>(get(1));
            if (bad) {
                return -1;
            }
            const int count = h.count[len];
            if (code - count < first) {
                return h.symbol[index + (code - first)];
            }
            index += count;
            first += count;
            first <<= 1;
            code <<= 1;
        }
        return -1;
    }
};

constexpr uint16_t kLenBase[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
    35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
constexpr uint8_t kLenExtra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4,
    4, 4, 4, 5, 5, 5, 5, 0};
constexpr uint16_t kDistBase[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
    257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
constexpr uint8_t kDistExtra[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9,
    9, 10, 10, 11, 11, 12, 12, 13, 13};

bool codes(Bits& s, std::string& out, const Huffman& lit, const Huffman& dist) {
    for (;;) {
        int sym = s.decode(lit);
        if (sym < 0) {
            return false;
        }
        if (sym < 256) {
            out.push_back(static_cast<char>(sym));
        } else if (sym == 256) {
            return true;
        } else {
            sym -= 257;
            if (sym >= 29) {
                return false;
            }
            const int len = kLenBase[sym] + static_cast<int>(s.get(kLenExtra[sym]));
            const int ds = s.decode(dist);
            if (ds < 0 || ds >= 30) {
                return false;
            }
            const size_t d = kDistBase[ds] + s.get(kDistExtra[ds]);
            if (s.bad || d > out.size()) {
                return false;
            }
            for (int i = 0; i < len; i++) {
                out.push_back(out[out.size() - d]);
            }
        }
    }
}

bool dynamic_block(Bits& s, std::string& out) {
    const int nlen = static_cast<int>(s.get(5)) + 257;
    const int ndist = static_cast<int>(s.get(5)) + 1;
    const int ncode = static_cast<int>(s.get(4)) + 4;
    if (s.bad || nlen > 286 || ndist > 30) {
        return false;
    }
    static constexpr uint8_t order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2,
        14, 1, 15};
    uint8_t lengths[320] = {};
    for (int i = 0; i < ncode; i++) {
        lengths[order[i]] = static_cast<uint8_t>(s.get(3));
    }
    Huffman lencode;
    if (s.bad || !lencode.build(lengths, 19)) {
        return false;
    }
    int index = 0;
    uint8_t all[320] = {};
    while (index < nlen + ndist) {
        const int sym = s.decode(lencode);
        if (sym < 0) {
            return false;
        }
        if (sym < 16) {
            all[index++] = static_cast<uint8_t>(sym);
        } else {
            int len = 0;
            int rep;
            if (sym == 16) {
                if (index == 0) {
                    return false;
                }
                len = all[index - 1];
                rep = 3 + static_cast<int>(s.get(2));
            } else if (sym == 17) {
                rep = 3 + static_cast<int>(s.get(3));
            } else {
                rep = 11 + static_cast<int>(s.get(7));
            }
            if (s.bad || index + rep > nlen + ndist) {
                return false;
            }
            while (rep--) {
                all[index++] = static_cast<uint8_t>(len);
            }
        }
    }
    Huffman lit;
    Huffman dist;
    if (!lit.build(all, nlen) || !dist.build(all + nlen, ndist)) {
        return false;
    }
    return codes(s, out, lit, dist);
}

bool fixed_block(Bits& s, std::string& out) {
    uint8_t lengths[320];
    int i = 0;
    for (; i < 144; i++) {
        lengths[i] = 8;
    }
    for (; i < 256; i++) {
        lengths[i] = 9;
    }
    for (; i < 280; i++) {
        lengths[i] = 7;
    }
    for (; i < 288; i++) {
        lengths[i] = 8;
    }
    Huffman lit;
    lit.build(lengths, 288);
    for (i = 0; i < 30; i++) {
        lengths[i] = 5;
    }
    Huffman dist;
    dist.build(lengths, 30);
    return codes(s, out, lit, dist);
}

uint16_t rd16(std::string_view s, size_t at) {
    return static_cast<uint16_t>(static_cast<uint8_t>(s[at]) |
                                 (static_cast<uint8_t>(s[at + 1]) << 8));
}

uint32_t rd32(std::string_view s, size_t at) {
    return rd16(s, at) | (static_cast<uint32_t>(rd16(s, at + 2)) << 16);
}

}  // namespace

bool inflate_raw(const uint8_t* data, size_t size, std::string& out) {
    Bits s{data, size};
    out.clear();
    bool last;
    do {
        last = s.get(1) != 0;
        const uint32_t type = s.get(2);
        if (s.bad) {
            return false;
        }
        bool ok;
        if (type == 0) {
            s.buf = 0;  // stored: skip to the byte boundary
            s.cnt = 0;
            if (s.pos + 4 > s.size) {
                return false;
            }
            const unsigned len = data[s.pos] | (data[s.pos + 1] << 8);
            const unsigned nlen = data[s.pos + 2] | (data[s.pos + 3] << 8);
            s.pos += 4;
            if (len != (~nlen & 0xFFFFu) || s.pos + len > s.size) {
                return false;
            }
            out.append(reinterpret_cast<const char*>(data + s.pos), len);
            s.pos += len;
            ok = true;
        } else if (type == 1) {
            ok = fixed_block(s, out);
        } else if (type == 2) {
            ok = dynamic_block(s, out);
        } else {
            return false;
        }
        if (!ok) {
            return false;
        }
    } while (!last);
    return true;
}

bool zip_extract(std::string_view zip, std::string_view entry, std::string& out) {
    // End of central directory record: the last 22+ bytes, signature 0x06054b50.
    if (zip.size() < 22) {
        return false;
    }
    size_t eocd = std::string_view::npos;
    const size_t lowest = zip.size() > 22 + 65535 ? zip.size() - 22 - 65535 : 0;
    for (size_t i = zip.size() - 22 + 1; i-- > lowest;) {
        if (rd32(zip, i) == 0x06054b50u) {
            eocd = i;
            break;
        }
    }
    if (eocd == std::string_view::npos) {
        return false;
    }
    const size_t total = rd16(zip, eocd + 10);
    size_t at = rd32(zip, eocd + 16);
    for (size_t n = 0; n < total; n++) {
        if (at + 46 > zip.size() || rd32(zip, at) != 0x02014b50u) {
            return false;
        }
        const uint16_t method = rd16(zip, at + 10);
        const uint32_t csize = rd32(zip, at + 20);
        const uint16_t nameLen = rd16(zip, at + 28);
        const uint16_t extraLen = rd16(zip, at + 30);
        const uint16_t commentLen = rd16(zip, at + 32);
        const uint32_t local = rd32(zip, at + 42);
        if (at + 46 + nameLen > zip.size()) {
            return false;
        }
        if (zip.substr(at + 46, nameLen) == entry) {
            if (local + 30 > zip.size() || rd32(zip, local) != 0x04034b50u) {
                return false;
            }
            const size_t dataAt = local + 30 + rd16(zip, local + 26) + rd16(zip, local + 28);
            if (dataAt + csize > zip.size()) {
                return false;
            }
            const auto* p = reinterpret_cast<const uint8_t*>(zip.data()) + dataAt;
            if (method == 0) {
                out.assign(reinterpret_cast<const char*>(p), csize);
                return true;
            }
            return method == 8 && inflate_raw(p, csize, out);
        }
        at += 46u + nameLen + extraLen + commentLen;
    }
    return false;
}

bool read_file(const std::string& path, std::string& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        return false;
    }
    out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return true;
}

}  // namespace dsc::tracker
