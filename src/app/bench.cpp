#include "bench.h"

#include <cstdio>
#include <cstdlib>
#include <ctime>

namespace bench {

namespace {

bool active = false;
long long start = 0;

long long now()
{
    timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    return t.tv_sec * 1000000000LL + t.tv_nsec;
}

} // namespace

void init()
{
    const char* env = std::getenv("SUPERTASK_BENCH");
    active = env && *env && *env != '0';
    const char* t0 = std::getenv("SUPERTASK_BENCH_T0");
    start = t0 && *t0 ? std::strtoll(t0, nullptr, 10) : now();
}

bool enabled()
{
    return active;
}

void mark(const char* name)
{
    if (active)
        value(name, (now() - start) / 1000000);
}

void value(const char* name, long long number)
{
    if (!active)
        return;
    std::fprintf(stderr, "bench %s %lld\n", name, number);
    std::fflush(stderr);
}

} // namespace bench
