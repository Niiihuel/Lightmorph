//
//  Created by ktiays on 2026/9/13.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#include "Bridge/DiagnosticSink.h"
#include "Diagnostics/Diagnostics.h"
#import <os/log.h>
#include <mutex>
#include <string>
#include <unordered_map>

namespace lightmorph::bridge {

namespace {

os_log_t logForCategory(const char *category) {
    static std::mutex mutex;
    static std::unordered_map<std::string, os_log_t> logs;
    const std::lock_guard<std::mutex> lock(mutex);
    auto &log = logs[category];
    if (!log) {
        log = os_log_create("io.github.niiihuel.Lightmorph", category);
    }
    return log;
}

void reportToSystemLog(const lightmorph::Diagnostic &diagnostic) {
    os_log_t log = logForCategory(diagnostic.category);
    const std::string text(diagnostic.message);
    switch (diagnostic.level) {
        case lightmorph::DiagnosticLevel::Error:
            os_log_error(log, "%{public}s", text.c_str());
            break;
        case lightmorph::DiagnosticLevel::Misuse:
            os_log_fault(log, "%{public}s", text.c_str());
            break;
        case lightmorph::DiagnosticLevel::Trace:
            os_log_debug(log, "%{public}s", text.c_str());
            break;
    }
}

} // namespace

void installSystemLogSink() {
    static const bool installed = [] {
        lightmorph::setDiagnosticSink(reportToSystemLog);
        return true;
    }();
    (void)installed;
}

} // namespace lightmorph::bridge
