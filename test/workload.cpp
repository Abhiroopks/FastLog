#include "workload.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <thread>
#include <vector>

namespace {

enum class WorkerRole {
    HOT_PATH,
    BURST_BATCH,
    DIAGNOSTIC_AUDIT
};

struct alignas(64) ThreadMetrics
{
    WorkerRole role = WorkerRole::HOT_PATH;
    uint64_t messagesAttempted = 0;
    uint64_t payloadBytes = 0;
    std::vector<uint64_t> sampledLatenciesNs;
};

// Fast deterministic PRNG (SplitMix64) to avoid std::mt19937 overhead in hot loops
inline uint64_t splitmix64(uint64_t &state)
{
    uint64_t z = (state += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
}

// Simulate lightweight application work between log calls
inline uint64_t simulate_app_work(uint64_t &rngState, unsigned int iterations)
{
    uint64_t acc = rngState;
    for (unsigned int i = 0; i < iterations; ++i) {
        acc = (acc * 6364136223846793005ULL) + 1442695040888963407ULL;
        acc ^= (acc >> 17);
    }
    rngState = acc;
    return acc;
}

std::string build_large_payload(uint64_t seq, uint64_t seed, size_t targetBytes)
{
    std::string payload;
    payload.reserve(targetBytes + 64);
    payload.append("{\"event\":\"audit_dump\",\"seq\":");
    payload.append(std::to_string(seq));
    payload.append(",\"trace_id\":\"0x");
    payload.append(std::to_string(seed));
    payload.append("\",\"metrics\":[");

    int idx = 0;
    while (payload.size() < targetBytes) {
        if (idx > 0) {
            payload.push_back(',');
        }
        payload.append("{\"k\":\"metric_");
        payload.append(std::to_string(idx));
        payload.append("\",\"v\":");
        payload.append(std::to_string((seed + idx * 31) % 100000));
        payload.push_back('}');
        ++idx;
    }
    payload.append("]}");
    return payload;
}

// Distinct call-site functions so std::source_location captures varied functions/lines
[[gnu::noinline]] void log_hot_transaction(FastLog &logger,
                                           unsigned int tid,
                                           uint64_t seq,
                                           uint64_t workHash,
                                           uint64_t &bytesOut)
{
    std::string msg = "tx_commit tid=" + std::to_string(tid)
                      + " seq=" + std::to_string(seq)
                      + " order_id=" + std::to_string(workHash % 10000000)
                      + " qty=" + std::to_string((workHash % 500) + 1)
                      + " px=" + std::to_string(100 + (workHash % 250)) + ".25";
    bytesOut += msg.size();
    logger.info(std::move(msg));
}

[[gnu::noinline]] void log_hot_debug_trace(FastLog &logger,
                                           unsigned int tid,
                                           uint64_t seq,
                                           uint64_t workHash,
                                           uint64_t &bytesOut)
{
    std::string msg = "cache_probe tid=" + std::to_string(tid)
                      + " seq=" + std::to_string(seq)
                      + " shard=" + std::to_string(workHash & 63)
                      + " hit_rate=0." + std::to_string(80 + (workHash % 20));
    bytesOut += msg.size();
    logger.debug(std::move(msg));
}

[[gnu::noinline]] void log_hot_warning(FastLog &logger,
                                       unsigned int tid,
                                       uint64_t seq,
                                       uint64_t workHash,
                                       uint64_t &bytesOut)
{
    std::string msg = "queue_depth_elevated tid=" + std::to_string(tid)
                      + " seq=" + std::to_string(seq)
                      + " pending=" + std::to_string(256 + (workHash % 1024))
                      + " upstream=gateway-" + std::to_string(workHash % 8);
    bytesOut += msg.size();
    logger.warning(std::move(msg));
}

[[gnu::noinline]] void log_batch_entry(FastLog &logger,
                                       unsigned int tid,
                                       uint64_t seq,
                                       uint64_t workHash,
                                       bool largeSummary,
                                       uint64_t &bytesOut)
{
    if (largeSummary) {
        std::string msg = build_large_payload(seq, workHash, 1536);
        bytesOut += msg.size();
        logger.info(std::move(msg));
    } else {
        std::string msg = "telemetry_sample tid=" + std::to_string(tid)
                          + " batch_seq=" + std::to_string(seq)
                          + " cpu_pct=" + std::to_string(10 + (workHash % 85))
                          + " rss_kb=" + std::to_string(65536 + (workHash % 524288))
                          + " rx_pkts=" + std::to_string(workHash % 50000)
                          + " tx_pkts=" + std::to_string((workHash >> 8) % 50000)
                          + " node=worker-pool-" + std::to_string(tid);
        bytesOut += msg.size();
        logger.debug(std::move(msg));
    }
}

[[gnu::noinline]] void log_diagnostic_event(FastLog &logger,
                                            unsigned int tid,
                                            uint64_t seq,
                                            uint64_t workHash,
                                            uint64_t &bytesOut)
{
    const uint64_t roll = workHash % 100;
    if (roll < 20) {
        std::string msg = build_large_payload(seq, workHash, 4096);
        bytesOut += msg.size();
        logger.critical(std::move(msg));
    } else if (roll < 70) {
        std::string msg = build_large_payload(seq, workHash, 512);
        bytesOut += msg.size();
        logger.warning(std::move(msg));
    } else {
        std::string msg = "health_check tid=" + std::to_string(tid)
                          + " seq=" + std::to_string(seq)
                          + " status=OK active_conns=" + std::to_string(100 + (workHash % 4000));
        bytesOut += msg.size();
        logger.info(std::move(msg));
    }
}

template <typename Fn>
inline void measure_sampled_latency(uint64_t iter,
                                    std::vector<uint64_t> &samples,
                                    Fn &&fn)
{
    // Sample 1 out of every 64 log calls to keep timer overhead negligible in profiles
    if ((iter & 63ULL) == 0ULL) {
        const auto t0 = std::chrono::steady_clock::now();
        fn();
        const auto t1 = std::chrono::steady_clock::now();
        const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count();
        samples.push_back(static_cast<uint64_t>(ns > 0 ? ns : 0));
    } else {
        fn();
    }
}

void cleanup_workload_logs(const std::string &logFile)
{
    const std::filesystem::path p(logFile);
    const std::filesystem::path dir = p.has_parent_path() ? p.parent_path() : std::filesystem::current_path();
    const std::string base = p.stem().string();
    const std::string ext = p.has_extension() ? p.extension().string() : ".log";
    const std::string prefix = base + "-";

    std::error_code ec;
    for (const auto &entry : std::filesystem::directory_iterator(dir, ec)) {
        if (!entry.is_regular_file(ec)) {
            continue;
        }
        const std::string fname = entry.path().filename().string();
        if (fname.rfind(prefix, 0) == 0 &&
            fname.size() > prefix.size() + ext.size() &&
            fname.compare(fname.size() - ext.size(), ext.size(), ext) == 0) {
            std::filesystem::remove(entry.path(), ec);
        }
    }
}

double percentile(const std::vector<uint64_t> &sorted, double p)
{
    if (sorted.empty()) {
        return 0.0;
    }
    const size_t idx = static_cast<size_t>(p * static_cast<double>(sorted.size() - 1));
    return static_cast<double>(sorted[idx]);
}

} // namespace

WorkloadStats run_realistic_workload(const WorkloadConfig &config)
{
    const unsigned int numThreads = config.numThreads > 0
                                        ? config.numThreads
                                        : std::max(4u, std::thread::hardware_concurrency());

    WorkloadStats stats;
    stats.threadsUsed = numThreads;
    std::vector<uint64_t> allLatencies;

    {
        FastLog logger(config.logFile,
                       config.stdOut,
                       config.bufferSize,
                       config.queueSize,
                       config.logFileMaxSize,
                       config.blocking);

#ifdef TESTING
        const uint64_t startFlushedCount = logger.getLogCount();
#endif

        std::vector<ThreadMetrics> metrics(numThreads);
        for (unsigned int t = 0; t < numThreads; ++t) {
            if (t % 4 == 2) {
                metrics[t].role = WorkerRole::BURST_BATCH;
            } else if (t % 4 == 3) {
                metrics[t].role = WorkerRole::DIAGNOSTIC_AUDIT;
            } else {
                metrics[t].role = WorkerRole::HOT_PATH;
            }
            metrics[t].sampledLatenciesNs.reserve(4096);
        }

        std::atomic<unsigned int> readyThreads{0};
        std::atomic<bool> startFlag{false};
        std::atomic<bool> stopFlag{false};

        std::vector<std::thread> workers;
        workers.reserve(numThreads);

        for (unsigned int t = 0; t < numThreads; ++t) {
            workers.emplace_back([t, &logger, &metrics, &readyThreads, &startFlag, &stopFlag]() {
                ThreadMetrics &myMetrics = metrics[t];
                uint64_t rng = 0x123456789abcdef0ULL ^ (static_cast<uint64_t>(t + 1) * 0x9e3779b97f4a7c15ULL);
                uint64_t seq = 0;

                readyThreads.fetch_add(1, std::memory_order_release);
                while (!startFlag.load(std::memory_order_acquire)) {
                    std::this_thread::yield();
                }

                if (myMetrics.role == WorkerRole::HOT_PATH) {
                    while (!stopFlag.load(std::memory_order_relaxed)) {
                        const uint64_t workHash = simulate_app_work(rng, 16);
                        const uint64_t roll = splitmix64(rng) % 100;

                        measure_sampled_latency(seq, myMetrics.sampledLatenciesNs, [&]() {
                            if (roll < 60) {
                                log_hot_transaction(logger, t, seq, workHash, myMetrics.payloadBytes);
                            } else if (roll < 95) {
                                log_hot_debug_trace(logger, t, seq, workHash, myMetrics.payloadBytes);
                            } else {
                                log_hot_warning(logger, t, seq, workHash, myMetrics.payloadBytes);
                            }
                        });
                        ++seq;
                    }
                } else if (myMetrics.role == WorkerRole::BURST_BATCH) {
                    while (!stopFlag.load(std::memory_order_relaxed)) {
                        // Quiet compute phase before a high-rate burst
                        std::this_thread::sleep_for(std::chrono::milliseconds(5));
                        if (stopFlag.load(std::memory_order_relaxed)) {
                            break;
                        }

                        const unsigned int burstSize = 512;
                        for (unsigned int b = 0; b < burstSize; ++b) {
                            const uint64_t workHash = simulate_app_work(rng, 4);
                            const bool isSummary = (b == burstSize - 1);
                            measure_sampled_latency(seq, myMetrics.sampledLatenciesNs, [&]() {
                                log_batch_entry(logger, t, seq, workHash, isSummary, myMetrics.payloadBytes);
                            });
                            ++seq;
                        }
                    }
                } else {
                    // DIAGNOSTIC_AUDIT: lower frequency, larger structured payloads
                    while (!stopFlag.load(std::memory_order_relaxed)) {
                        const uint64_t workHash = simulate_app_work(rng, 64);
                        measure_sampled_latency(seq, myMetrics.sampledLatenciesNs, [&]() {
                            log_diagnostic_event(logger, t, seq, workHash, myMetrics.payloadBytes);
                        });
                        ++seq;
                        std::this_thread::sleep_for(std::chrono::microseconds(250));
                    }
                }

                myMetrics.messagesAttempted = seq;
            });
        }

        while (readyThreads.load(std::memory_order_acquire) < numThreads) {
            std::this_thread::yield();
        }

        const auto startTime = std::chrono::steady_clock::now();
        startFlag.store(true, std::memory_order_release);

        const auto endDeadline = startTime + std::chrono::milliseconds(config.durationMs);
        while (std::chrono::steady_clock::now() < endDeadline) {
            if (config.flushIntervalMs > 0) {
                std::this_thread::sleep_for(std::chrono::milliseconds(config.flushIntervalMs));
                logger.flush();
            } else {
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
            }
        }

        stopFlag.store(true, std::memory_order_release);
        for (auto &w : workers) {
            if (w.joinable()) {
                w.join();
            }
        }

        logger.flush();
        const auto endTime = std::chrono::steady_clock::now();
        stats.elapsedSeconds = std::chrono::duration<double>(endTime - startTime).count();

        for (const auto &m : metrics) {
            stats.totalMessagesAttempted += m.messagesAttempted;
            stats.totalPayloadBytes += m.payloadBytes;
            allLatencies.insert(allLatencies.end(),
                                m.sampledLatenciesNs.begin(),
                                m.sampledLatenciesNs.end());
        }

#ifdef TESTING
        const uint64_t endFlushedCount = logger.getLogCount();
        stats.totalMessagesFlushed = endFlushedCount >= startFlushedCount
                                         ? (endFlushedCount - startFlushedCount)
                                         : 0;
#endif
    }

    if (!config.keepLogs) {
        cleanup_workload_logs(config.logFile);
    }

    if (stats.elapsedSeconds > 0.0) {
        stats.throughputMsgsPerSec = static_cast<double>(stats.totalMessagesAttempted) / stats.elapsedSeconds;
        stats.throughputMBPerSec = (static_cast<double>(stats.totalPayloadBytes) / (1024.0 * 1024.0))
                                   / stats.elapsedSeconds;
    }

    if (!allLatencies.empty()) {
        std::sort(allLatencies.begin(), allLatencies.end());
        stats.p50LatencyNs = percentile(allLatencies, 0.50);
        stats.p95LatencyNs = percentile(allLatencies, 0.95);
        stats.p99LatencyNs = percentile(allLatencies, 0.99);
        stats.maxLatencyNs = static_cast<double>(allLatencies.back());
    }

    if (config.printSummary) {
        std::cout << std::fixed << std::setprecision(2)
                  << "\n=== FastLog Realistic Workload Summary ===\n"
                  << "  Threads:            " << stats.threadsUsed << "\n"
                  << "  Duration:           " << stats.elapsedSeconds << " s\n"
                  << "  Blocking mode:      " << (config.blocking ? "enabled" : "disabled") << "\n"
                  << "  Messages attempted: " << stats.totalMessagesAttempted << "\n"
#ifdef TESTING
                  << "  Messages flushed:   " << stats.totalMessagesFlushed << "\n"
#endif
                  << "  Payload volume:     " << (static_cast<double>(stats.totalPayloadBytes) / (1024.0 * 1024.0)) << " MB\n"
                  << "  Throughput:         " << stats.throughputMsgsPerSec << " msgs/s ("
                  << stats.throughputMBPerSec << " MB/s)\n"
                  << "  Enqueue latency:    p50=" << stats.p50LatencyNs
                  << " ns, p95=" << stats.p95LatencyNs
                  << " ns, p99=" << stats.p99LatencyNs
                  << " ns, max=" << stats.maxLatencyNs << " ns\n"
                  << "==========================================\n\n";
    }

    return stats;
}
