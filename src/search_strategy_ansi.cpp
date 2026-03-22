#include "search_strategy_ansi.h"

#include "mapped_file_scanner.h"
#include "log_scanner.h"
#include "search_strategy_helpers.h"

#include <algorithm>
#include <array>
#include <fstream>

SearchStrategyAnsi::SearchStrategyAnsi(const ScanConfig& scanConfig)
        : patternChunkSize_(scanConfig.pattern_chunk_size),
            byteSearchChunkSize_(scanConfig.byte_search_chunk_size) {}

SearchStrategyAnsi::SearchStrategyAnsi(size_t chunkSize)
        : patternChunkSize_(chunkSize),
            byteSearchChunkSize_(chunkSize) {}

// ============================================================================
// Pattern / Alignment
// ============================================================================

std::vector<uint8_t> SearchStrategyAnsi::encodePattern(const std::string& pattern) const {
    return std::vector<uint8_t>(pattern.begin(), pattern.end());
}

size_t SearchStrategyAnsi::alignOffset(size_t size) const {
    return size;
}

// ============================================================================
// File Validation
// ============================================================================

bool SearchStrategyAnsi::isValidFile(const std::filesystem::path& filePath) const {
    std::ifstream file(filePath, std::ios::binary);
    if (!file.is_open()) {
        return false;
    }

    std::array<unsigned char, 4> bomBuffer = {0, 0, 0, 0};
    file.read(reinterpret_cast<char*>(bomBuffer.data()), static_cast<std::streamsize>(bomBuffer.size()));
    const std::streamsize bytesRead = file.gcount();

    if (bytesRead < 2) {
        return true;
    }

    if (detectBom(bomBuffer.data(), bytesRead) != KnownBom::None) {
        return false;
    }

    return true;
}

// ============================================================================
// Data Boundary Search
// ============================================================================

uint64_t SearchStrategyAnsi::findLastDataOffset(MappedFileScanner& scanner) const {
    scanner.setOffset(scanner.getFileSize());

    while (true) {
        const auto chunk = scanner.readChunkBackward(byteSearchChunkSize_, 0);
        if (chunk.size == 0) {
            break;
        }

        for (size_t i = chunk.size; i > 0; --i) {
            if (chunk.data[i - 1] != 0) {
                return chunk.fileOffset + static_cast<uint64_t>(i);
            }
        }
    }

    return 0;
}

uint64_t SearchStrategyAnsi::findDataStart(MappedFileScanner& scanner, uint64_t absoluteOffset) const {
    scanner.setOffset(absoluteOffset);

    while (true) {
        const auto chunk = scanner.readChunkBackward(byteSearchChunkSize_, 0);
        if (chunk.size == 0) {
            break;
        }

        for (size_t i = chunk.size; i > 0; --i) {
            if (chunk.data[i - 1] == static_cast<unsigned char>('\n')) {
                return chunk.fileOffset + static_cast<uint64_t>(i);
            }
        }
    }

    return 0;
}

uint64_t SearchStrategyAnsi::findDataEnd(MappedFileScanner& scanner, uint64_t absoluteOffset) const {
    scanner.setOffset(absoluteOffset);

    while (true) {
        const auto chunk = scanner.readChunkForward(byteSearchChunkSize_, 1);
        if (chunk.size == 0) {
            break;
        }

        for (size_t i = 0; i < chunk.size; ++i) {
            if (chunk.data[i] == static_cast<unsigned char>('\r')) {
                if (i + 1 < chunk.size && chunk.data[i + 1] == static_cast<unsigned char>('\n')) {
                    return chunk.fileOffset + static_cast<uint64_t>(i);
                }
            }

            if (chunk.data[i] == static_cast<unsigned char>('\n')) {
                return chunk.fileOffset + static_cast<uint64_t>(i);
            }
        }
    }

    return scanner.getFileSize();
}

// ============================================================================
// Output
// ============================================================================

void SearchStrategyAnsi::printData(const unsigned char* data, size_t size, std::ostream& out) const {
    out.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(size));
}

