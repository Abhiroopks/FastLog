#ifndef FASTLOG_WORKLOAD_HPP
#define FASTLOG_WORKLOAD_HPP

#include "fastlog.h"
#include <chrono>
#include <cstdint>
#include <string>
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
#include <x86intrin.h>
#endif

// Serialized CPU cycle counter helpers
inline uint64_t read_tsc_start()
{
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
    _mm_lfence();
    return __rdtsc();
#elif defined(__aarch64__)
    uint64_t val;
    asm volatile("isb; mrs %0, cntvct_el0" : "=r"(val));
    return val;
#else
    return static_cast<uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
#endif
}

inline uint64_t read_tsc_end()
{
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
    unsigned int aux = 0;
    uint64_t tsc = __rdtscp(&aux);
    _mm_lfence();
    return tsc;
#elif defined(__aarch64__)
    uint64_t val;
    asm volatile("isb; mrs %0, cntvct_el0" : "=r"(val));
    return val;
#else
    return static_cast<uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
#endif
}

struct WorkloadConfig
{
    unsigned int durationMs = 5000;
    unsigned int numThreads = 0; // 0 = auto-detect hardware concurrency (min 4)
    unsigned int bufferSize = DEFAULT_BUFFER_SIZE;
    unsigned int queueSize = DEFAULT_LOG_QUEUE_SIZE;
    unsigned int logFileMaxSize = DEFAULT_LOG_FILE_SIZE;
    unsigned int flushIntervalMs = 250;
    bool blocking = false;
    bool stdOut = false;
    bool keepLogs = false;
    bool printSummary = true;
    std::string logFile = "workload_output.log";
};

struct WorkloadStats
{
    unsigned int threadsUsed = 0;
    uint64_t totalMessagesAttempted = 0;
    uint64_t totalMessagesFlushed = 0;
    uint64_t totalPayloadBytes = 0;
    uint64_t elapsedCycles = 0;
    double throughputCyclesPerMsg = 0.0;
    double throughputCyclesPerByte = 0.0;
    double p50LatencyCycles = 0.0;
    double p95LatencyCycles = 0.0;
    double p99LatencyCycles = 0.0;
    double maxLatencyCycles = 0.0;
};

WorkloadStats run_realistic_workload(const WorkloadConfig &config);

#endif // FASTLOG_WORKLOAD_HPP
