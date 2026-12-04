#include "alloc_fail.h"
#include "check.h"
#include "pipeline_wraps.h"
#include "wux_image.h"
#include "wux/wux_installer.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <ftw.h>
#include <set>
#include <signal.h>
#include <stdexcept>
#include <sys/resource.h>

namespace {

class AllocationFailure {
public:
    explicit AllocationFailure(long point) {
        clearAllocFailureFired();
        setAllocsLeft(point - 1);
    }

    ~AllocationFailure() { setAllocsLeft(-1); }
};

class PipelineWrapGuard {
public:
    PipelineWrapGuard() = default;
    ~PipelineWrapGuard() {
        setFakeFreeBytes(-1);
    }

    PipelineWrapGuard(const PipelineWrapGuard&) = delete;
    PipelineWrapGuard& operator=(const PipelineWrapGuard&) = delete;
};

class FileSizeLimit {
public:
    explicit FileSizeLimit(rlim_t bytes) {
        if (getrlimit(RLIMIT_FSIZE, &limit_) != 0)
            throw std::runtime_error("getrlimit failed");
        struct sigaction ignore{};
        ignore.sa_handler = SIG_IGN;
        if (sigemptyset(&ignore.sa_mask) != 0 || sigaction(SIGXFSZ, &ignore, &signal_) != 0)
            throw std::runtime_error("cannot ignore SIGXFSZ");

        struct rlimit limited = limit_;
        limited.rlim_cur = bytes;
        if (setrlimit(RLIMIT_FSIZE, &limited) != 0) {
            CHECK(sigaction(SIGXFSZ, &signal_, nullptr) == 0);
            throw std::runtime_error("cannot lower RLIMIT_FSIZE");
        }
    }

    ~FileSizeLimit() {
        CHECK(setrlimit(RLIMIT_FSIZE, &limit_) == 0);
        CHECK(sigaction(SIGXFSZ, &signal_, nullptr) == 0);
    }

    FileSizeLimit(const FileSizeLimit&) = delete;
    FileSizeLimit& operator=(const FileSizeLimit&) = delete;

private:
    struct rlimit limit_;
    struct sigaction signal_;
};

namespace fs = std::filesystem;
using wux::Error;
using wux::ExtractResult;
using Bytes = std::vector<unsigned char>;
using Files = std::map<std::string, Bytes>;
using Names = std::set<std::string>;

const Bytes kSentinel{'S', 'E', 'N', 'T', 'I', 'N', 'E', 'L'};
const Bytes kOldBytes{'o', 'l', 'd', 'e', 'r'};
const Bytes kWrongKey{0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08,
                     0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x10};
const Files kOldOutput{{"old.bin", kOldBytes}};

bool pathExists(const fs::path& path) {
    return fs::exists(fs::symlink_status(path));
}

void removeTree(const std::string& path) {
    CHECK(nftw(path.c_str(), [](const char* entry, const struct stat*, int, struct FTW*) {
        return std::remove(entry);
    }, 16, FTW_DEPTH | FTW_PHYS) == 0);
}

class TempDir {
public:
    TempDir() : path(tempPath("pipe-XXXXXX")) {
        if (!mkdtemp(path.data()))
            throw std::runtime_error("mkdtemp failed");
    }

    ~TempDir() { removeTree(path); }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;

    std::string path;
};

Bytes readFile(const fs::path& path) {
    const bool regular = fs::is_regular_file(fs::symlink_status(path));
    CHECK(regular);
    if (!regular) return {};
    std::ifstream file;
    file.exceptions(std::ios::failbit | std::ios::badbit);
    file.open(path, std::ios::binary | std::ios::ate);
    Bytes bytes((size_t)file.tellg());
    file.seekg(0);
    file.read(reinterpret_cast<char*>(bytes.data()), bytes.size());
    return bytes;
}

Names listNames(const fs::path& path) {
    Names names;
    const bool directory = fs::is_directory(fs::symlink_status(path));
    CHECK(directory);
    if (directory) {
        for (const auto& entry : fs::directory_iterator(path))
            names.insert(entry.path().filename().string());
    }
    return names;
}

Files readDir(const std::string& path) {
    Files files;
    for (const auto& name : listNames(path))
        files.emplace(name, readFile(fs::path(path) / name));
    return files;
}

struct InputSnapshot {
    Files dump;
    Bytes sentinel;
};

struct Scenario {
    TempDir temp;
    const std::string dump = temp.path + "/wudump";
    const std::string sentinel = temp.path + "/sentinel";
    const std::string root = temp.path + "/install";
    BuiltDisc disc;

