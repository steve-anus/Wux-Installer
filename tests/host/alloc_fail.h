#ifndef HOST_ALLOC_FAIL_H
#define HOST_ALLOC_FAIL_H

void setAllocsLeft(long n);
bool allocFailureFired();
void clearAllocFailureFired();

#endif
