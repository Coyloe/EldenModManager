#include "loader.h"

// Runs inside the crash handler: no heap, no CRT calls, just loops over the caller's fixed arrays.
static int range_of(uintptr_t a, const ModRange* ranges, size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        if (a >= ranges[i].begin && a < ranges[i].end) {
            return (int)i;
        }
    }
    return -1;
}

int culprit(uintptr_t crash_address, const uintptr_t* frames, size_t frame_count, const ModRange* ranges, size_t range_count)
{
    int hit = range_of(crash_address, ranges, range_count);
    for (size_t i = 0; hit < 0 && i < frame_count; ++i) {
        hit = range_of(frames[i], ranges, range_count);
    }
    return hit;
}