    explicit Scenario(const DiscSpec& spec) {
        fs::create_directory(dump);
        disc = buildDisc(spec, dump);
        writeBytes(sentinel, kSentinel.data(), kSentinel.size());
    }

    std::string titlePath(size_t index) const { return root + "/" + disc.expected[index].dirName; }

    InputSnapshot snapshotInputs() const {
        return {readDir(dump), readFile(sentinel)};
    }

    void checkInputs(const InputSnapshot& before, bool expectRoot) const {
        CHECK(readDir(dump) == before.dump);
        CHECK(readFile(sentinel) == before.sentinel);
        Names expected{"wudump", "sentinel"};
        if (expectRoot) expected.insert("install");
        CHECK(listNames(temp.path) == expected);
    }
};

Error extract(const Scenario& test, ExtractResult& result,
              wux::ProgressFn progress = nullptr, void* progressUser = nullptr,
              wux::CancelFn cancel = nullptr, void* cancelUser = nullptr) {
    wux::WuxInstaller installer;
    return installer.extract(test.disc.wuxPath.c_str(), test.disc.gameKeyPath.c_str(),
                             test.disc.commonKeyPath.c_str(), test.root.c_str(), result,
                             progress, progressUser, cancel, cancelUser);
}

void checkTitleDir(const std::string& root, const ExpectedTitle& title, bool expectH3) {
    const auto files = readDir(root + "/" + title.dirName);
    size_t h3Count = 0;
    for (const auto& file : files)
        if (fs::path(file.first).extension() == ".h3") ++h3Count;
    CHECK(h3Count == (expectH3 ? 2u : 0u));
    CHECK(files.size() == title.files.size());
    for (const auto& expected : title.files) {
        const auto actual = files.find(expected.first);
        CHECK(actual != files.end() && actual->second == expected.second);
    }
}

void checkResult(Error code, const ExtractResult& result, bool complete,
                 const std::vector<std::string>& outDirs, unsigned long long firstID,
                 const std::string& note) {
    CHECK(code == Error::Ok);
    CHECK(result.ok);
    CHECK(result.complete == complete);
    CHECK(result.titleCount == (int)outDirs.size());
    CHECK(result.contentCount == (int)(kContentIdsInTmdOrder.size() * outDirs.size()));
    CHECK(result.outDirs == outDirs);
    CHECK(result.titleID == firstID);
    CHECK(result.outDir == outDirs.front());
    CHECK(result.note == note);
}

void checkTwoTitles(const Scenario& test, Error code, const ExtractResult& result,
                    unsigned long long firstID) {
    checkResult(code, result, true, {test.titlePath(0), test.titlePath(1)}, firstID, "");
    for (const auto& title : test.disc.expected)
        checkTitleDir(test.root, title, true);
    CHECK(listNames(test.root) == Names({test.disc.expected[0].dirName, test.disc.expected[1].dirName}));
}

void createOldOutput(const Scenario& test) {
    fs::create_directories(test.titlePath(1));
    writeBytes(test.titlePath(1) + "/old.bin", kOldBytes.data(), kOldBytes.size());
}

void checkCancelled(Error code, const ExtractResult& result) {
    CHECK(code == Error::Cancelled);
    CHECK(!result.ok);
    CHECK(result.error == "extraction cancelled");
}

struct ProgressCall {
    int current;
    int total;
    U32 id;
    U64 doneBytes;
    U64 totalBytes;
};

bool recordProgress(int current, int total, U32 id, U64 done, U64 bytes, void* user) {
    auto& calls = *static_cast<std::vector<ProgressCall>*>(user);
    calls.push_back({current, total, id, done, bytes});
    return true;
}

void checkPassOneFailure(const DiscSpec& spec) {
    Scenario test(spec);
    createOldOutput(test);
    const auto before = test.snapshotInputs();
    ExtractResult result;
    const auto code = extract(test, result);
    const auto& titles = test.disc.expected;
    checkResult(code, result, false, {test.titlePath(0), test.titlePath(2)},
                spec.titles[0].tmdTitleID, "extracted 2 of 3 titles: " + titles[1].siDirName);
    checkTitleDir(test.root, titles[0], true);
    CHECK(readDir(test.titlePath(1)) == kOldOutput);
    checkTitleDir(test.root, titles[2], true);
    CHECK(listNames(test.root) == Names({titles[0].dirName, titles[1].dirName, titles[2].dirName}));
    test.checkInputs(before, true);
}

void checkNoOutput(const Scenario& test, const InputSnapshot& before, const ExtractResult& result) {
    CHECK(!result.ok);
    CHECK(!pathExists(test.root));
    test.checkInputs(before, false);
}

void checkOversizedContent(const DiscSpec& spec) {
    Scenario test(spec);
    const auto before = test.snapshotInputs();
    ExtractResult result;
    CHECK(extract(test, result) != Error::Ok);
    CHECK(result.error == test.disc.expected[0].siDirName + ": TMD: content larger than the image");
    checkNoOutput(test, before, result);
}

void checkFirstTitleOnly(const Scenario& test, Error code, const ExtractResult& result,
                         unsigned long long firstID) {
    const auto& titles = test.disc.expected;
    checkResult(code, result, false, {test.titlePath(0)}, firstID,
                "extracted 1 of 2 titles: " + titles[1].siDirName);
    checkTitleDir(test.root, titles[0], true);
    CHECK(listNames(test.root) == Names({titles[0].dirName}));
}

void checkTitlePrefix(const Scenario& test) {
    if (!pathExists(test.root)) return;
    const auto entries = listNames(test.root);
    Names prefix;
    for (size_t i = 0; i < entries.size() && i < test.disc.expected.size(); ++i) {
        const auto& title = test.disc.expected[i];
        prefix.insert(title.dirName);
        checkTitleDir(test.root, title, true);
    }
    CHECK(entries == prefix);
}

} // namespace

