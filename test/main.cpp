#include "fastlog.h"
#include "workload.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
#include <x86intrin.h>
#endif
#include <gtest/gtest.h>
#include <iomanip>
#include <iostream>
#include <optional>
#include <regex>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

const std::string LOG_FILE_EXTENSION = ".log";
const std::string LOG_FILE_BASE_NAME = "test_output";
const bool ENABLE_STDOUT = false;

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

// Helper to wait until FastLog writes a specific target number of logs to file
bool wait_for_written_log_count(FastLog &logger, int targetCount, double timeoutSeconds = 15.0)
{
    auto startWait = std::chrono::high_resolution_clock::now();
    while (logger.getLogCount() < targetCount) {
        auto now = std::chrono::high_resolution_clock::now();
        double elapsed = std::chrono::duration<double>(now - startWait).count();
        if (elapsed > timeoutSeconds) {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::microseconds(200));
    }
    return true;
}

// waits for logCount in FastLog to stabilize and returns the count.
int getStableCount(FastLog &logger)
{
    int stableCount = logger.getLogCount();
    while (true) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        int current = logger.getLogCount();
        if (current == stableCount) {
            break;
        }
        stableCount = current;
    }

    return stableCount;
}

// Validate that FastLog cannot be instantiated without constructor parameters (no uninitialized access)
TEST(FastLogTest, test_uninitialized_access)
{
    static_assert(!std::is_default_constructible_v<FastLog>,
                  "FastLog must require constructor arguments and not be default constructible");
    ASSERT_FALSE(std::is_default_constructible_v<FastLog>);
}

// Validate constructor initialization and creation of multiple FastLog instances
TEST(FastLogTest, test_initialization_and_reinitialization)
{
    ASSERT_NO_THROW({
        FastLog logger(LOG_FILE_BASE_NAME + LOG_FILE_EXTENSION, ENABLE_STDOUT);
    }) << "FastLog constructor should succeed without throwing";

    ASSERT_NO_THROW({
        FastLog anotherLogger("another_log.log", true);
    }) << "Creating another FastLog instance should succeed";
}

TEST(FastLogTest, test_fatal)
{
    FastLog logger(LOG_FILE_BASE_NAME + LOG_FILE_EXTENSION, ENABLE_STDOUT);
    ASSERT_DEATH(logger.fatal("Fatal exception, test will terminate."), "");
}

// Validate all standard severity logging methods and direct logMsg API
TEST(FastLogTest, test_all_severity_macros)
{
    FastLog logger(LOG_FILE_BASE_NAME + LOG_FILE_EXTENSION, ENABLE_STDOUT);
    ASSERT_NO_THROW(logger.debug("Testing debug method execution"))
        << "debug method should not throw";
    ASSERT_NO_THROW(logger.info("Testing info method execution"))
        << "info method should not throw";
    ASSERT_NO_THROW(logger.warning("Testing warning method execution"))
        << "warning method should not throw";
    ASSERT_NO_THROW(logger.critical("Testing critical method execution"))
        << "critical method should not throw";

    // Also validate named log<Level> aliases
    ASSERT_NO_THROW(logger.logDebug("Testing logDebug alias execution"));
    ASSERT_NO_THROW(logger.logInfo("Testing logInfo alias execution"));
    ASSERT_NO_THROW(logger.logWarning("Testing logWarning alias execution"));
    ASSERT_NO_THROW(logger.logCritical("Testing logCritical alias execution"));

    // Direct invocation via FastLog::logMsg
    ASSERT_NO_THROW(logger.logMsg(Severity::INFO,
                                  "Direct API invocation message",
                                  "custom.cpp",
                                  100))
        << "Direct logMsg method call should not throw";

    logger.flush();
}

// Validate buffering behavior of logger write-to-disk.
TEST(FastLogTest, test_buffer)
{
    FastLog logger(LOG_FILE_BASE_NAME + LOG_FILE_EXTENSION, ENABLE_STDOUT);
    const int stableCount = getStableCount(logger);

    // This should not be enough data to flush the log buffer.
    logger.info("don't flush me");

    const bool success = wait_for_written_log_count(logger, stableCount + 1, 0.1);
    ASSERT_TRUE(!success) << "timed out waiting to flush a single log message.";
}

// Validate flush functionality.
TEST(FastLogTest, test_flush)
{
    FastLog logger(LOG_FILE_BASE_NAME + LOG_FILE_EXTENSION, ENABLE_STDOUT);
    const int stableCount = getStableCount(logger);

    // This should not be enough data to flush the log buffer.
    logger.info("Flush me");

    // force flush
    logger.flush();

    const bool success = wait_for_written_log_count(logger, stableCount + 1);
    ASSERT_TRUE(success) << "timed out waiting to flush a single log message.";
}

