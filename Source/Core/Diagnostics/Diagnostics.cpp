//
//  Created by ktiays on 2026/9/13.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#include "Diagnostics/Diagnostics.h"
#include <cstdio>
#include <cstdlib>
#include <mutex>

namespace lightmorph {

namespace {

void writeToStandardError(const Diagnostic &diagnostic) {
    std::string line = "Lightmorph ";
    line.append(diagnostic.category);
    line.append(": ");
    line.append(diagnostic.message);
    line.push_back('\n');
    std::fputs(line.c_str(), stderr);
}

thread_local bool silencesThread = false;

std::mutex &sinkMutex() {
    static std::mutex mutex;
    return mutex;
}

DiagnosticSink &storedSink() {
    static DiagnosticSink sink = writeToStandardError;
    return sink;
}

} // namespace

void setDiagnosticSink(DiagnosticSink sink) {
    const std::lock_guard<std::mutex> lock(sinkMutex());
    storedSink() = sink ? std::move(sink) : DiagnosticSink(writeToStandardError);
}

DiagnosticSink diagnosticSink() {
    const std::lock_guard<std::mutex> lock(sinkMutex());
    return storedSink();
}

void setSilencesDiagnosticsOfThread(bool silences) {
    silencesThread = silences;
}

void reportDiagnostic(DiagnosticLevel level, const char *category, std::string_view message) {
    if (silencesThread) {
        return;
    }
    // Copy the sink so a report from inside a sink cannot deadlock or observe a torn replacement.
    const DiagnosticSink sink = diagnosticSink();
    sink(Diagnostic{level, category, message});
}

void writeTraceLine(std::string_view line) {
    std::string text(line);
    text.push_back('\n');
    std::fputs(text.c_str(), stderr);
}

void failAssertion(const char *condition, const char *message, const char *file, int line) {
    silencesThread = false;
    reportDiagnostic(DiagnosticLevel::Misuse, "Assertion",
        diagnostics::message(file, ":", line, ": ", message, " (", condition, ")"));
    std::abort();
}

} // namespace lightmorph