void testPipelineSuccess() {
    const auto spec = standardDisc(2);
    Scenario test(spec);
    const auto before = test.snapshotInputs();
    ExtractResult result;
    const auto code = extract(test, result);
    checkTwoTitles(test, code, result, spec.titles[0].tmdTitleID);
    test.checkInputs(before, true);
}

void testPipelineReplace() {
    const auto spec = standardDisc(2);
    Scenario test(spec);
    const auto before = test.snapshotInputs();
    ExtractResult result;
    const auto first = extract(test, result);
    checkTwoTitles(test, first, result, spec.titles[0].tmdTitleID);
    test.checkInputs(before, true);
    if (first != Error::Ok || !fs::is_directory(test.titlePath(0)) ||
        !fs::is_directory(test.titlePath(1))) return;
    writeBytes(test.titlePath(0) + "/stale.bin", kOldBytes.data(), kOldBytes.size());
    removeTree(test.titlePath(1));
    writeBytes(test.titlePath(1), kOldBytes.data(), kOldBytes.size());

    const auto code = extract(test, result);
    checkTwoTitles(test, code, result, spec.titles[0].tmdTitleID);
    test.checkInputs(before, true);
}

void testPipelineProgress() {
    const auto spec = standardDisc(2);
    Scenario test(spec);
    const auto before = test.snapshotInputs();
    ExtractResult result;
    std::vector<ProgressCall> calls;
    const auto code = extract(test, result, recordProgress, &calls);
    checkTwoTitles(test, code, result, spec.titles[0].tmdTitleID);
    test.checkInputs(before, true);

    std::vector<U32> contentIds;
    U64 bytes = 0;
    for (const auto& title : test.disc.expected) {
        contentIds.insert(contentIds.end(), kContentIdsInTmdOrder.begin(), kContentIdsInTmdOrder.end());
        for (const auto& file : title.files)
            if (fs::path(file.first).extension() == ".app") bytes += file.second.size();
    }
    const int total = (int)contentIds.size();
    int current = 0;
    U64 done = 0;
    for (const auto& call : calls) {
        CHECK(call.current == current || (current < total && call.current == current + 1));
        CHECK(call.current >= 1 && call.current <= total);
        if (call.current >= 1 && call.current <= total)
            CHECK(call.id == contentIds[(size_t)call.current - 1]);
        CHECK(call.total == total);
        CHECK(call.doneBytes > done && call.doneBytes - done <= kDiscSectorSize);
        CHECK(call.totalBytes == bytes);
        current = call.current;
        done = call.doneBytes;
    }
    CHECK(current == total);
    CHECK(done == bytes);
}

