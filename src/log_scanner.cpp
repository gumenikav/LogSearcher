#include "log_scanner.h"

#include "mapped_file_scanner.h"

#include <algorithm>
#include <functional>
#include <iterator>
#include <stdexcept>
#include <utility>

LogScanner::LogScanner(std::unique_ptr<ISearchStrategy> strategy,
                                             ScannerFactory scannerFactory,
                                             const ScanConfig& scanConfig)
        : strategy_(std::move(strategy)),
            scannerFactory_(std::move(scannerFactory)),
            scanConfig_(scanConfig) {}

LogScanner::LogScanner(std::unique_ptr<ISearchStrategy> strategy,
                                             ScannerFactory scannerFactory,
                                             size_t patternChunkSize)
        : strategy_(std::move(strategy)),
            scannerFactory_(std::move(scannerFactory)),
            scanConfig_({patternChunkSize, ScanConfig{}.byte_search_chunk_size}) {}

LogScanner::Result LogScanner::scan(const std::vector<std::filesystem::path>& files,
                                    const std::string& pattern,
                                    std::ostream& out) {
    try {
        const std::vector<uint8_t> targetBytes = strategy_->encodePattern(pattern);
        if (targetBytes.empty()) {
            out << "Error: encoded pattern is empty\n";
            return Result::Error;
        }

        const ReversePattern reversedPattern(targetBytes.rbegin(), targetBytes.rend());
        const ReverseSearcher reverseSearcher(reversedPattern.begin(), reversedPattern.end());

        // Distinguish between:
        // 1. No log files found at all (empty directory) → NotFound (-1)
        // 2. Log files found but all have incompatible encoding → Error (-2)
        const bool hasAnyFiles = !files.empty();
        bool compatibleFileProcessed = false;  // Track if any file matched the encoding

        for (const auto& file : files) {
            // Skip files with incompatible encoding (wrong BOM, heuristic mismatch, etc.)
            // This is NOT an error — just skip and continue to next file.
            const bool isValid = strategy_->isValidFile(file);

            if (!isValid) {
                out << file.filename().string() << ": encoding mismatch, skipping\n";
                continue;
            }

            compatibleFileProcessed = true;  // At least one file matched our encoding

            const Result fileResult = processSingleFile(
                file,
                targetBytes,
                reverseSearcher,
                out);
            if (fileResult == Result::Found) {
                return Result::Found;
            }
            if (fileResult == Result::Error) {
                return Result::Error;
            }
        }

        // Logic:
        // - No log files found at all → NotFound (-1)
        // - Log files found but all have incompatible encoding → Error (-2)
        // - Log files found with compatible encoding but no match → NotFound (-1)
        if (hasAnyFiles && !compatibleFileProcessed) {
            out << "Error: no files found with compatible encoding\n";
            return Result::Error;
        }

        return Result::NotFound;
    } catch (const std::exception& e) {
        out << "Error: " << e.what() << "\n";
        return Result::Error;
    } catch (...) {
        out << "Error: unknown exception\n";
        return Result::Error;
    }
}

LogScanner::Result LogScanner::processSingleFile(const std::filesystem::path& filePath,
                                                 const std::vector<uint8_t>& targetBytes,
                                                 const ReverseSearcher& reverseSearcher,
                                                 std::ostream& out) {
    auto scanner = scannerFactory_(filePath);

    const uint64_t lastDataOffset = strategy_->findLastDataOffset(*scanner);
    scanner->setOffset(lastDataOffset);

    size_t overlap = 0;
    if (!targetBytes.empty()) {
        overlap = strategy_->alignOffset(targetBytes.size() - 1);
    }

    while (true) {
        auto chunk = scanner->readChunkBackward(scanConfig_.pattern_chunk_size, overlap);
        if (chunk.size == 0) {
            break;
        }

        const auto* chunkBegin = chunk.data;
        const auto* chunkEnd = chunk.data + chunk.size;
        const auto reverseBegin = std::make_reverse_iterator(chunkEnd);
        const auto reverseEnd = std::make_reverse_iterator(chunkBegin);

        // Use BMH on reversed data to get the last match in the original chunk.
        const auto reverseMatch = std::search(reverseBegin, reverseEnd, reverseSearcher);

        if (reverseMatch != reverseEnd) {
            const auto* it = reverseMatch.base() - static_cast<std::ptrdiff_t>(targetBytes.size());
            const uint64_t matchAbsoluteOffset =
                chunk.fileOffset + static_cast<uint64_t>(std::distance(chunkBegin, it));
            extractAndPrintRecord(*scanner, matchAbsoluteOffset, out);
            return Result::Found;
        }
    }

    return Result::NotFound;
}

void LogScanner::extractAndPrintRecord(MappedFileScanner& scanner,
                                       uint64_t matchAbsoluteOffset,
                                       std::ostream& out) {
    const uint64_t startPos = strategy_->findDataStart(scanner, matchAbsoluteOffset);
    const uint64_t endPos = strategy_->findDataEnd(scanner, matchAbsoluteOffset);

    if (endPos <= startPos) {
        return;
    }
    
    constexpr size_t kOutputChunkSize = 64 * 1024;
    const size_t outputChunkSize = std::max<size_t>(strategy_->alignOffset(kOutputChunkSize), 1);
    uint64_t remainingBytes = endPos - startPos;

    scanner.setOffset(startPos);
    while (remainingBytes > 0) {
        const size_t nextChunkSize = static_cast<size_t>(std::min<uint64_t>(remainingBytes, outputChunkSize));
        const auto chunk = scanner.readChunkForward(nextChunkSize, 0);
        if (chunk.size == 0) {
            throw std::runtime_error("Failed to read matched record");
        }

        strategy_->printData(chunk.data, chunk.size, out);
        remainingBytes -= chunk.size;
    }
}
