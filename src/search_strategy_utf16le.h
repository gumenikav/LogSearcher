#pragma once

#include "search_strategy_i.h"

#include <cstddef>

struct ScanConfig;

/**
 * @brief UTF-16LE-oriented implementation of ISearchStrategy.
 *
 * @details
 * This strategy assumes UTF-16LE record layout and applies UTF-16-safe rules:
 * - search pattern is encoded as byte + 0x00 pairs;
 * - offsets are aligned to 2-byte code units;
 * - UTF-16LE BOM is accepted, BOM-less UTF-16LE is heuristically detected;
 * - line boundaries are detected using UTF-16LE newline sequences.
 */
class SearchStrategyUtf16Le : public ISearchStrategy {
public:
    /**
     * @brief Constructs UTF-16LE strategy with configured scanning chunk size.
     */
    explicit SearchStrategyUtf16Le(const ScanConfig& scanConfig);

    /**
     * @brief Backward-compatible constructor for tests using one chunk size.
     */
    explicit SearchStrategyUtf16Le(size_t chunkSize);

    /**
     * @brief Encodes a byte string pattern into UTF-16LE byte pairs.
     */
    std::vector<uint8_t> encodePattern(const std::string& pattern) const override;

    /**
     * @brief Checks whether file content is compatible with UTF-16LE processing.
     * @return true for UTF-16LE BOM or BOM-less UTF-16LE-like data with even size.
     */
    bool isValidFile(const std::filesystem::path& filePath) const override;

    /**
     * @brief Returns logical end of meaningful UTF-16LE data.
     * @details Strips trailing UTF-16 zero code units (0x00 0x00 pairs).
     */
    uint64_t findLastDataOffset(MappedFileScanner& scanner) const override;

    /**
     * @brief Finds beginning of the UTF-16LE line containing absoluteOffset.
     */
    uint64_t findDataStart(MappedFileScanner& scanner, uint64_t absoluteOffset) const override;

    /**
     * @brief Finds end of the UTF-16LE line containing absoluteOffset.
     */
    uint64_t findDataEnd(MappedFileScanner& scanner, uint64_t absoluteOffset) const override;

    /**
     * @brief Aligns size down to UTF-16LE code-unit boundary.
     */
    size_t alignOffset(size_t size) const override;

    /**
     * @brief Writes raw UTF-16LE bytes to output unchanged.
     */
    void printData(const unsigned char* data, size_t size, std::ostream& out) const override;

private:
    constexpr static size_t kUtf16CharBytes = 2;
    size_t patternChunkSize_;
    size_t byteSearchChunkSize_;
};
