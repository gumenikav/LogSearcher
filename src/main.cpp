#include "log_scanner.h"
#include "search_strategy_ansi.h"
#include "search_strategy_utf16le.h"
#include "mapped_file_scanner.h"
#include "log_files_provider.h"

#include <getopt.h>
#include <iostream>
#include <memory>
#include <exception>
#include <eh.h>
#include <windows.h>
#include <io.h>
#include <fcntl.h>

#include <stdexcept>
#include <string>
#include <vector>
#include <limits>
#include <cmath>

/**
 * @file main.cpp
 * @brief CLI entry point for the logsearch utility.
 *
 * @details
 * This file wires together:
 * - command-line argument parsing (`--dir`, `--encoding`, `--pattern`),
 * - SEH-to-C++ exception translation for Windows,
 * - strategy selection (ANSI or UTF-16LE),
 * - scanner execution and process exit code mapping.
 */

/**
 * @brief C++ wrapper exception for translated Windows SEH faults.
 */
class SEHException : public std::runtime_error {
public:
    /**
     * @brief Constructs an exception message from the SEH error code.
     * @param code Native SEH exception code.
     */
    explicit SEHException(unsigned int code)
        : std::runtime_error("SEH Exception: 0x" + std::to_string(code)) {}
};

/**
 * @brief Translates SEH exceptions into C++ exceptions.
 * @param u SEH exception code.
 * @param Unused SEH context pointer.
 * @throws SEHException Always throws a translated exception.
 */
void se_trans_func(unsigned int u, EXCEPTION_POINTERS*) {
    throw SEHException(u);
}

/**
 * @brief Parsed command-line values for the utility.
 */
struct ParsedArgs {
    std::string dir = "./logs";
    std::string encoding;
    std::string pattern = "Startup: MetaTrader 4 Server 4.00";
    ScanConfig scanConfig{};
};

/**
 * @brief Parses a chunk-size CLI argument expressed in megabytes.
 * @param value Raw option value from getopt.
 * @param optionName Human-readable option name for diagnostics.
 * @return Chunk size converted to bytes.
 * @throws std::runtime_error if the value is missing, non-numeric, non-positive, or too large.
 */
size_t parseChunkSizeMb(const char* value, const char* optionName) {
    if (value == nullptr) {
        throw std::runtime_error(std::string("Missing value for ") + optionName);
    }

    std::string text(value);
    size_t parsedChars = 0;
    double mb = 0.0;
    try {
        mb = std::stod(text, &parsedChars);
    } catch (...) {
        throw std::runtime_error(std::string("Invalid value for ") + optionName + ": expected positive MB");
    }

    if (parsedChars != text.size() || !std::isfinite(mb) || mb <= 0.0) {
        throw std::runtime_error(std::string("Invalid value for ") + optionName + ": expected positive MB");
    }

    constexpr double kBytesPerMb = 1024.0 * 1024.0;
    const double bytes = mb * kBytesPerMb;
    if (bytes > static_cast<double>((std::numeric_limits<size_t>::max)())) {
        throw std::runtime_error(std::string("Value too large for ") + optionName);
    }

    const size_t chunkBytes = static_cast<size_t>(std::llround(bytes));
    if (chunkBytes == 0) {
        throw std::runtime_error(std::string("Invalid value for ") + optionName + ": expected positive MB");
    }

    return chunkBytes;
}

/**
 * @brief Parses and validates command-line options.
 * @param argc Argument count.
 * @param argv Argument values.
 * @return ParsedArgs with defaults applied for omitted optional values.
 * @throws std::runtime_error on invalid format or unsupported positional arguments.
 */
