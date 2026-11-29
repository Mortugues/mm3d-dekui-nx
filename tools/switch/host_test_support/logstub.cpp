// Test-only logging stub: the real backend lives in citra_common.
#include "common/logging/log.h"
#include <cstdio>
namespace Common::Log {
void FmtLogMessageImpl(Class, Level, const char* file, unsigned int line, const char*,
                       fmt::string_view format, const fmt::format_args& args) {
    std::fprintf(stderr, "[log %s:%u] %s\n", file, line, fmt::vformat(format, args).c_str());
}
} // namespace Common::Log
