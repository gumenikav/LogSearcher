#pragma once

#include <filesystem>
#include <vector>
#include <string_view>
#include <optional>
#include <chrono>


/**
 * @brief Log file provider. Scans a directory for files in YYYYMMDD.log format,
 * filters by strict filename pattern, and returns them sorted in descending date order.
 *
 * Lazy loading: Directory contents are read only when getFiles() is called.
 * Supports Windows case-insensitive extensions (.log, .Log, .LOG).
 *
 * Error handling behavior (directory does not exist, no access):
 * returns empty vector without exceptions (graceful degradation).
 */
class LogFileProvider {
public:
    /**
     * @brief Creates a provider for the specified directory.
     * @param logsDir Path to the logs directory (copied for thread-safety).
     * Constructor is O(1), no I/O performed.
     */
    explicit LogFileProvider(std::filesystem::path logsDir);
    
    /**
     * @return List of paths to YYYYMMDD.log files, strictly sorted by descending date.
     * Order: newest logs (20260320.log) first.
     *
     * Error handling:
     * - Directory does not exist → empty vector
     * - No access rights → empty vector
     * - directory_iterator throws filesystem_error → catch and return empty vector
     *
     * Algorithm:
     * 1. directory_iterator over logsDir_
     * 2. Filter via isValidLogName()
     * 3. Sort by parseLogDate() DESC
     */
    std::vector<std::filesystem::path> getFiles() const;

private:
    const std::filesystem::path logsDir_;  // Immutable copy of the path
    
    /**
     * @brief Checks that the filename exactly matches YYYYMMDD.log.
     * @param filename The filename without the path (string_view for zero-copy).
     * @return true if filename is exactly 8 digits + ".log" (case-insensitive).
     */
    bool isValidLogName(std::string_view filename) const;
    
     /**
     * @brief Parses YYYYMMDD date from the filename for sorting.
     * @param filename The filename (string_view).
     * @return YYYYMMDD as integer (e.g. 20260320) or std::nullopt on error.
     * 
     * NOTE: does not validate real calendar correctness (e.g. 20260230.log passes).
     * Only syntax is checked (8 digits), not month/day semantics.
     * Rationale: O(1) performance and permissive handling of external log sources.
     * Semantic validation is the responsibility of SearchStrategy.
     */
    std::optional<int> parseLogDate(std::string_view filename) const;
};