// Validate handling of special characters, JSON formatting characters, and large payloads
TEST(FastLogTest, test_special_characters_and_payloads)
{
    FastLog logger(LOG_FILE_BASE_NAME + LOG_FILE_EXTENSION, ENABLE_STDOUT);
    ASSERT_NO_THROW(logger.info("JSON quotes: \"val\", backslashes: \\, slashes: /"))
        << "Quotes and backslashes should log cleanly";
    ASSERT_NO_THROW(logger.info("Formatting characters: \n\t\r\b\f"))
        << "Formatting characters should log cleanly";
    ASSERT_NO_THROW(
        logger.info("Embedded JSON: {\"nested\": {\"key\": \"value\", \"array\": [1, 2, 3]}}"))
        << "Embedded JSON string should log cleanly";
    ASSERT_NO_THROW(logger.info("UTF-8 unicode: \u2705 \U0001F680 \u4F60\u597D\u4E16\u754C"))
        << "UTF-8 Unicode string should log cleanly";

    // Large payload (8 KB)
    std::string largeMessage(8192, 'A');
    ASSERT_NO_THROW(logger.info(largeMessage)) << "Large 8KB payload message should log cleanly";

    // Empty message string
    ASSERT_NO_THROW(logger.info("")) << "Empty log message should log cleanly";

    logger.flush();
}

// Validate concurrent multi-threaded logging safety across multiple worker threads
TEST(FastLogTest, test_concurrent_multithreaded_logging)
{
    FastLog logger(LOG_FILE_BASE_NAME + LOG_FILE_EXTENSION, ENABLE_STDOUT);
    const unsigned int numThreads = std::max(4u, std::thread::hardware_concurrency());
    const int logsPerThread = 1000;
    std::vector<std::thread> threads;
    std::atomic<bool> startFlag{false};
    std::atomic<int> completedThreads{0};

    threads.reserve(numThreads);
    for (unsigned int t = 0; t < numThreads; ++t) {
        threads.emplace_back([t, logsPerThread, &startFlag, &completedThreads, &logger]() {
            while (!startFlag.load()) {
                std::this_thread::yield();
            }
            for (int i = 0; i < logsPerThread; ++i) {
                switch (i % 5) {
                    case 0: logger.debug("Thread " + std::to_string(t) + " debug " + std::to_string(i)); break;
                    case 1: logger.info("Thread " + std::to_string(t) + " info " + std::to_string(i)); break;
                    case 2: logger.warning("Thread " + std::to_string(t) + " warn " + std::to_string(i)); break;
                    case 3: logger.critical("Thread " + std::to_string(t) + " crit " + std::to_string(i)); break;
                }
            }
            completedThreads.fetch_add(1);
        });
    }

    startFlag.store(true);
    for (auto &t : threads) {
        if (t.joinable()) {
            t.join();
        }
    }

    ASSERT_TRUE(completedThreads.load() == static_cast<int>(numThreads))
        << "All worker threads must finish logging successfully without hanging or deadlocking";

    logger.flush();
}

// Validate queue stability under high volume bursts
TEST(FastLogTest, test_high_volume_burst_logging)
{
    FastLog logger(LOG_FILE_BASE_NAME + LOG_FILE_EXTENSION, ENABLE_STDOUT);
    const int totalMessages = 25000;
    const unsigned int numThreads = std::max(2u, std::thread::hardware_concurrency());
    const int messagesPerThread = totalMessages / numThreads;
    std::vector<std::thread> threads;

    threads.reserve(numThreads);
    for (unsigned int t = 0; t < numThreads; ++t) {
        threads.emplace_back([t, messagesPerThread, &logger]() {
            for (int i = 0; i < messagesPerThread; ++i) {
                logger.info("Burst logging thread " + std::to_string(t) + " item " + std::to_string(i));
            }
        });
    }

    for (auto &t : threads) {
        if (t.joinable()) {
            t.join();
        }
    }

    int remainder = totalMessages % numThreads;
    for (int i = 0; i < remainder; ++i) {
        logger.info("Burst logging remainder item " + std::to_string(i));
    }

    logger.flush();
}

