#ifndef HOST_WUX_IMAGE_H
#define HOST_WUX_IMAGE_H

#include <array>
#include <cstddef>
#include <map>
#include <string>
#include <vector>

constexpr unsigned kDiscSectorSize = 0x8000;
constexpr unsigned kDiscImageSize = 96 * kDiscSectorSize;
constexpr unsigned kGmFirstLba = 32;
constexpr unsigned kGmStride = 16;
constexpr unsigned kContent1Lba = 4;
constexpr unsigned kContent2Lba = 6;
constexpr unsigned kCertSize = 0x100;

constexpr unsigned kPartitionSignatureOffset = 0x00;
constexpr unsigned kPartitionBlockSizeOffset = 0x04;
constexpr unsigned kPartitionH3SizeOffset = 0x0C;
constexpr unsigned kPartitionH3CountOffset = 0x10;
constexpr unsigned kPartitionFstSizeOffset = 0x14;
constexpr unsigned kPartitionFstLbaOffset = 0x18;
constexpr unsigned kPartitionH3RegionOffset = 0x40;

constexpr unsigned kH3ArrayCount = 4;
constexpr unsigned kH3OffsetSize = 4;
constexpr unsigned kH3TableSize = kH3ArrayCount * kH3OffsetSize;
constexpr unsigned kH3HashSize = 0x14;
constexpr unsigned kH3ListSize = kH3TableSize + (kH3ArrayCount - 1) * kH3HashSize;

constexpr unsigned kTocCountOffset = 0x1C;
constexpr unsigned kTocEntriesOffset = 0x800;
constexpr unsigned kTocEntryLbaOffset = 0x20;

constexpr unsigned kFstBlockSizeOffset = 0x04;
constexpr unsigned kFstSectionCountOffset = 0x08;
constexpr unsigned kFstTableOffset = 0x20;
constexpr unsigned kFstSectionSizeOffset = 0x04;
constexpr unsigned kFstEntryNameOffset = 0x01;
constexpr unsigned kFstEntryAddressOffset = 0x04;
constexpr unsigned kFstEntrySizeOrEndOffset = 0x08;
constexpr unsigned kFstEntrySectionOffset = 0x0E;

constexpr unsigned kTicketKeyOffset = 0x1BF;
constexpr unsigned kTicketTitleIdOffset = 0x1DC;
constexpr unsigned kTmdTitleIdOffset = 0x18C;
constexpr unsigned kTmdContentCountOffset = 0x1DE;
constexpr unsigned kTmdContentOffset = 0xB04;
constexpr unsigned kTmdContentIndexOffset = 0x04;
constexpr unsigned kTmdContentTypeOffset = 0x06;
constexpr unsigned kTmdContentSizeOffset = 0x08;

constexpr unsigned kWuxMagic1Offset = 0x04;
constexpr unsigned kWuxSectorSizeOffset = 0x08;
constexpr unsigned kWuxImageSizeOffset = 0x10;
constexpr unsigned kWuxIndexOffset = 0x20;

constexpr unsigned gmLba(unsigned titleIndex) {
    return kGmFirstLba + kGmStride * titleIndex;
}

constexpr unsigned gmContentOffset(unsigned titleIndex, unsigned contentLba) {
    return (gmLba(titleIndex) + contentLba) * kDiscSectorSize;
}

constexpr unsigned kContent0Id = 0x00000010;
constexpr unsigned kContent1Id = 0x00000025;
constexpr unsigned kContent2Id = 0x0000002A;
constexpr std::array<unsigned, 3> kContentIdsInTmdOrder{{kContent0Id, kContent2Id, kContent1Id}};

struct ContentSpec {
    unsigned id;
    unsigned short index;
    unsigned short type;
    unsigned long long size;
};

struct TitleSpec {
    unsigned long long titleID;
    unsigned long long tmdTitleID;
    unsigned char contentKey[16];
    bool gmPresent = true;
    bool h3Present = true;
    unsigned long long index2SizeOverride = 0;
    bool wrongContentKeyInTicket = false;
    unsigned certSize = kCertSize;
    bool badGmHeader = false;
    bool gmNameLowercase = false;
    std::string gmNameSuffix;
};

struct DiscSpec {
    unsigned char gameKey[16];
    unsigned char commonKey[16];
    std::vector<TitleSpec> titles;
    bool badSiFst = false;
};

struct ExpectedTitle {
    std::string dirName;
    std::string siDirName;
    std::map<std::string, std::vector<unsigned char>> files;
};

struct BuiltDisc {
    std::string wuxPath, gameKeyPath, commonKeyPath;
    std::vector<ExpectedTitle> expected;
    std::size_t lastSectorFileOffset = 0;
};

void writeBytes(const std::string& path, const unsigned char* data, std::size_t size);
std::string writeWux(const std::string& path, unsigned sectorSize,
                     unsigned long long uncompressed, const std::vector<unsigned>& index,
                     const std::vector<std::vector<unsigned char>>& sectors,
                     std::size_t alignTo);
BuiltDisc buildDisc(const DiscSpec& spec, const std::string& dir);
DiscSpec standardDisc(int titleCount);

#endif
