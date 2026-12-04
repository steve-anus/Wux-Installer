#include "wux_image.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <stdexcept>

#include "wux/tiny_aes_config.h"
extern "C" {
#include "wux/third_party/tiny-aes/aes.h"
}
#undef CBC
#undef ECB
#undef CTR

namespace {

using Bytes = std::vector<unsigned char>;

constexpr unsigned S = kDiscSectorSize;
constexpr unsigned kTocLba = 3;
constexpr unsigned kSiLba = 8;
constexpr unsigned kFstLba = 1;
constexpr unsigned kGmFstSectionLba = 7;
constexpr unsigned kContent1Size = 0x9005;
constexpr unsigned kContent2Size = 0x1234;
constexpr unsigned kGmHeaderFstSize = 0x20;
constexpr unsigned kGmNameSuffixLimit = 7;
constexpr unsigned kSiDataLba = 4;
constexpr unsigned kFstChunkSize = 0x10000;
constexpr unsigned kSiDataSize = 8 * S;
constexpr unsigned kSiCertSlotSize = 0x400;
constexpr unsigned kSiLargeCertOffset = 0x20000;
// The first ticket entry starts at 0x10000 to exercise the per-chunk IV reset.
constexpr unsigned kSiFillerFiles = 4088;
constexpr unsigned kGmFillerNameBytes = 0x2000;
constexpr unsigned kGmNonceTries = 1u << 24;
constexpr unsigned kFstSectionSize = 0x20;
constexpr unsigned kFstEntrySize = 0x10;
constexpr unsigned kFstBlockSize = 0x20;
constexpr unsigned kTicketSize = 0x350;
constexpr unsigned kTmdContentSize = 0x30;
constexpr unsigned kWuxIndexEntrySize = 4;
constexpr size_t kAesBlockSize = 16;
using Iv = std::array<unsigned char, kAesBlockSize>;
using Contents = std::array<ContentSpec, kContentIdsInTmdOrder.size()>;

constexpr std::array<unsigned, kContentIdsInTmdOrder.size()> kContentLbas{{
    kFstLba, kContent1Lba, kContent2Lba,
}};

constexpr std::array<const char*, 3> kSiFileNames{{"title.tik", "title.tmd", "title.cert"}};
constexpr unsigned kSiCertFile = 2;
// Title 0's TMD crosses a 64 KiB boundary and the other titles sit in block 1
// to exercise the per-block IV.
constexpr size_t kSiFileOffsets[][kSiFileNames.size()] = {
    {0x0000, 0xFC00, 0x0400},
    {0x11000, 0x11800, 0x11400},
    {0x13000, 0x13800, 0x13400},
    {0x15000, 0x15800, 0x15400},
};
constexpr size_t kMaxTitles = std::size(kSiFileOffsets);

struct FstSectionSpec {
    unsigned address;
    size_t bytes;
};

void putLE32(std::vector<unsigned char>& b, size_t at, unsigned v) {
    for (int i = 0; i < 4; ++i) b[at + (size_t)i] = (unsigned char)(v >> (8 * i));
}
void putLE64(std::vector<unsigned char>& b, size_t at, unsigned long long v) {
    for (int i = 0; i < 8; ++i) b[at + (size_t)i] = (unsigned char)(v >> (8 * i));
}

void putBE(unsigned char* at, unsigned long long value, size_t width) {
    for (size_t i = 0; i < width; ++i)
        at[width - 1 - i] = (unsigned char)(value >> (8 * i));
}

size_t align16(size_t size) {
    return (size + kAesBlockSize - 1) & ~(kAesBlockSize - 1);
}

void encrypt(unsigned char* data, size_t size, const unsigned char* key, const Iv& iv = {}) {
    struct AES_ctx ctx;
    AES_init_ctx_iv(&ctx, key, iv.data());
    AES_CBC_encrypt_buffer(&ctx, data, size);
}

std::string titleHex(unsigned long long titleID, bool uppercase) {
    char name[17];
    if (uppercase)
        std::snprintf(name, sizeof(name), "%016llX", titleID);
    else
        std::snprintf(name, sizeof(name), "%016llx", titleID);
    return name;
}

std::string contentFileName(unsigned id, const char* extension) {
    char name[13];
    std::snprintf(name, sizeof(name), "%08X.%s", id, extension);
    return name;
}

size_t wuxSectorArrayOffset(size_t count, size_t alignTo) {
    const size_t tableEnd = kWuxIndexOffset + count * kWuxIndexEntrySize;
    return (tableEnd + alignTo - 1) / alignTo * alignTo;
}

void writePartitionHeader(unsigned char* header, unsigned fstSize) {
    putBE(header + kPartitionSignatureOffset, 0xCC93A4F5, 4);
    putBE(header + kPartitionBlockSizeOffset, S, 4);
    putBE(header + kPartitionFstSizeOffset, fstSize, 4);
    putBE(header + kPartitionFstLbaOffset, kFstLba, 4);
}

constexpr size_t fstEntriesOffset(size_t sectionCount) {
    return kFstTableOffset + sectionCount * kFstSectionSize;
}

Bytes makeFst(std::initializer_list<FstSectionSpec> sections, unsigned entryCount) {
    const size_t entries = fstEntriesOffset(sections.size());
    Bytes fst(entries + entryCount * kFstEntrySize + 1);
    putBE(fst.data(), 0x46535400, 4);
    putBE(fst.data() + kFstBlockSizeOffset, kFstBlockSize, 4);
    putBE(fst.data() + kFstSectionCountOffset, sections.size(), 4);
    auto* entry = fst.data() + kFstTableOffset;
    for (const auto& section : sections) {
        putBE(entry, section.address, 4);
        putBE(entry + kFstSectionSizeOffset, (section.bytes + S - 1) / S, 4);
        entry += kFstSectionSize;
    }
    fst[entries] = 1;
    putBE(fst.data() + entries + kFstEntrySizeOrEndOffset, entryCount, 4);
    return fst;
}

void writeFstEntry(unsigned char* entry, bool directory, size_t nameOffset,
                   unsigned blockAddress, unsigned sizeOrNextEntry) {
    entry[0] = directory ? 1 : 0;
    putBE(entry + kFstEntryNameOffset, nameOffset, 3);
    putBE(entry + kFstEntryAddressOffset, blockAddress, 4);
    putBE(entry + kFstEntrySizeOrEndOffset, sizeOrNextEntry, 4);
    putBE(entry + kFstEntrySectionOffset, directory ? 0 : 1, 2);
}

void addFillerFiles(Bytes& fst, size_t entries, unsigned count) {
    fst.insert(fst.end(), {'x', 0});
    for (unsigned i = 1; i <= count; ++i)
        writeFstEntry(fst.data() + entries + i * kFstEntrySize, false, 1, 0, 0);
}

constexpr size_t unalignedFstSize(size_t size) {
    return size + (size % kAesBlockSize == 0);
}

void writeToc(Bytes& image, const DiscSpec& spec) {
    constexpr unsigned entrySize = 0x80;
    unsigned char* toc = image.data() + kTocLba * S;
    putBE(toc, 0xCCA6E67B, 4);
    toc[kTocEntriesOffset] = 'S';
    toc[kTocEntriesOffset + 1] = 'I';
    putBE(toc + kTocEntriesOffset + kTocEntryLbaOffset, kSiLba, 4);
    unsigned count = 1;
    for (size_t i = 0; i < spec.titles.size(); ++i) {
        const auto& title = spec.titles[i];
        if (!title.gmPresent) continue;
        if (title.gmNameSuffix.size() > kGmNameSuffixLimit)
            throw std::invalid_argument("GM partition name suffix exceeds seven characters");
        auto* entry = toc + kTocEntriesOffset + count * entrySize;
        const std::string name = "GM" + titleHex(title.titleID, !title.gmNameLowercase) +
                                 title.gmNameSuffix;
        std::copy(name.begin(), name.end(), entry);
        putBE(entry + kTocEntryLbaOffset, gmLba((unsigned)i), 4);
        ++count;
    }
    putBE(toc + kTocCountOffset, count, 4);
    encrypt(toc, S, spec.gameKey);
}

Bytes makeTicket(const TitleSpec& title, const unsigned char* commonKey) {
    Bytes ticket(kTicketSize);
    putBE(ticket.data() + kTicketTitleIdOffset, title.titleID, 8);
    auto* key = ticket.data() + kTicketKeyOffset;
    std::copy_n(title.contentKey, sizeof(title.contentKey), key);
    if (title.wrongContentKeyInTicket) key[0] ^= 0xFF;
    Iv iv{};
    putBE(iv.data(), title.titleID, 8);
    encrypt(key, sizeof(title.contentKey), commonKey, iv);
    return ticket;
}

Bytes makeTmd(const TitleSpec& title, const Contents& contents) {
    Bytes tmd(kTmdContentOffset + contents.size() * kTmdContentSize);
    putBE(tmd.data() + kTmdTitleIdOffset, title.tmdTitleID, 8);
    putBE(tmd.data() + kTmdContentCountOffset, contents.size(), 2);
    for (size_t i = 0; i < contents.size(); ++i) {
        const auto& content = contents[i];
        auto* entry = tmd.data() + kTmdContentOffset + i * kTmdContentSize;
        putBE(entry, content.id, 4);
        putBE(entry + kTmdContentIndexOffset, content.index, 2);
        putBE(entry + kTmdContentTypeOffset, content.type, 2);
        putBE(entry + kTmdContentSizeOffset, content.size, 8);
    }
    return tmd;
}

// Independent 64 KiB decryption must make the GM FST fail to parse:
// the entry at 0x10000 then names a run of '/'.
void chooseGmNonce(Bytes& fst, const unsigned char* key, size_t firstSlash) {
    constexpr size_t nonceEntry = kFstChunkSize - kFstEntrySize;
    Bytes prefix(fst.begin(), fst.begin() + nonceEntry);
    encrypt(prefix.data(), prefix.size(), key);
    const auto* previous = prefix.data() + prefix.size() - kAesBlockSize;
    const auto* target = fst.data() + kFstChunkSize;
    struct AES_ctx ctx;
    AES_init_ctx(&ctx, key);

    for (unsigned long long nonce = 0; nonce < kGmNonceTries; ++nonce) {
        auto* entry = fst.data() + nonceEntry;
        putBE(entry + kFstEntryAddressOffset, nonce, 8);
        Iv cipher;
        std::copy_n(entry, cipher.size(), cipher.begin());
        AES_ctx_set_iv(&ctx, previous);
        AES_CBC_encrypt_buffer(&ctx, cipher.data(), cipher.size());

        const unsigned nameOffset = ((target[1] ^ cipher[1]) << 16)
                                  | ((target[2] ^ cipher[2]) << 8)
                                  | (target[3] ^ cipher[3]);
        if (nameOffset >= firstSlash && nameOffset < firstSlash + kGmFillerNameBytes)
            return;
    }
    throw std::runtime_error("GM FST nonce search exhausted");
}

Bytes makeGmFst(const TitleSpec& title) {
    constexpr size_t entries = fstEntriesOffset(kContentIdsInTmdOrder.size());
    constexpr size_t entryEnd = kFstChunkSize + kFstEntrySize;
    constexpr unsigned entryCount = (entryEnd - entries) / kFstEntrySize;
    constexpr size_t firstSlash = 3;  // Empty root name and the two bytes of "x".
    constexpr size_t unpaddedSize = entryEnd + firstSlash + kGmFillerNameBytes + 1;
    constexpr size_t length = unalignedFstSize(unpaddedSize);
    Bytes fst = makeFst({{kGmFstSectionLba, length}, {kContent1Lba, kContent1Size},
                         {kContent2Lba, kContent2Size}}, entryCount);
    addFillerFiles(fst, entries, entryCount - 1);
    fst.insert(fst.end(), kGmFillerNameBytes, '/');
    fst.push_back(0);
    fst.resize(length);
    chooseGmNonce(fst, title.contentKey, firstSlash);
    return fst;
}

Contents writeGm(Bytes& image, const TitleSpec& title, unsigned titleIndex, ExpectedTitle& expected) {
    Bytes fst = makeGmFst(title);
    const Contents contents{{
        {kContent0Id, 0, 0x2001, fst.size()},
        {kContent2Id, 2, 0x2003, title.index2SizeOverride ? title.index2SizeOverride : kContent2Size},
        {kContent1Id, 1, 0x2003, kContent1Size},
    }};
    fst.resize(align16(fst.size()));
    if (kFstLba * S + fst.size() >= kContent1Lba * S)
        throw std::runtime_error("GM FST overlaps content data");

    auto* gm = image.data() + gmLba(titleIndex) * S;
    writePartitionHeader(gm, kGmHeaderFstSize);
    if (title.badGmHeader) gm[kPartitionSignatureOffset] = 0;
    putBE(gm + kPartitionH3SizeOffset, kH3ListSize, 4);
    putBE(gm + kPartitionH3CountOffset, title.h3Present ? kH3ArrayCount : 2, 4);
    auto* h3 = gm + kPartitionH3RegionOffset;
    putBE(h3, kH3TableSize, kH3OffsetSize);
    for (unsigned index = 0; index < kH3ArrayCount - 1; ++index) {
        const unsigned offset = kH3TableSize + index * kH3HashSize;
        putBE(h3 + (index + 1) * kH3OffsetSize, offset, kH3OffsetSize);
        auto* list = h3 + offset;
        for (size_t j = 0; j < kH3HashSize; ++j)
            list[j] = (unsigned char)(0xA0 + 0x10 * index + titleIndex + j);
    }
    if (title.h3Present) {
        const auto* list1 = h3 + kH3TableSize + kH3HashSize;
        const auto* list2 = list1 + kH3HashSize;
        const auto* listEnd = h3 + kH3ListSize;
        expected.files[contentFileName(kContent1Id, "h3")] = Bytes(list1, list2);
        expected.files[contentFileName(kContent2Id, "h3")] = Bytes(list2, listEnd);
    }

    encrypt(fst.data(), fst.size(), title.contentKey);
    std::copy(fst.begin(), fst.end(), gm + kFstLba * S);

    const std::array<unsigned, kContentLbas.size()> storedSizes{{0, kContent1Size, kContent2Size}};
    for (size_t index = 1; index < kContentLbas.size(); ++index) {
        auto* data = gm + kContentLbas[index] * S;
        const size_t length = align16(storedSizes[index]);
        for (size_t j = 0; j < length; ++j)
            data[j] = (unsigned char)(j * 31 + titleIndex * 7 + index * 13 + 1);
    }
    expected.files["title.tmd"] = makeTmd(title, contents);
    return contents;
}

void writeSi(Bytes& image, const DiscSpec& spec, std::vector<ExpectedTitle>& expected) {
    constexpr unsigned sectionCount = 2;
    constexpr unsigned entriesPerTitle = 1 + kSiFileNames.size();
    constexpr unsigned firstTitle = 1 + kSiFillerFiles;
    const unsigned entryCount = firstTitle + entriesPerTitle * (unsigned)spec.titles.size();
    const size_t entries = fstEntriesOffset(sectionCount);
    const size_t strings = entries + entryCount * kFstEntrySize;
    if (entries + (firstTitle + 1) * kFstEntrySize != kFstChunkSize)
        throw std::runtime_error("first SI ticket entry must start at the second FST chunk");
    Bytes fst = makeFst({{0, 0}, {kSiDataLba, kSiDataSize}}, entryCount);
    addFillerFiles(fst, entries, kSiFillerFiles);
    auto writeEntry = [&](unsigned index, const std::string& name, bool directory,
                          unsigned addressOrParent, unsigned sizeOrNextEntry) {
        auto* entry = fst.data() + entries + index * kFstEntrySize;
        writeFstEntry(entry, directory, fst.size() - strings, addressOrParent, sizeOrNextEntry);
        fst.insert(fst.end(), name.c_str(), name.c_str() + name.size() + 1);
    };
    auto* si = image.data() + kSiLba * S;
    auto* data = si + kSiDataLba * S;
    bool hasLargeCert = false;

    for (size_t i = 0; i < spec.titles.size(); ++i) {
        const auto& title = spec.titles[i];
        auto& files = expected[i].files;
        files["title.tik"] = makeTicket(title, spec.commonKey);
        auto& cert = files[kSiFileNames[kSiCertFile]];
        const bool largeCert = title.certSize > kSiCertSlotSize;
        if (largeCert && (hasLargeCert || title.certSize > kSiDataSize - kSiLargeCertOffset))
            throw std::invalid_argument("SI data cannot hold the large certificate");
        hasLargeCert = hasLargeCert || largeCert;
        cert.resize(title.certSize);
        for (size_t j = 0; j < cert.size(); ++j)
            cert[j] = (unsigned char)(0xC0 + i + j);

        const unsigned entryIndex = firstTitle + (unsigned)i * entriesPerTitle;
        const unsigned nextTitle = entryIndex + entriesPerTitle;
        const bool lastTitle = i + 1 == spec.titles.size();
        writeEntry(entryIndex, expected[i].siDirName, true, 0, lastTitle ? entryCount : nextTitle);
        for (unsigned j = 0; j < kSiFileNames.size(); ++j) {
            const auto& bytes = files.at(kSiFileNames[j]);
            const size_t offset = largeCert && j == kSiCertFile ? kSiLargeCertOffset : kSiFileOffsets[i][j];
            std::copy(bytes.begin(), bytes.end(), data + offset);
            writeEntry(entryIndex + 1 + j, kSiFileNames[j], false,
                       (unsigned)(offset / kFstBlockSize), (unsigned)bytes.size());
        }
    }

    if (spec.badSiFst) fst[0] = 'G';
    fst.resize(unalignedFstSize(fst.size()));
    writePartitionHeader(si, (unsigned)fst.size());
    fst.resize(align16(fst.size()));
    if (fst.size() > (kSiDataLba - kFstLba) * S)
        throw std::runtime_error("SI FST overlaps metadata");
    for (size_t offset = 0; offset < fst.size(); offset += kFstChunkSize)
        encrypt(fst.data() + offset, std::min<size_t>(kFstChunkSize, fst.size() - offset), spec.gameKey);
    std::copy(fst.begin(), fst.end(), si + kFstLba * S);
    for (unsigned block = 0; block < kSiDataSize / kFstChunkSize; ++block) {
        Iv iv{};
        putBE(iv.data() + 8, block, 8);
        encrypt(data + block * kFstChunkSize, kFstChunkSize, spec.gameKey, iv);
    }
}

} // namespace

