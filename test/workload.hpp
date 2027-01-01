#ifndef FASTLOG_WORKLOAD_HPP
#define FASTLOG_WORKLOAD_HPP

#include "fastlog.h"
#include <cstdint>
#include <string>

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
    double elapsedSeconds = 0.0;
    double throughputMsgsPerSec = 0.0;
    double throughputMBPerSec = 0.0;
    double p50LatencyNs = 0.0;
    double p95LatencyNs = 0.0;
    double p99LatencyNs = 0.0;
    double maxLatencyNs = 0.0;
};

WorkloadStats run_realistic_workload(const WorkloadConfig &config);

#endif // FASTLOG_WORKLOAD_HPP
