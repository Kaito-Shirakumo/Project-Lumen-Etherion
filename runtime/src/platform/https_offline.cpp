#include "https.h"
#include "../exception_report.h"

namespace host {
void download_https(const std::string&, const std::filesystem::path&, uint64_t) {
    exception_report::raise("Downloads are disabled in this offline build.");
}
}