// Performance test validating logging throughput and enqueue latency
TEST(FastLogTest, test_performance_throughput)
{
    FastLog logger(LOG_FILE_BASE_NAME + LOG_FILE_EXTENSION, ENABLE_STDOUT);
    const int benchmarkLogs = 20000;
    const unsigned int numThreads = std::max(2u, std::thread::hardware_concurrency());
    const int logsPerThread = benchmarkLogs / static_cast<int>(numThreads);
    const int actualBenchmarkLogs = logsPerThread * static_cast<int>(numThreads);
    std::vector<std::thread> threads;
    std::atomic<unsigned int> readyThreads{0};
    std::atomic<unsigned int> finishedThreads{0};
    std::atomic<bool> startFlag{false};

    threads.reserve(numThreads);
    for (unsigned int t = 0; t < numThreads; ++t) {
        threads.emplace_back([t, logsPerThread, &readyThreads, &finishedThreads, &startFlag, &logger]() {
            // Pre-allocate and format all messages outside the timed region
            std::vector<std::string> msgs;
            msgs.reserve(logsPerThread);
            for (int i = 0; i < logsPerThread; ++i) {
                msgs.push_back("Perf benchmark thread " + std::to_string(t) + " message #"
                               + std::to_string(i));
            }

            readyThreads.fetch_add(1, std::memory_order_release);
            while (!startFlag.load(std::memory_order_acquire)) {
            }

            for (int i = 0; i < logsPerThread; ++i) {
                logger.info(std::move(msgs[i]));
            }

            finishedThreads.fetch_add(1, std::memory_order_release);
        });
    }

    while (readyThreads.load(std::memory_order_acquire) < numThreads) {
        std::this_thread::yield();
    }

    uint64_t startCycles = read_tsc_start();
    startFlag.store(true, std::memory_order_release);

    while (finishedThreads.load(std::memory_order_acquire) < numThreads) {
        std::this_thread::yield();
    }
    uint64_t endCycles = read_tsc_end();

    for (auto &t : threads) {
        if (t.joinable()) {
            t.join();
        }
    }

    uint64_t elapsedCycles = endCycles - startCycles;
    double avgLatencyCycles = static_cast<double>(elapsedCycles)
                              / static_cast<double>(actualBenchmarkLogs);

    std::cout << "\n   -> Enqueued " << actualBenchmarkLogs << " logs in " << elapsedCycles
              << " cycles (" << std::fixed << std::setprecision(2) << avgLatencyCycles
              << " cycles/msg avg latency) ...\n\n";

    // Performance validations:
    // 1. Measured cycle count must be positive and below the 15 billion cycle ceiling
    ASSERT_GT(elapsedCycles, 0ULL) << "Cycle measurement failed: elapsedCycles was 0";
    ASSERT_LT(elapsedCycles, 15000000000ULL)
        << "Performance threshold failed: benchmark took 15 billion cycles or more";
    // 2. Average enqueue latency should be below 1,000,000 cycles/msg
    ASSERT_LT(avgLatencyCycles, 1000000.0)
        << "Latency threshold failed: average latency exceeded 1,000,000 cycles/msg";

    logger.flush();
}

