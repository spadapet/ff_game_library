#include "pch.h"
#include "base/timer.h"

int64_t ff_timer_perf_counter(void)
{
    LARGE_INTEGER value;
    QueryPerformanceCounter(&value);
    return value.QuadPart;
}

double ff_timer_perf_frequency(void)
{
    static double frequency;

    if (!frequency)
    {
        LARGE_INTEGER value;
        QueryPerformanceFrequency(&value);
        frequency = (double)value.QuadPart;
    }

    return frequency;
}