void testPipelineBoundaryCancel() {
    Scenario test(standardDisc(2));
    createOldOutput(test);
    const auto before = test.snapshotInputs();
    std::string cert = test.titlePath(0) + "/title.cert";
    auto cancel = [](void* user) { return !pathExists(*static_cast<std::string*>(user)); };
    ExtractResult result;
    const auto code = extract(test, result, nullptr, nullptr, cancel, &cert);
    checkCancelled(code, result);
    const auto& titles = test.disc.expected;
    checkTitleDir(test.root, titles[0], true);
    CHECK(readDir(test.titlePath(1)) == kOldOutput);
    CHECK(listNames(test.root) == Names({titles[0].dirName, titles[1].dirName}));
    test.checkInputs(before, true);
}

void testPipelineChunkCancel() {
    Scenario test(standardDisc(2));
    createOldOutput(test);
    const auto before = test.snapshotInputs();
    auto progress = [](int current, int, U32 id, U64, U64, void*) {
        return current <= (int)kContentIdsInTmdOrder.size() || id != kContent1Id;
    };
    ExtractResult result;
    const auto code = extract(test, result, progress);
    checkCancelled(code, result);
    checkTitleDir(test.root, test.disc.expected[0], true);
    CHECK(!pathExists(test.titlePath(1)));
    CHECK(listNames(test.root) == Names({test.disc.expected[0].dirName}));
    test.checkInputs(before, true);
}

void testPipelineMissingGm() {
    auto spec = standardDisc(3);
    spec.titles[1].gmPresent = false;
    checkPassOneFailure(spec);
}

void testPipelineContentRange() {
    auto spec = standardDisc(3);
    constexpr unsigned content2Offset = gmContentOffset(1, kContent2Lba);
    spec.titles[1].index2SizeOverride = kDiscImageSize - content2Offset + 0x100;
    checkPassOneFailure(spec);
}

void testPipelineDuplicateTitle() {
    auto spec = standardDisc(2);
    spec.titles[1].tmdTitleID = spec.titles[0].tmdTitleID;
    Scenario test(spec);
    const auto before = test.snapshotInputs();
    ExtractResult result;
    const auto code = extract(test, result);
    checkFirstTitleOnly(test, code, result, spec.titles[0].tmdTitleID);
    test.checkInputs(before, true);
}

void testPipelineMissingH3() {
    auto spec = standardDisc(1);
    spec.titles[0].h3Present = false;
    Scenario test(spec);
    const auto before = test.snapshotInputs();
    ExtractResult result;
    const auto code = extract(test, result);
    char note[96];
    std::snprintf(note, sizeof(note), "h3 skipped for content 0x%08X, h3 skipped for content 0x%08X",
                  kContent2Id, kContent1Id);
    checkResult(code, result, true, {test.titlePath(0)}, spec.titles[0].tmdTitleID, note);
    checkTitleDir(test.root, test.disc.expected[0], false);
    CHECK(listNames(test.root) == Names({test.disc.expected[0].dirName}));
    test.checkInputs(before, true);
}

