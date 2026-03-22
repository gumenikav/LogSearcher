#pragma once

#include "search_strategy_i.h"

#include <cstddef>

struct ScanConfig;

/**
 * @brief ANSI/byte-oriented implementation of ISearchStrategy.
 *
 * @details
 * This strategy treats file data as raw single-byte characters:
 * - pattern encoding is a direct byte copy from std::string;
 * - offset alignment is identity (1 char = 1 byte);
 * - UTF-16 BOM files are rejected by validation;
 * - record boundaries are line-based and searched by newline delimiters.
 */
class SearchStrategyAnsi : public ISearchStrategy {
public:
    /**
     * @brief Constructs ANSI strategy with a configured scanning chunk size.
     */
    explicit SearchStrategyAnsi(const ScanConfig& scanConfig);

    /**
     * @brief Backward-compatible constructor for tests using one chunk size.
     */
    explicit SearchStrategyAnsi(size_t chunkSize);

    /**
     * @brief Checks file compatibility for ANSI processing.
     * @return false for known UTF-16/UTF-32 BOM files, true otherwise (including empty files).
     */
    bool isValidFile(const std::filesystem::path& filePath) const override;

    /**
     * @brief Encodes the search pattern as raw bytes.
     */
    std::vector<uint8_t> encodePattern(const std::string& pattern) const override;

    /**
     * @brief ANSI alignment is a no-op.
     */
    size_t alignOffset(size_t size) const override;

    /**
     * @brief Returns the offset after the last non-zero byte in the file.
     */
    uint64_t findLastDataOffset(MappedFileScanner& scanner) const override;

    /**
     * @brief Finds the beginning of the record containing absoluteOffset.
     * @details Searches backward for LF and returns the position after it.
     */
    uint64_t findDataStart(MappedFileScanner& scanner, uint64_t absoluteOffset) const override;

    /**
     * @brief Finds the end of the record containing absoluteOffset.
     * @details Searches forward for LF, with CRLF treated as a single line break.
     */
    uint64_t findDataEnd(MappedFileScanner& scanner, uint64_t absoluteOffset) const override;

    /**
     * @brief Writes raw bytes to output unchanged.
     */
    void printData(const unsigned char* data, size_t size, std::ostream& out) const override;

private:
    size_t patternChunkSize_;
    size_t byteSearchChunkSize_;
};

