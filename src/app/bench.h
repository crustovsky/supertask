// Timing marks for tools/bench.sh. Active only with SUPERTASK_BENCH=1; each
// prints one line to stderr: "bench <name> <value>".
#pragma once

namespace bench {

void init();
bool enabled();
// Milliseconds since the launch: since SUPERTASK_BENCH_T0 (epoch
// nanoseconds, taken by the script before exec, so that loading the
// libraries counts) or else since init().
void mark(const char* name);
void value(const char* name, long long number);

} // namespace bench