void writeBytes(const std::string& path, const unsigned char* data, size_t size) {
    std::ofstream file;
    file.exceptions(std::ios::failbit | std::ios::badbit);
    file.open(path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(data), size);
    file.close();
}

// Header + index table + sector-aligned sector array, written to a file.
std::string writeWux(const std::string& path, unsigned sectorSize,
                     unsigned long long uncompressed, const std::vector<unsigned>& index,
                     const std::vector<std::vector<unsigned char>>& sectors,
                     size_t alignTo) {
    const size_t arrayOff = wuxSectorArrayOffset(index.size(), alignTo);
    std::vector<unsigned char> f(arrayOff, 0);
    putLE32(f, 0, 0x30585557);
    putLE32(f, kWuxMagic1Offset, 0x1099D02E);
    putLE32(f, kWuxSectorSizeOffset, sectorSize);
    putLE64(f, kWuxImageSizeOffset, uncompressed);
    for (size_t i = 0; i < index.size(); ++i)
        putLE32(f, kWuxIndexOffset + i * kWuxIndexEntrySize, index[i]);
    for (const auto& s : sectors) f.insert(f.end(), s.begin(), s.end());
    writeBytes(path, f.data(), f.size());
    return path;
}

BuiltDisc buildDisc(const DiscSpec& spec, const std::string& dir) {
    if (spec.titles.empty() || spec.titles.size() > kMaxTitles)
        throw std::invalid_argument("disc image requires one to four titles");
    BuiltDisc built{dir + "/test.wux", dir + "/game.key", dir + "/common.key", {}};
    Bytes image(kDiscImageSize);
    std::array<Contents, kMaxTitles> discContents;
    for (unsigned i = 0; i < spec.titles.size(); ++i) {
        const auto& title = spec.titles[i];
        ExpectedTitle expected{titleHex(title.tmdTitleID, true), titleHex(title.titleID, false), {}};
        discContents[i] = writeGm(image, title, i, expected);
        built.expected.push_back(std::move(expected));
    }
    writeToc(image, spec);
    writeSi(image, spec, built.expected);

    for (unsigned i = 0; i < spec.titles.size(); ++i) {
        for (const auto& content : discContents[i]) {
            const size_t offset = gmContentOffset(i, kContentLbas[content.index]);
            // An out-of-image TMD range has no output bytes to compare.
            if (content.size <= image.size() - offset) {
                const auto* data = image.data() + offset;
                built.expected[i].files[contentFileName(content.id, "app")] =
                    Bytes(data, data + align16((size_t)content.size));
            }
        }
    }

    std::vector<unsigned> index;
    std::vector<Bytes> sectors;
    for (size_t offset = 0; offset < image.size(); offset += S) {
        Bytes sector(image.data() + offset, image.data() + offset + S);
        auto stored = std::find(sectors.begin(), sectors.end(), sector);
        index.push_back((unsigned)(stored - sectors.begin()));
        if (stored == sectors.end())
            sectors.push_back(std::move(sector));
    }
    built.lastSectorFileOffset = wuxSectorArrayOffset(index.size(), S) + (sectors.size() - 1) * S;
    writeWux(built.wuxPath, S, kDiscImageSize, index, sectors, S);
    writeBytes(built.gameKeyPath, spec.gameKey, sizeof(spec.gameKey));
    writeBytes(built.commonKeyPath, spec.commonKey, sizeof(spec.commonKey));
    return built;
}

DiscSpec standardDisc(int titleCount) {
    DiscSpec spec{};
    for (size_t j = 0; j < sizeof(spec.gameKey); ++j) {
        spec.gameKey[j] = (unsigned char)(0x80 + j);
        spec.commonKey[j] = (unsigned char)(0x90 + j);
    }
    for (int i = 0; i < titleCount; ++i) {
        TitleSpec title{};
        title.titleID = title.tmdTitleID = 0x0005000010101000ULL + 0x100ULL * i;
        for (size_t j = 0; j < sizeof(title.contentKey); ++j)
            title.contentKey[j] = (unsigned char)(0x40 + 0x10 * i + j);
        spec.titles.push_back(title);
    }
    return spec;
}
