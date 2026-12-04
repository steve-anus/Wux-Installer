#include "pipeline_wraps.h"

#include <sys/statvfs.h>

extern "C" int __real_statvfs(const char*, struct statvfs*);

static long long g_fakeFreeBytes = -1;

void setFakeFreeBytes(long long bytes) { g_fakeFreeBytes = bytes; }

extern "C" int __wrap_statvfs(const char* path, struct statvfs* stats) {
    int result = __real_statvfs(path, stats);
    if (result == 0 && g_fakeFreeBytes >= 0) {
        stats->f_frsize = 1;
        stats->f_bsize = 1;
        stats->f_blocks = (fsblkcnt_t)g_fakeFreeBytes + 1;
        stats->f_bavail = (fsblkcnt_t)g_fakeFreeBytes;
    }
    return result;
}