void testPipelineWrongGameKey() {
    Scenario test(standardDisc(1));
    writeBytes(test.disc.gameKeyPath, kWrongKey.data(), kWrongKey.size());
    const auto before = test.snapshotInputs();
    ExtractResult result;
    CHECK(extract(test, result) == Error::BadSignature);
    CHECK(result.error.rfind("TOC: ", 0) == 0);
    checkNoOutput(test, before, result);
}

void testPipelineWrongCommonKey() {
    Scenario test(standardDisc(1));
    writeBytes(test.disc.commonKeyPath, kWrongKey.data(), kWrongKey.size());
    const auto before = test.snapshotInputs();
    ExtractResult result;
    CHECK(extract(test, result) == Error::BadSignature);
    CHECK(result.error.rfind(test.disc.expected[0].siDirName + ": GM FST parse: ", 0) == 0);
    checkNoOutput(test, before, result);
}

void testPipelineTruncatedWux() {
    Scenario test(standardDisc(1));
    fs::resize_file(test.disc.wuxPath, 0x100);
    const auto before = test.snapshotInputs();
    ExtractResult result;
    CHECK(extract(test, result) != Error::Ok);
    CHECK(result.error.rfind("open .wux: ", 0) == 0);
    checkNoOutput(test, before, result);
}

void testPipelineMissingGameKey() {
    Scenario test(standardDisc(1));
    test.disc.gameKeyPath = test.dump + "/none.key";
    const auto before = test.snapshotInputs();
    ExtractResult result;
    CHECK(extract(test, result) != Error::Ok);
    CHECK(result.error.find(test.disc.gameKeyPath) != std::string::npos);
    checkNoOutput(test, before, result);
}

void testPipelineMissingCommonKey() {
    Scenario test(standardDisc(1));
    test.disc.commonKeyPath = test.dump + "/none.key";
    const auto before = test.snapshotInputs();
    ExtractResult result;
    CHECK(extract(test, result) != Error::Ok);
    CHECK(result.error.find(test.disc.commonKeyPath) != std::string::npos);
    checkNoOutput(test, before, result);
}

void testPipelineAllocations() {
    constexpr long maxPoint = 50000;
    const auto spec = standardDisc(2);
    Scenario test(spec);
    const auto before = test.snapshotInputs();
    long failurePoints = 0;
    bool finished = false;
    for (long point = 1; point < maxPoint; ++point) {
        CHECK(!pathExists(test.root));
        ExtractResult result;
        Error code;
        {
            AllocationFailure failure(point);
            code = extract(test, result);
        }
        if (!allocFailureFired()) {
            checkTwoTitles(test, code, result, spec.titles[0].tmdTitleID);
            test.checkInputs(before, true);
            finished = (code == Error::Ok);
            break;
        }
        ++failurePoints;
        CHECK(code == Error::AllocError);
        CHECK(!result.ok);
        checkTitlePrefix(test);
        const bool hasRoot = pathExists(test.root);
        test.checkInputs(before, hasRoot);
        if (hasRoot) removeTree(test.root);
    }
    CHECK(failurePoints > 0);
    CHECK(finished);
    std::printf("alloc sweep: %ld failure points\n", failurePoints);
}

void testPipelineTicketTitleId() {
    auto spec = standardDisc(1);
    spec.titles[0].tmdTitleID = spec.titles[0].titleID + 1;
    Scenario test(spec);
    const auto before = test.snapshotInputs();
    ExtractResult result;
    const auto code = extract(test, result);
    checkResult(code, result, true, {test.titlePath(0)}, spec.titles[0].tmdTitleID, "");
    checkTitleDir(test.root, test.disc.expected[0], true);
    CHECK(listNames(test.root) == Names({test.disc.expected[0].dirName}));
    test.checkInputs(before, true);
}

