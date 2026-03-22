#pragma once

#include "search_strategy_i.h"
#include <memory>
#include <vector>
#include <string>
#include <ostream>
#include <filesystem>
#include <functional>

/**
 * @brief Centralized scan tuning parameters.
 *
 * @details
 * - pattern_chunk_size is used for heavy substring scanning workload.
 * - byte_search_chunk_size is used for byte-boundary and tail scans.
 */
struct ScanConfig {
    size_t pattern_chunk_size = 2 * 1024 * 1024;
    size_t byte_search_chunk_size = 32 * 1024 * 1024;
};

/**
 * @brief High-level engine for searching patterns across multiple log files.
 */
class LogScanner {
public:
    using ScannerFactory = std::function<std::unique_ptr<MappedFileScanner>(const std::filesystem::path&)>;
    using ReversePattern = std::vector<uint8_t>;
    using ReverseSearcher = std::boyer_moore_horspool_searcher<ReversePattern::const_iterator>;

    /**
     * @brief Exit codes matching strict CLI requirements.
     */
    enum class Result {
        Found = 0,         ///< Pattern found and printed successfully
        NotFound = -1,     ///< Pattern not found in any valid file
        Error = -2         ///< Abnormal situation (e.g., IO error, mapping failed)
    };

    /**
     * @brief Constructs the scanner with a specific search strategy.
     * @param strategy The strategy that defines file validation, encoding, and formatting.
     * @param scannerFactory Factory function to create MappedFileScanner instances.
     * @param scanConfig Pattern and byte-search chunk configuration.
     */
    explicit LogScanner(std::unique_ptr<ISearchStrategy> strategy,
                        ScannerFactory scannerFactory,
                        const ScanConfig& scanConfig = ScanConfig{});

    /**
     * @brief Backward-compatible constructor for tests that pass only pattern chunk size.
     * @param patternChunkSize Chunk size used for pattern search.
     */
    explicit LogScanner(std::unique_ptr<ISearchStrategy> strategy,
                    ScannerFactory scannerFactory,
                    size_t patternChunkSize);

    /**
     * @brief Scans a list of files for the specified pattern and prints the match.
     * 
     * @param files List of file paths to scan.
     * @param pattern The user-provided search string.
     * @param out The stream where found records or error messages will be printed.
     * @return Result enum matching the required exit codes.
     */
    Result scan(const std::vector<std::filesystem::path>& files, 
                const std::string& pattern, 
                std::ostream& out);

private:
    /**
     * @brief Internal routine to process a single file.
     * @param filePath The file to scan.
     * @param targetBytes The pre-encoded bytes of the pattern to search for.
     * @param out The output stream for results or local file errors.
     * @return Result::Found, Result::NotFound, or Result::Error if an exception occurs.
     */
    Result processSingleFile(const std::filesystem::path& filePath, 
                             const std::vector<uint8_t>& targetBytes,
                             const ReverseSearcher& reverseSearcher,
                             std::ostream& out);

    /**
     * @brief Extracts and prints the full data block around a found match.
     */
    void extractAndPrintRecord(MappedFileScanner& scanner, 
                               uint64_t matchAbsoluteOffset, 
                               std::ostream& out);

    std::unique_ptr<ISearchStrategy> strategy_;
    ScannerFactory scannerFactory_;
    ScanConfig scanConfig_;
};
