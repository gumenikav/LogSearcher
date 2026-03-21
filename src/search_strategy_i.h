#pragma once

#include <vector>
#include <string>
#include <cstdint>
#include <ostream>
#include <filesystem>

// Forward declaration
class MappedFileScanner;

/**
 * @brief Defines the encoding and formatting rules for searching through mapped files.
 *
 * @details 
 * The `ISearchStrategy` interface encapsulates all logic that depends on the specific 
 * character encoding (e.g., ANSI, UTF-16LE, UTF-8) or data format of the file. 
 * By injecting a specific strategy, the main scanning engine can operate purely on 
 * raw bytes and absolute offsets without knowing the underlying file structure.
 * 
 * @par Typical Usage Context (Scanner Engine Workflow):
 * @code
 * // 1. Validate file and prepare pattern
 * if (!strategy->isValidFile(path)) return;
 * auto targetBytes = strategy->encodePattern(userPattern);
 * 
 * // 2. Setup scanner
 * MappedFileScanner scanner(path);
 * uint64_t endPos = strategy->findLastDataOffset(scanner);
 * scanner.setOffset(endPos);
 * 
 * // 3. Read chunks backward (using aligned sizes)
 * size_t overlap = strategy->alignOffset(targetBytes.size() - 1);
 * auto chunk = scanner.readChunkBackward(65536, overlap);
 * 
 * // 4. If pattern found at `matchIndex` inside chunk:
 * uint64_t absPos = chunk.fileOffset + matchIndex;
 * uint64_t dataStart = strategy->findDataStart(scanner, absPos);
 * uint64_t dataEnd = strategy->findDataEnd(scanner, absPos);
 * 
 * // 5. Read the isolated data and print
 * scanner.setOffset(dataStart);
 * auto recordChunk = scanner.readChunkForward(dataEnd - dataStart, 0);
 * strategy->printData(recordChunk.data, recordChunk.size, std::cout);
 * @endcode
 */
class ISearchStrategy {
public:
    virtual ~ISearchStrategy() = default;

    /**
     * @brief Checks if the file is compatible with this strategy.
     * @param filePath The path to the file being inspected.
     * @return true if the file is structurally valid (e.g., correct extension, valid BOM).
     */
    virtual bool isValidFile(const std::filesystem::path& filePath) const = 0;

    /**
     * @brief Converts a user-provided string pattern into raw target bytes.
     * @param pattern The search string (typically in UTF-8).
     * @return A vector of bytes representing the pattern in the target file's encoding.
     */
    virtual std::vector<uint8_t> encodePattern(const std::string& pattern) const = 0;

    /**
     * @brief Adjusts sizes and offsets to prevent splitting multi-byte characters.
     * @details For ANSI, this usually returns the input as-is. For UTF-16, it rounds 
     * the value up to the nearest even number.
     * @param size The requested size or offset in bytes.
     * @return The aligned size in bytes.
     */
    virtual size_t alignOffset(size_t size) const = 0;

    /**
     * @brief Finds the actual end of valid data in the file.
     * @details Useful for skipping trailing `\0` bytes from pre-allocated files.
     * @param scanner The active file scanner.
     * @return The absolute offset pointing just after the last valid byte of data.
     */
    virtual uint64_t findLastDataOffset(const MappedFileScanner& scanner) const = 0;

    /**
     * @brief Finds the logical start of a data block containing the match.
     * @details For text logs, this typically searches backwards for a newline (`\n`).
     * @param scanner The active file scanner.
     * @param absoluteOffset The absolute file offset where the pattern was found.
     * @return The absolute offset of the beginning of the data block.
     */
    virtual uint64_t findDataStart(const MappedFileScanner& scanner, uint64_t absoluteOffset) const = 0;

    /**
     * @brief Finds the logical end of a data block containing the match.
     * @details For text logs, this typically searches forwards for a newline (`\n`).
     * @param scanner The active file scanner.
     * @param absoluteOffset The absolute file offset where the pattern was found.
     * @return The absolute offset of the end of the data block.
     */
    virtual uint64_t findDataEnd(const MappedFileScanner& scanner, uint64_t absoluteOffset) const = 0;

    /**
     * @brief Converts raw mapped bytes to a printable format and writes them to a stream.
     * @param data Pointer to the raw bytes in memory.
     * @param size The number of bytes to process.
     * @param out The output stream (e.g., std::cout or a file stream).
     */
    virtual void printData(const unsigned char* data, size_t size, std::ostream& out) const = 0;
};
