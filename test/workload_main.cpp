#include "workload.hpp"

#include <cstdlib>
#include <iostream>
#include <string>

namespace {

void print_usage(const char *prog)
{
    std::cout << "Usage: " << prog << " [options]\n"
              << "Options:\n"
              << "  --duration-ms <ms>      Workload duration in milliseconds (default: 5000)\n"
              << "  --threads <n>           Number of producer threads, 0=auto (default: 0)\n"
              << "  --buffer-size <bytes>   Write buffer size in bytes (default: " << DEFAULT_BUFFER_SIZE << ")\n"
              << "  --queue-size <msgs>     Ring buffer capacity in messages (default: " << DEFAULT_LOG_QUEUE_SIZE << ")\n"
              << "  --max-file-size <bytes> Log rotation threshold in bytes (default: " << DEFAULT_LOG_FILE_SIZE << ")\n"
              << "  --flush-interval <ms>   Periodic flush interval in ms, 0=off (default: 250)\n"
              << "  --blocking              Enable blocking mode on full queue\n"
              << "  --stdout                Mirror logs to stdout\n"
              << "  --keep-logs             Keep generated log files after exit\n"
              << "  --output <path>         Base log filename (default: workload_output.log)\n"
              << "  --help                  Show this help message\n";
}

} // namespace

int main(int argc, char **argv)
{
    WorkloadConfig config;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        auto need_val = [&](const std::string &flag) -> const char * {
            if (i + 1 >= argc) {
                std::cerr << "Missing value for " << flag << "\n";
                std::exit(1);
            }
            return argv[++i];
        };

        if (arg == "--help" || arg == "-h") {
            print_usage(argv[0]);
            return 0;
        } else if (arg == "--duration-ms") {
            config.durationMs = static_cast<unsigned int>(std::stoul(need_val(arg)));
        } else if (arg == "--threads") {
            config.numThreads = static_cast<unsigned int>(std::stoul(need_val(arg)));
        } else if (arg == "--buffer-size") {
            config.bufferSize = static_cast<unsigned int>(std::stoul(need_val(arg)));
        } else if (arg == "--queue-size") {
            config.queueSize = static_cast<unsigned int>(std::stoul(need_val(arg)));
        } else if (arg == "--max-file-size") {
            config.logFileMaxSize = static_cast<unsigned int>(std::stoul(need_val(arg)));
        } else if (arg == "--flush-interval") {
            config.flushIntervalMs = static_cast<unsigned int>(std::stoul(need_val(arg)));
        } else if (arg == "--blocking") {
            config.blocking = true;
        } else if (arg == "--stdout") {
            config.stdOut = true;
        } else if (arg == "--keep-logs") {
            config.keepLogs = true;
        } else if (arg == "--output") {
            config.logFile = need_val(arg);
        } else {
            std::cerr << "Unknown option: " << arg << "\n";
            print_usage(argv[0]);
            return 1;
        }
    }

    run_realistic_workload(config);
    return 0;
}