ParsedArgs parseCommandLine(int argc, char* argv[]) {
    ParsedArgs args;

    static option longOptions[] = {
        {"dir", required_argument, nullptr, 'd'},
        {"encoding", required_argument, nullptr, 'e'},
        {"pattern", required_argument, nullptr, 'p'},
        {"pattern-chunk-size", required_argument, nullptr, 'c'},
        {"byte-chunk-size", required_argument, nullptr, 'b'},
        {nullptr, 0, nullptr, 0}
    };

    opterr = 0;
    int optionIndex = 0;
    while (true) {
        const int c = getopt_long(argc, argv, "", longOptions, &optionIndex);
        if (c == -1) {
            break;
        }

        switch (c) {
        case 'd':
            args.dir = optarg != nullptr ? optarg : "";
            break;
        case 'e':
            args.encoding = optarg != nullptr ? optarg : "";
            break;
        case 'p':
            args.pattern = optarg != nullptr ? optarg : "";
            break;
        case 'c':
            args.scanConfig.pattern_chunk_size = parseChunkSizeMb(optarg, "--pattern-chunk-size");
            break;
        case 'b':
            args.scanConfig.byte_search_chunk_size = parseChunkSizeMb(optarg, "--byte-chunk-size");
            break;
        default:
            throw std::runtime_error("Invalid command line arguments");
        }
    }

    if (optind < argc) {
        throw std::runtime_error("Unexpected positional arguments");
    }

    if (args.encoding.empty()) {
        throw std::runtime_error("Missing required argument: --encoding");
    }

    return args;
}

/**
 * @brief Executes log search from command line parameters.
 *
 * @param argc Argument count.
 * @param argv Argument values.
 * @return `0` when a record is found, `-1` when not found, `-2` on errors.
 *
 * @details
 * Supported long options:
 * - `--dir DIR` path to logs directory (default: `./logs`),
 * - `--encoding ENC` `ansi` or `utf16` (required),
 * - `--pattern PATTERN` search text (default: `Startup: MetaTrader 4 Server 4.00`),
 * - `--pattern-chunk-size MB` substring search window in MB (default: 2),
 * - `--byte-chunk-size MB` byte boundary search window in MB (default: 32).
 *
 * Errors are printed to `stdout` by requirement.
 */
int main(int argc, char* argv[]) {
    // NOTE: This requires MSVC /EHa (configured in CMake) so SEH exceptions
    // can be translated into C++ exceptions via _set_se_translator.
    // Enable SEH to C++ exception translation before any operational logic.
    _set_se_translator(se_trans_func);

    try {
        const ParsedArgs args = parseCommandLine(argc, argv);

        if (!std::filesystem::exists(args.dir)) {
            std::cout << "Log directory does not exist: " << args.dir << std::endl;
            return -2;
        }

        if (!std::filesystem::is_directory(args.dir)) {
            std::cout << "Path is not a directory: " << args.dir << std::endl;
            return -2;
        }

        // Discover candidate log files in descending date order.
        const std::vector<std::filesystem::path> files = LogFileProvider(args.dir).getFiles();

        std::unique_ptr<ISearchStrategy> strategy;
        if (args.encoding == "ansi") {
            strategy = std::make_unique<SearchStrategyAnsi>(args.scanConfig);
        } else if (args.encoding == "utf16") {
            strategy = std::make_unique<SearchStrategyUtf16Le>(args.scanConfig);
        } else {
            std::cout << "Invalid encoding, only 'ansi' or 'utf16' are supported" << std::endl;
            return -2;
        }

        // Factory used by scanner to create mapped file readers.
        LogScanner::ScannerFactory scannerFactory = [](const std::filesystem::path& path) {
            return std::make_unique<MappedFileScanner>(path);
        };

        // Keep stdout byte-exact to avoid CRLF re-translation in captured output.
        _setmode(_fileno(stdout), _O_BINARY);

        // Perform search and map internal result to required process exit codes.
        LogScanner scanner(std::move(strategy), scannerFactory, args.scanConfig);
        const LogScanner::Result result = scanner.scan(files, args.pattern, std::cout);

        if (result == LogScanner::Result::Found) {
            return 0;
        }

        if (result == LogScanner::Result::NotFound) {
            return -1;
        }

        return -2;
    } catch (const std::exception& e) {
        std::cout << e.what() << std::endl;
        return -2;
    } catch (...) {
        std::cout << "Unknown exception" << std::endl;
        return -2;
    }
}
