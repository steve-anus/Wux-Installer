#include "utils/logger.h"

#include <stdarg.h>
#include <stdio.h>

void log_init(void) {}
void log_deinit(void) {}
void log_print(const char *str) { (void)str; }

void log_printf(const char *format, ...) {
    // Format into a discarded buffer so the sanitizers check every argument the format reads.
    char buffer[512];
    va_list args;
    va_start(args, format);
    vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);
}
