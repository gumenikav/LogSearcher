#pragma once

#include "search_strategy_i.h"
#include <memory>
#include <vector>
#include <string>
#include <ostream>
#include <filesystem>
#include <functional>

/**
 * @brief High-level engine for searching patterns across multiple log files.
 */
class LogScanner {
public:
    using ScannerFactory = std::function<std::unique_ptr<MappedFileScanner>(const std::filesystem::path&)>;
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
     * @param chunkSize The maximum size of memory-mapped chunks to process at once.
     */
    explicit LogScanner(std::unique_ptr<ISearchStrategy> strategy,
                        ScannerFactory scannerFactory,
                        size_t chunkSize = 64 * 1024 * 1024);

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
                             std::ostream& out);

    /**
     * @brief Extracts and prints the full data block around a found match.
     */
    void extractAndPrintRecord(MappedFileScanner& scanner, 
                               uint64_t matchAbsoluteOffset, 
                               std::ostream& out);

    std::unique_ptr<ISearchStrategy> strategy_;
    ScannerFactory scannerFactory_;
    size_t chunkSize_;
};