void testPipelineWriteFailure() {
    constexpr rlim_t fileSizeLimit = 0x4000;
    Scenario test(standardDisc(2));
    const auto before = test.snapshotInputs();
    ExtractResult result;
    Error code;
    {
        FileSizeLimit limit(fileSizeLimit);
        code = extract(test, result);
    }
    CHECK(code == Error::IoError);
    CHECK(!result.ok);
    CHECK(listNames(test.root).empty());
    test.checkInputs(before, true);
}

void testPipelineReadFailure() {
    const auto spec = standardDisc(2);
    Scenario test(spec);
    CHECK(fs::file_size(test.disc.wuxPath) == test.disc.lastSectorFileOffset + kDiscSectorSize);
    fs::resize_file(test.disc.wuxPath, test.disc.lastSectorFileOffset);
    const auto before = test.snapshotInputs();
    ExtractResult result;
    std::vector<ProgressCall> calls;
    const auto code = extract(test, result, recordProgress, &calls);
    CHECK(!calls.empty() && calls.back().current == (int)kContentIdsInTmdOrder.size() + 1);
    checkFirstTitleOnly(test, code, result, spec.titles[0].tmdTitleID);
    CHECK(!pathExists(test.titlePath(1)));
    test.checkInputs(before, true);
}

void testPipelineBadSiFst() {
    auto spec = standardDisc(1);
    spec.badSiFst = true;
    Scenario test(spec);
    const auto before = test.snapshotInputs();
    ExtractResult result;
    CHECK(extract(test, result) == Error::BadSignature);
    CHECK(result.error.rfind("SI FST parse: ", 0) == 0);
    checkNoOutput(test, before, result);
}

void testPipelineBadGmFst() {
    auto spec = standardDisc(2);
    spec.titles[1].wrongContentKeyInTicket = true;
    Scenario test(spec);
    const auto before = test.snapshotInputs();
    ExtractResult result;
    const auto code = extract(test, result);
    checkFirstTitleOnly(test, code, result, spec.titles[0].tmdTitleID);
    CHECK(!pathExists(test.titlePath(1)));
    test.checkInputs(before, true);
}




void testPipelineMetadataWriteFailure() {
    auto spec = standardDisc(1);
    size_t largestApp = 0;
    {
        Scenario base(spec);
        for (const auto& file : base.disc.expected[0].files)
            if (fs::path(file.first).extension() == ".app")
                largestApp = std::max(largestApp, file.second.size());
    }
    constexpr size_t metadataSlack = 0x400;
    constexpr size_t certExcess = 0x1000;
    const size_t limitBytes = largestApp + metadataSlack;
    const size_t certSize = limitBytes + certExcess;
    spec.titles[0].certSize = (unsigned)certSize;

    Scenario test(spec);
    const auto before = test.snapshotInputs();
    ExtractResult result;
    Error code;
    {
        FileSizeLimit limit(limitBytes);
        code = extract(test, result);
    }
    CHECK(code == Error::IoError);
    CHECK(!result.ok);
    CHECK(result.error == test.disc.expected[0].siDirName + ": write title.cert: i/o error");
    CHECK(listNames(test.root).empty());
    test.checkInputs(before, true);
}



void testPipelineContentAtImageEnd() {
    auto spec = standardDisc(2);
    spec.titles[1].index2SizeOverride = kDiscImageSize - gmContentOffset(1, kContent2Lba);
    Scenario test(spec);
    const auto before = test.snapshotInputs();
    ExtractResult result;
    const auto code = extract(test, result);
    checkTwoTitles(test, code, result, spec.titles[0].tmdTitleID);
    test.checkInputs(before, true);
}


void testPipelineContentSizeAbove32Bits() {
    auto spec = standardDisc(1);
    spec.titles[0].index2SizeOverride = 0x100001234ULL;
    checkOversizedContent(spec);
}

