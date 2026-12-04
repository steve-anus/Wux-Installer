#include "check.h"

#include <exception>

void testPipelineSuccess();
void testPipelineReplace();
void testPipelineProgress();
void testPipelineBoundaryCancel();
void testPipelineChunkCancel();
void testPipelineMissingGm();
void testPipelineContentRange();
void testPipelineDuplicateTitle();
void testPipelineMissingH3();
void testPipelineWrongGameKey();
void testPipelineWrongCommonKey();
void testPipelineTruncatedWux();
void testPipelineMissingGameKey();
void testPipelineMissingCommonKey();
void testPipelineAllocations();
void testPipelineTicketTitleId();
void testPipelineWriteFailure();
void testPipelineReadFailure();
void testPipelineBadSiFst();
void testPipelineBadGmFst();
void testPipelineMetadataWriteFailure();
void testPipelineContentAtImageEnd();
void testPipelineContentSizeAbove32Bits();
void testPipelineBadGmHeader();
void testPipelineGmNameForms();
void testPipelinePassOneCancel();
void testPipelineMetadataPathOccupied();
void testPipelineFreeSpace();

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);   // keep output if a test crashes
    const struct {
        const char* name;
        void (*run)();
    } scenarios[] = {
        {"two titles", testPipelineSuccess},
        {"replace old output", testPipelineReplace},
        {"progress", testPipelineProgress},
        {"cancel at title boundary", testPipelineBoundaryCancel},
        {"cancel inside title", testPipelineChunkCancel},
        {"missing GM partition", testPipelineMissingGm},
        {"content past image", testPipelineContentRange},
        {"duplicate title ID", testPipelineDuplicateTitle},
        {"missing h3 list", testPipelineMissingH3},
        {"wrong game key", testPipelineWrongGameKey},
        {"wrong common key", testPipelineWrongCommonKey},
        {"truncated .wux", testPipelineTruncatedWux},
        {"missing key file", testPipelineMissingGameKey},
        {"missing common key file", testPipelineMissingCommonKey},
        {"allocation failures", testPipelineAllocations},
        {"ticket and TMD title IDs differ", testPipelineTicketTitleId},
        {"output write fails", testPipelineWriteFailure},
        {"content sector missing", testPipelineReadFailure},
        {"invalid SI FST signature", testPipelineBadSiFst},
        {"one GM FST has the wrong key", testPipelineBadGmFst},
        {"metadata write fails", testPipelineMetadataWriteFailure},
        {"content ends at image boundary", testPipelineContentAtImageEnd},
        {"content size above 32 bits", testPipelineContentSizeAbove32Bits},
        {"invalid GM partition signature", testPipelineBadGmHeader},
        {"lowercase and suffixed GM names", testPipelineGmNameForms},
        {"cancel before pass one", testPipelinePassOneCancel},
        {"metadata path occupied by a directory", testPipelineMetadataPathOccupied},
        {"free space at the extraction threshold", testPipelineFreeSpace},
    };
    for (const auto& scenario : scenarios) {
        const int before = g_failures;
        try {
            scenario.run();
        } catch (const std::exception& e) {
            std::printf("Exception: %s\n", e.what());
            CHECK(false);
        }
        if (g_failures != before)
            std::printf("Scenario failed: %s\n", scenario.name);
    }
    if (g_failures) {
        std::printf("PIPELINE TESTS FAILED: %d of %d checks\n", g_failures, g_checks);
        return 1;
    }
    std::printf("PIPELINE TESTS OK: %d checks\n", g_checks);
    return 0;
}
