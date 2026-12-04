#include "check.h"
#include "wux_image.h"
#include "wux/wux_container.h"

#include <cstdio>
#include <unistd.h>

void testContainer() {
    const unsigned S = 0x8000;
    std::vector<unsigned char> a(S, 'A'), b(S, 'B');

    {   // two virtual sectors mapped crosswise onto two stored sectors
        std::string p = writeWux(tempPath("ok.wux"), S, 2ULL * S, {1, 0}, {a, b}, S);
        wux::WuxContainer c;
        CHECK(c.open(p.c_str()) == wux::Error::Ok);
        CHECK(c.sectorCount() == 2);
        unsigned char out[32];
        CHECK(c.read(S - 16, 32, out) == wux::Error::Ok);
        CHECK(out[0] == 'B' && out[15] == 'B' && out[16] == 'A' && out[31] == 'A');
        CHECK(c.read(2ULL * S - 8, 16, out) == wux::Error::Truncated);
        unlink(p.c_str());
    }
    {   // a 1-byte sector size makes sectorCount * 4 wrap to a tiny table
        std::string p = writeWux(tempPath("wrap.wux"), 1, 0x4000000000000001ULL, {0}, {a}, 1);
        wux::WuxContainer c;
        CHECK(c.open(p.c_str()) != wux::Error::Ok);
        unlink(p.c_str());
    }
    {   // a power-of-two sector size below the 512-byte minimum, small image
        std::vector<unsigned char> s(0x100, 'T');
        std::string p = writeWux(tempPath("tiny.wux"), 0x100, 0x100, {0}, {s}, 0x100);
        wux::WuxContainer c;
        CHECK(c.open(p.c_str()) == wux::Error::BadMagic);
        unlink(p.c_str());
    }
    {   // sector size that is not a power of two
        std::string p = writeWux(tempPath("odd.wux"), 0x6000, 0x6000, {0}, {a}, 0x6000);
        wux::WuxContainer c;
        CHECK(c.open(p.c_str()) != wux::Error::Ok);
        unlink(p.c_str());
    }
    {   // a full-disc size claimed by a file far too small for its index table
        std::string p = writeWux(tempPath("short.wux"), S, 0x5D3A00000ULL, {0}, {}, 1);
        wux::WuxContainer c;
        CHECK(c.open(p.c_str()) == wux::Error::Truncated);
        unlink(p.c_str());
    }
    {   // a legal sector size with a huge declared size: refused before any allocation
        std::string p = writeWux(tempPath("huge.wux"), 0x200, 1ULL << 62, {0}, {}, 1);
        wux::WuxContainer c;
        CHECK(c.open(p.c_str()) == wux::Error::Truncated);
        unlink(p.c_str());
    }
    {   // an index entry pointing past the end of the file
        std::string p = writeWux(tempPath("past.wux"), S, S, {7}, {a}, S);
        wux::WuxContainer c;
        CHECK(c.open(p.c_str()) == wux::Error::Ok);
        unsigned char out[16];
        CHECK(c.read(0, 16, out) == wux::Error::BadEntryOffset);
        unlink(p.c_str());
    }
    {   // reads stop at the declared size, not at the end of the last sector
        std::string p = writeWux(tempPath("partial.wux"), S, 1, {0}, {a}, S);
        wux::WuxContainer c;
        CHECK(c.open(p.c_str()) == wux::Error::Ok);
        unsigned char out[16];
        CHECK(c.read(0, 1, out) == wux::Error::Ok);
        CHECK(c.read(1, 16, out) == wux::Error::Truncated);
        CHECK(c.read(0, 2, out) == wux::Error::Truncated);
        unlink(p.c_str());
    }
    {   // an image larger than any disc, with a file big enough for its table
        const unsigned long long size = 1ULL << 36;           // 64 GiB, 2M sectors
        std::vector<unsigned> index((size_t)(size / S), 0);
        std::string p = writeWux(tempPath("big.wux"), S, size, index, {a}, S);
        wux::WuxContainer c;
        CHECK(c.open(p.c_str()) == wux::Error::Truncated);
        unlink(p.c_str());
    }
    {   // 64 GiB in 1 MiB sectors: few enough sectors, but over the image cap
        const unsigned big = 0x100000;
        const unsigned long long size = 1ULL << 36;           // 65,536 sectors
        std::vector<unsigned> index((size_t)(size / big), 0);
        std::vector<unsigned char> s(big, 'M');
        std::string p = writeWux(tempPath("bigsector.wux"), big, size, index, {s}, big);
        wux::WuxContainer c;
        CHECK(c.open(p.c_str()) == wux::Error::Truncated);
        unlink(p.c_str());
    }
    {   // small sectors: the table limit counts sectors, not bytes of image
        const unsigned small = 0x200;
        const unsigned long long size = 1ULL << 30;          // 2M sectors, 8 MiB table
        std::vector<unsigned> index((size_t)(size / small), 0);
        std::vector<unsigned char> s(small, 'S');
        std::string p = writeWux(tempPath("small.wux"), small, size, index, {s}, small);
        wux::WuxContainer c;
        CHECK(c.open(p.c_str()) == wux::Error::Truncated);
        unlink(p.c_str());
    }
    {   // wrong magic
        std::string p = writeWux(tempPath("magic.wux"), S, S, {0}, {a}, S);
        FILE* fp = std::fopen(p.c_str(), "r+b");
        std::fputc(0, fp);
        std::fclose(fp);
        wux::WuxContainer c;
        CHECK(c.open(p.c_str()) == wux::Error::BadMagic);
        unlink(p.c_str());
    }
}