void testPipelineBadGmHeader() {
    auto spec = standardDisc(2);
    spec.titles[1].badGmHeader = true;
    Scenario test(spec);
    const auto before = test.snapshotInputs();
    ExtractResult result;
    const auto code = extract(test, result);
    checkFirstTitleOnly(test, code, result, spec.titles[0].tmdTitleID);
    test.checkInputs(before, true);
}

void testPipelineGmNameForms() {
    auto spec = standardDisc(2);
    // The title ID needs a hex letter for its GM name to change case.
    spec.titles[0].titleID += 0xA;
    spec.titles[0].tmdTitleID = spec.titles[0].titleID;
    spec.titles[0].gmNameLowercase = true;
    spec.titles[1].gmNameSuffix = "0";
    Scenario test(spec);
    const auto before = test.snapshotInputs();
    ExtractResult result;
    const auto code = extract(test, result);
    checkTwoTitles(test, code, result, spec.titles[0].tmdTitleID);
    test.checkInputs(before, true);
}

void testPipelinePassOneCancel() {
    Scenario test(standardDisc(2));
    const auto before = test.snapshotInputs();
    auto cancel = [](void*) { return false; };
    ExtractResult result;
    const auto code = extract(test, result, nullptr, nullptr, cancel);
    checkCancelled(code, result);
    checkNoOutput(test, before, result);
}





void testPipelineMetadataPathOccupied() {
    const struct {
        const char* file;
        U32 contentId;
        const char* errorSuffix;
    } rows[] = {
        {"0000002A.h3", kContent2Id, ": write .h3: "},
        {"00000025.h3", kContent1Id, ": write .h3: "},
        {"title.tmd", kContent1Id, ": write title.tmd: "},
        {"title.tik", kContent1Id, ": write title.tik: "},
        {"title.cert", kContent1Id, ": write title.cert: "},
    };
    struct OccupiedPath {
        std::string path;
        U32 contentId;
        bool created = false;
    };
    for (const auto& row : rows) {
        Scenario test(standardDisc(1));
        const auto before = test.snapshotInputs();
        OccupiedPath occupied{test.titlePath(0) + "/" + row.file, row.contentId};
        auto progress = [](int, int, U32 id, U64, U64, void* user) {
            auto& target = *static_cast<OccupiedPath*>(user);
            if (id == target.contentId && !target.created) {
                fs::create_directory(target.path);
                target.created = true;
            }
            return true;
        };
        ExtractResult result;
        const auto code = extract(test, result, progress, &occupied);
        CHECK(code == Error::IoError);
        const auto prefix = test.disc.expected[0].siDirName + row.errorSuffix;
        const bool prefixMatches = result.error.rfind(prefix, 0) == 0;
        CHECK(prefixMatches);
        if (!prefixMatches) {
            std::printf("metadata write failure (%s): %s\n", row.file, result.error.c_str());
            return;
        }
        CHECK(listNames(test.root).empty());
        test.checkInputs(before, true);
    }
}



void testPipelineFreeSpace() {
    Scenario probe(standardDisc(1));
    U64 apps = 0, meta = 0;
    for (const auto& file : probe.disc.expected[0].files) {
        if (fs::path(file.first).extension() == ".app") apps += file.second.size();
        else if (fs::path(file.first).extension() != ".h3") meta += file.second.size();
    }
    // The guard counts the whole h3 region, including its offset table.
    constexpr U64 spaceCheckSlackBytes = 2ULL * 1024 * 1024;
    const U64 need = apps + meta + kH3ListSize + spaceCheckSlackBytes;
    for (int k = 0; k < 2; ++k) {
        Scenario test(standardDisc(1));
        ExtractResult result;
        Error code;
        {
            PipelineWrapGuard reset;
            setFakeFreeBytes((long long)(k == 0 ? need - 1 : need));
            code = extract(test, result);
        }
        if (k == 0) CHECK(code == Error::NoSpace);
        else CHECK(code == Error::Ok);
    }
}