// Performance test validating disk/file write throughput and drain latency using getLogCount()
TEST(FastLogTest, test_file_write_throughput)
{
    FastLog logger(LOG_FILE_BASE_NAME + LOG_FILE_EXTENSION, ENABLE_STDOUT);
    const int startLogCount = getStableCount(logger);

    const int testLogs = 5000;
    const unsigned int numThreads = std::max(2u, std::thread::hardware_concurrency());
    const int logsPerThread = testLogs / static_cast<int>(numThreads);
    const int actualTestLogs = logsPerThread * static_cast<int>(numThreads);
    const int expectedFinalCount = startLogCount + actualTestLogs;

    std::vector<std::thread> threads;
    std::atomic<unsigned int> readyThreads{0};
    std::atomic<unsigned int> finishedThreads{0};
    std::atomic<bool> startFlag{false};

    threads.reserve(numThreads);
    for (unsigned int t = 0; t < numThreads; ++t) {
        threads.emplace_back([t, logsPerThread, &readyThreads, &finishedThreads, &startFlag, &logger]() {
            // Pre-allocate and format all messages outside the timed region
            std::vector<std::string> msgs;
            msgs.reserve(logsPerThread);
            for (int i = 0; i < logsPerThread; ++i) {
                msgs.push_back("File write perf thread " + std::to_string(t) + " msg #"
                               + std::to_string(i));
            }

            readyThreads.fetch_add(1, std::memory_order_release);
            while (!startFlag.load(std::memory_order_acquire)) {
            }

            for (int i = 0; i < logsPerThread; ++i) {
                logger.info(std::move(msgs[i]));
            }

            finishedThreads.fetch_add(1, std::memory_order_release);
        });
    }

    while (readyThreads.load(std::memory_order_acquire) < numThreads) {
        std::this_thread::yield();
    }

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
    uint64_t startCycles = read_tsc_start();
    startFlag.store(true, std::memory_order_release);

    while (finishedThreads.load(std::memory_order_acquire) < numThreads) {
        std::this_thread::yield();
    }

    // flush the logger.
    logger.flush();

    // Tightly poll until background writer thread has formatted and written all messages to the file
    bool completed = true;
    uint64_t pollCount = 0;
    while (static_cast<int>(logger.getLogCount()) < expectedFinalCount) {
        if ((++pollCount & 1023ULL) == 0 && std::chrono::steady_clock::now() > deadline) {
            completed = false;
            break;
        }
        std::this_thread::yield();
    }
    uint64_t endCycles = read_tsc_end();

    for (auto &t : threads) {
        if (t.joinable()) {
            t.join();
        }
    }

    ASSERT_TRUE(completed)
        << "Timed out waiting for FastLog background writer to flush all logs to disk";

    int finalLogCount = logger.getLogCount();
    int actualLogsWritten = finalLogCount - startLogCount;
    ASSERT_TRUE(actualLogsWritten == actualTestLogs)
        << "Log count mismatch: expected " + std::to_string(actualTestLogs)
               + " logs written, but got " + std::to_string(actualLogsWritten);

    uint64_t elapsedCycles = endCycles - startCycles;
    double avgLatencyCycles = static_cast<double>(elapsedCycles)
                              / static_cast<double>(actualLogsWritten);

    std::cout << "\n   -> Wrote " << actualLogsWritten << " logs to file in " << elapsedCycles
              << " cycles (" << std::fixed << std::setprecision(2) << avgLatencyCycles
              << " cycles/log avg write latency) ...\n\n";

    // Performance assertions against baseline:
    ASSERT_GT(elapsedCycles, 0ULL) << "Cycle measurement failed: elapsedCycles was 0";
    // Maximum allowable cycles: 30 billion cycles
    ASSERT_LT(elapsedCycles, 30000000000ULL)
        << "File writing took longer than the 30 billion cycle threshold";
}

std::optional<unsigned int> maxLogNumber(const std::string &baseName)
{
    // Get the curr dir
    std::filesystem::path dir = std::filesystem::current_path();

    std::string pattern = baseName + R"(-(\d+)\.log)";
    std::regex re(pattern);

    long maxNum = -1;

    for (const auto &entry : std::filesystem::directory_iterator(dir)) {
        if (!entry.is_regular_file())
            continue;

        std::string filename = entry.path().filename().string();

        std::smatch match;
        if (std::regex_match(filename, match, re)) {
            long num = std::stol(match[1].str());
            if (num > maxNum)
                maxNum = num;
        }
    }

    return maxNum >= 0 ? std::optional<long>(maxNum) : std::nullopt;
}

// Ensure a new log file is created once the set max size is reached.
TEST(FastLogTest, test_file_rotation)
{
    const unsigned int maxFileSize = (1 << 22); // 4 MB threshold to trigger rotation
    FastLog logger(LOG_FILE_BASE_NAME + LOG_FILE_EXTENSION,
                   ENABLE_STDOUT,
                   DEFAULT_BUFFER_SIZE,
                   DEFAULT_LOG_QUEUE_SIZE,
                   maxFileSize);

    std::optional<unsigned int> maxLogNumBefore = maxLogNumber(LOG_FILE_BASE_NAME);

    ASSERT_TRUE(maxLogNumBefore != std::nullopt);

    // this msg size should be enough to force a file rotation.
    unsigned int msgSize = (1 << 23); // 8 MB message exceeds 4 MB maxFileSize
    logger.info(std::string(msgSize, 'a'));

    // The next log msg should go into a new file.
    logger.info("new file");
    logger.flush();

    // sleep for some time to allow background thread to process.
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    std::optional<unsigned int> maxLogNumAfter = maxLogNumber(LOG_FILE_BASE_NAME);
    ASSERT_TRUE(maxLogNumAfter != std::nullopt);

    ASSERT_TRUE(maxLogNumAfter > maxLogNumBefore);
}

