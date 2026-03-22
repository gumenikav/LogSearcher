#include "search_strategy_utf16le.h"

#include "mapped_file_scanner.h"
#include "log_scanner.h"
#include "search_strategy_helpers.h"

#include <array>
#include <fstream>

namespace {

/**
 * @brief Heuristic check for BOM-less UTF-16LE text.
 * @details
 * Samples up to 512 bytes and expects zero-byte dominance in odd positions,
 * which is typical for ASCII-range UTF-16LE content.
 */
bool looksLikeUtf16LeWithoutBom(std::ifstream& file) {
    std::array<unsigned char, 512> sample = {};
    file.clear();
    file.seekg(0, std::ios::beg);
    file.read(reinterpret_cast<char*>(sample.data()), static_cast<std::streamsize>(sample.size()));
    const std::streamsize sampleSize = file.gcount();

    if (sampleSize < 2) {
        return true;
    }

    const size_t pairCount = static_cast<size_t>(sampleSize / 2);
    size_t oddByteZeros = 0;
    size_t evenByteZeros = 0;

    for (size_t i = 0; i < pairCount; ++i) {
        if (sample[i * 2] == 0x00) {
            ++evenByteZeros;
        }
        if (sample[i * 2 + 1] == 0x00) {
            ++oddByteZeros;
        }
    }

    // For BOM-less UTF-16LE text, high bytes (odd positions) are usually zero much more often.
    return oddByteZeros > evenByteZeros && oddByteZeros * 2 >= pairCount;
}

uint64_t firstRecordOffset(MappedFileScanner& scanner) {
    scanner.setOffset(0);
    const auto head = scanner.readChunkForward(4, 0);

    if (head.size >= 2 && detectBom(head.data, static_cast<std::streamsize>(head.size)) == KnownBom::Utf16Le) {
        return 2;
    }

    return 0;
}

} // namespace

SearchStrategyUtf16Le::SearchStrategyUtf16Le(const ScanConfig& scanConfig)
        : patternChunkSize_(scanConfig.pattern_chunk_size),
            byteSearchChunkSize_(scanConfig.byte_search_chunk_size) {}

SearchStrategyUtf16Le::SearchStrategyUtf16Le(size_t chunkSize)
        : patternChunkSize_(chunkSize),
            byteSearchChunkSize_(chunkSize) {}

// ============================================================================
// Pattern / Alignment
// ============================================================================

std::vector<uint8_t> SearchStrategyUtf16Le::encodePattern(const std::string& pattern) const {
    std::vector<uint8_t> result;
    result.reserve(pattern.size() * kUtf16CharBytes);

    for (unsigned char byte : pattern) {
        result.push_back(byte);
        result.push_back(0x00);
    }

    return result;
}

bool SearchStrategyUtf16Le::isValidFile(const std::filesystem::path& filePath) const {
    std::ifstream file(filePath, std::ios::binary);
    if (!file.is_open()) {
        return false;
    }

    std::array<unsigned char, 4> bomBuffer = {0, 0, 0, 0};
    file.read(reinterpret_cast<char*>(bomBuffer.data()), static_cast<std::streamsize>(bomBuffer.size()));
    const std::streamsize bytesRead = file.gcount();

    const uint64_t fileSize = static_cast<uint64_t>(std::filesystem::file_size(filePath));
    if ((fileSize % kUtf16CharBytes) != 0) {
        // Accept odd file size only for an allowed dangling 0x00 tail byte.
        // This covers truncated/partial UTF-16 zero tails where byte-pair parity is broken.
        file.clear();
        file.seekg(static_cast<std::streamoff>(fileSize - 1), std::ios::beg);
        char lastByte = 0;
        file.read(&lastByte, 1);
        if (file.gcount() != 1 || static_cast<unsigned char>(lastByte) != 0x00) {
            return false;
        }
    }

    const KnownBom bom = detectBom(bomBuffer.data(), bytesRead);
    if (bom == KnownBom::Utf16Le) {
        return true;
    }

    if (bom != KnownBom::None) {
        return false;
    }

    return looksLikeUtf16LeWithoutBom(file);
}

size_t SearchStrategyUtf16Le::alignOffset(size_t size) const {
    return size - (size % kUtf16CharBytes);
}

// ============================================================================
// Data Boundary Search
// ============================================================================

uint64_t SearchStrategyUtf16Le::findLastDataOffset(MappedFileScanner& scanner) const {
    scanner.setOffset(scanner.getFileSize());

    while (true) {
        const auto chunk = scanner.readChunkBackward(byteSearchChunkSize_, 0);
        if (chunk.size == 0) {
            break;
        }

        size_t i = chunk.size - (chunk.size % kUtf16CharBytes);

        while (i >= 2) {
            const size_t lowIndex = i - 2;
            const size_t highIndex = i - 1;
            if (chunk.data[lowIndex] != 0x00 || chunk.data[highIndex] != 0x00) {
                return chunk.fileOffset + static_cast<uint64_t>(i);
            }
            i -= 2;
        }
    }

    return 0;
}

uint64_t SearchStrategyUtf16Le::findDataStart(MappedFileScanner& scanner, uint64_t absoluteOffset) const {
    scanner.setOffset(absoluteOffset);

    while (true) {
        const auto chunk = scanner.readChunkBackward(byteSearchChunkSize_, 0);
        if (chunk.size == 0) {
            break;
        }

        for (size_t i = chunk.size; i >= 2; --i) {
            const size_t index = i - 2;
            if (chunk.data[index] == static_cast<unsigned char>('\n') && chunk.data[index + 1] == 0x00) {
                return chunk.fileOffset + static_cast<uint64_t>(index + 2);
            }
            if (i == 2) {
                break;
            }
        }
    }

    return firstRecordOffset(scanner);
}

uint64_t SearchStrategyUtf16Le::findDataEnd(MappedFileScanner& scanner, uint64_t absoluteOffset) const {
    scanner.setOffset(absoluteOffset);

    while (true) {
        const auto chunk = scanner.readChunkForward(byteSearchChunkSize_, 1);
        if (chunk.size == 0) {
            break;
        }

        for (size_t i = 0; i + 1 < chunk.size; ++i) {
            if (chunk.data[i] == static_cast<unsigned char>('\r') && chunk.data[i + 1] == 0x00) {
                if (i + 3 < chunk.size &&
                    chunk.data[i + 2] == static_cast<unsigned char>('\n') &&
                    chunk.data[i + 3] == 0x00) {
                    return chunk.fileOffset + static_cast<uint64_t>(i);
                }
            }

            if (chunk.data[i] == static_cast<unsigned char>('\n') && chunk.data[i + 1] == 0x00) {
                return chunk.fileOffset + static_cast<uint64_t>(i);
            }
        }
    }

    return findLastDataOffset(scanner);
}

// ============================================================================
// Output
// ============================================================================

void SearchStrategyUtf16Le::printData(const unsigned char* data, size_t size, std::ostream& out) const {
    out.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(size));
}
