#include "map/ImageSize.h"
#include <cstdio>
#include <cstdint>

namespace fo76mm::imgsize {
    static uint32_t be32(const unsigned char* p) {
        return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
    }

    bool ReadDdsHeader(std::span<const std::byte> bytes, int& w, int& h) {
        if (bytes.size() < 20) return false;
        const auto* p = reinterpret_cast<const unsigned char*>(bytes.data());
        if (p[0] != 'D' || p[1] != 'D' || p[2] != 'S' || p[3] != ' ') return false;
        const auto le32 = [](const unsigned char* q) {
            return uint32_t(q[0]) | (uint32_t(q[1]) << 8) | (uint32_t(q[2]) << 16) | (uint32_t(q[3]) << 24);
        };
        h = static_cast<int>(le32(p + 12));
        w = static_cast<int>(le32(p + 16));
        return w > 0 && h > 0;
    }

    bool Read(const std::filesystem::path& path, int& w, int& h) {
        FILE* f = nullptr;
        if (_wfopen_s(&f, path.c_str(), L"rb") != 0 || !f) return false;
        struct Closer { FILE* f; ~Closer() { if (f) fclose(f); } } closer{ f };

        unsigned char sig[8] = {};
        if (fread(sig, 1, 8, f) != 8) return false;

        // DDS: "DDS " magic, DDS_HEADER height@12, width@16 (little-endian)
        if (sig[0] == 'D' && sig[1] == 'D' && sig[2] == 'S' && sig[3] == ' ') {
            unsigned char rest[12] = {};
            if (fread(rest, 1, 12, f) != 12) return false;   // bytes 8..19
            const auto le32 = [](const unsigned char* p) {
                return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
            };
            h = static_cast<int>(le32(rest + 4));
            w = static_cast<int>(le32(rest + 8));
            return w > 0 && h > 0;
        }

        // PNG: 89 50 4E 47 0D 0A 1A 0A, then IHDR (width@16, height@20, big-endian)
        if (sig[0] == 0x89 && sig[1] == 'P' && sig[2] == 'N' && sig[3] == 'G') {
            unsigned char ihdr[16] = {};
            if (fread(ihdr, 1, 16, f) != 16) return false; // 4 len + 4 "IHDR" + 4 w + 4 h
            w = static_cast<int>(be32(ihdr + 8));
            h = static_cast<int>(be32(ihdr + 12));
            return w > 0 && h > 0;
        }

        // JPEG: scan SOF0..SOF3 / SOF5.. markers for [height(2)][width(2)] at +5
        if (sig[0] == 0xFF && sig[1] == 0xD8) {
            if (fseek(f, 2, SEEK_SET) != 0) return false;
            for (;;) {
                int b = fgetc(f);
                if (b == EOF) return false;
                if (b != 0xFF) continue;
                int marker = fgetc(f);
                while (marker == 0xFF) marker = fgetc(f);
                if (marker == EOF) return false;
                if (marker == 0xD8 || marker == 0xD9) continue;  // SOI/EOI have no length field
                if (marker >= 0xD0 && marker <= 0xD7) continue;  // RSTn have no length field
                int lenHi = fgetc(f), lenLo = fgetc(f);
                if (lenHi == EOF || lenLo == EOF) return false;
                int len = (lenHi << 8) | lenLo;
                bool isSOF = (marker >= 0xC0 && marker <= 0xCF) &&
                             marker != 0xC4 && marker != 0xC8 && marker != 0xCC;
                if (isSOF) {
                    unsigned char dat[5] = {};
                    if (fread(dat, 1, 5, f) != 5) return false;            // precision + h(2) + w(2)
                    h = (dat[1] << 8) | dat[2];
                    w = (dat[3] << 8) | dat[4];
                    return w > 0 && h > 0;
                }
                if (fseek(f, len - 2, SEEK_CUR) != 0) return false;
            }
        }
        return false;
    }
}