// Ensure blocking behavior takes a minimum amount of time to complete
// in the case of a full queue - only 1 producer thread.
TEST(FastLogTest, test_blocking_single_thread)
{
    // set queue size to 10, which is VERY SMALL.
    unsigned int logQueueSize = 10;
    unsigned int numMessages = 100;

    FastLog logger(LOG_FILE_BASE_NAME + LOG_FILE_EXTENSION,
                   ENABLE_STDOUT,
                   DEFAULT_BUFFER_SIZE,
                   logQueueSize,
                   DEFAULT_LOG_FILE_SIZE,
                   true);

    // Pre-allocate messages outside the timed region to avoid per-call heap allocations
    std::vector<std::string> msgs(numMessages, "test blocking single thread");

    uint64_t startCycles = read_tsc_start();
    for (unsigned int i = 0; i < numMessages; i++) {
        logger.info(std::move(msgs[i]));
    }
    uint64_t endCycles = read_tsc_end();
    uint64_t elapsedCycles = endCycles - startCycles;
    double avgLatencyCycles = static_cast<double>(elapsedCycles) / static_cast<double>(numMessages);

    std::cout << "\n   -> Enqueued " << numMessages << " msgs in " << elapsedCycles << " cycles ("
              << std::fixed << std::setprecision(2) << avgLatencyCycles
              << " cycles/log avg write latency) ...\n\n";

    ASSERT_GE(elapsedCycles, 100ULL);
}

// Ensure blocking behavior takes a minimum amount of time to complete
// in the case of a full queue - multiple producer threads.
TEST(FastLogTest, test_blocking_multi_thread)
{
    // set queue size to 10, which is VERY SMALL.
    unsigned int logQueueSize = 10;
    const unsigned int numThreads = std::max(4u, std::thread::hardware_concurrency());
    const unsigned int messagesPerThread = 25;
    const unsigned int totalMessages = numThreads * messagesPerThread;

    FastLog logger(LOG_FILE_BASE_NAME + LOG_FILE_EXTENSION,
                   ENABLE_STDOUT,
                   DEFAULT_BUFFER_SIZE,
                   logQueueSize,
                   DEFAULT_LOG_FILE_SIZE,
                   true);

    std::vector<std::thread> threads;
    std::atomic<unsigned int> readyThreads{0};
    std::atomic<unsigned int> finishedThreads{0};
    std::atomic<bool> startFlag{false};
    threads.reserve(numThreads);

    for (unsigned int t = 0; t < numThreads; ++t) {
        threads.emplace_back([&readyThreads, &finishedThreads, &startFlag, &logger, messagesPerThread]() {
            // Pre-allocate messages outside the timed region to avoid per-call heap allocations
            std::vector<std::string> msgs(messagesPerThread, "test blocking multi thread");

            readyThreads.fetch_add(1, std::memory_order_release);
            while (!startFlag.load(std::memory_order_acquire)) {
            }
            for (unsigned int i = 0; i < messagesPerThread; ++i) {
                logger.info(std::move(msgs[i]));
            }
            finishedThreads.fetch_add(1, std::memory_order_release);
        });
    }

    while (readyThreads.load(std::memory_order_acquire) < numThreads) {
        std::this_thread::yield();
    }

    uint64_t startCycles = read_tsc_start();
    startFlag.store(true, std::memory_order_release);

    while (finishedThreads.load(std::memory_order_acquire) < numThreads) {
        std::this_thread::yield();
    }
    uint64_t endCycles = read_tsc_end();

    for (auto &t : threads) {
        if (t.joinable()) {
            t.join();
        }
    }

    uint64_t elapsedCycles = endCycles - startCycles;
    double avgLatencyCycles = static_cast<double>(elapsedCycles)
                              / static_cast<double>(totalMessages);

    std::cout << "\n   -> Enqueued " << totalMessages << " msgs across " << numThreads
              << " threads in " << elapsedCycles << " cycles (" << std::fixed
              << std::setprecision(2) << avgLatencyCycles
              << " cycles/log avg write latency) ...\n\n";

    ASSERT_GE(elapsedCycles, 100ULL);
}

// Realistic multi-threaded mixed-size/frequency workload simulation
TEST(FastLogTest, test_realistic_workload)
{
    WorkloadConfig config;
    config.durationMs = 500;
    config.logFile = "realistic_workload_test.log";
    config.logFileMaxSize = (1 << 22); // 4 MB to exercise rotation during test
    config.flushIntervalMs = 100;
    config.blocking = false;
    config.keepLogs = false;
    config.printSummary = true;

    const WorkloadStats stats = run_realistic_workload(config);

    ASSERT_GE(stats.threadsUsed, 4u);
    ASSERT_GT(stats.totalMessagesAttempted, 0ULL);
    ASSERT_GT(stats.totalMessagesFlushed, 0ULL);
    ASSERT_GT(stats.throughputMsgsPerSec, 0.0);
}

