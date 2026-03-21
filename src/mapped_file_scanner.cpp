#include "mapped_file_scanner.h"
#include <algorithm>
#include <stdexcept>
#include <sstream>

namespace {
    // Helper function to safely convert UTF-16 (wchar_t) to UTF-8 (char)
    // exclusively used for formatting error messages.
    std::string toUtf8String(const wchar_t* wstr) {
        if (!wstr) return "";
        int size_needed = WideCharToMultiByte(CP_UTF8, 0, wstr, -1, nullptr, 0, nullptr, nullptr);
        if (size_needed <= 0) return "";
        
        std::string result(size_needed - 1, '\0'); // -1 to exclude the null terminator from std::string size
        WideCharToMultiByte(CP_UTF8, 0, wstr, -1, &result[0], size_needed, nullptr, nullptr);
        return result;
    }
}

// ============================================================================
// Constructor & Destructor
// ============================================================================

MappedFileScanner::MappedFileScanner(const wchar_t* filePath) {
    if (!filePath) {
        throw std::runtime_error("File path cannot be null");
    }

    // Open file for reading
    fileHandle_ = CreateFileW(
        filePath,
        GENERIC_READ,
        FILE_SHARE_READ,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr
    );

    if (fileHandle_ == INVALID_HANDLE_VALUE) {
        throw std::runtime_error("Failed to open file: " + toUtf8String(filePath));
    }

    // Get file size
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(fileHandle_, &size)) {
        CloseHandle(fileHandle_);
        fileHandle_ = INVALID_HANDLE_VALUE;
        throw std::runtime_error("Failed to get file size");
    }
    fileSize_ = static_cast<uint64_t>(size.QuadPart);

    // Get system allocation granularity
    SYSTEM_INFO sysInfo{};
    GetSystemInfo(&sysInfo);
    allocGranularity_ = sysInfo.dwAllocationGranularity;

    // Special case: empty files can't be mapped, but should not fail
    if (fileSize_ == 0) {
        mappingHandle_ = NULL;
        currentOffset_ = 0;
        return;
    }

    // Create file mapping
    mappingHandle_ = CreateFileMappingW(
        fileHandle_,
        nullptr,
        PAGE_READONLY,
        0,
        0,
        nullptr
    );

    if (!mappingHandle_) {
        CloseHandle(fileHandle_);
        fileHandle_ = INVALID_HANDLE_VALUE;
        throw std::runtime_error("Failed to create file mapping");
    }

    currentOffset_ = 0;
}

MappedFileScanner::~MappedFileScanner() {
    unmapCurrent();
    
    if (mappingHandle_) {
        CloseHandle(mappingHandle_);
        mappingHandle_ = NULL;
    }
    
    if (fileHandle_ && fileHandle_ != INVALID_HANDLE_VALUE) {
        CloseHandle(fileHandle_);
        fileHandle_ = INVALID_HANDLE_VALUE;
    }
}

// ============================================================================
// Public API
// ============================================================================

uint64_t MappedFileScanner::getFileSize() const {
    return fileSize_;
}

void MappedFileScanner::setOffset(uint64_t offset) {
    currentOffset_ = offset;
}

// ============================================================================
// Helper Methods
// ============================================================================

const unsigned char* MappedFileScanner::mapRange(uint64_t offset, size_t size) {
    // Unmap any previous mapping
    unmapCurrent();

    if (offset >= fileSize_ || size == 0) {
        return nullptr;
    }

    // Ensure we don't try to map beyond the file
    if (offset + size > fileSize_) {
        size = static_cast<size_t>(fileSize_ - offset);
    }

    // Calculate aligned start
    uint64_t alignedStart = (offset / allocGranularity_) * allocGranularity_;
    size_t offsetIntoAligned = static_cast<size_t>(offset - alignedStart);
    size_t viewSize = offsetIntoAligned + size;

    // Map the view
    DWORD highOffset = static_cast<DWORD>((alignedStart >> 32) & 0xFFFFFFFF);
    DWORD lowOffset = static_cast<DWORD>(alignedStart & 0xFFFFFFFF);

    mappedViewStart_ = static_cast<const unsigned char*>(
        MapViewOfFile(mappingHandle_, FILE_MAP_READ, highOffset, lowOffset, viewSize)
    );

    if (!mappedViewStart_) {
        return nullptr;
    }

    // Calculate and return the actual data pointer
    currentDataStart_ = mappedViewStart_ + offsetIntoAligned;
    return currentDataStart_;
}

void MappedFileScanner::unmapCurrent() {
    if (mappedViewStart_) {
        UnmapViewOfFile(mappedViewStart_);
        mappedViewStart_ = nullptr;
        currentDataStart_ = nullptr;
    }
}

// ============================================================================
// Chunk Reading
// ============================================================================

MappedFileScanner::Chunk MappedFileScanner::readChunkBackward(size_t chunkSize, size_t overlap) {
    if (currentOffset_ == 0) {
        return {nullptr, 0, 0};
    }

    // Calculate the actual chunk size (can't be larger than currentOffset_)
    uint64_t actualChunkSize = std::min<uint64_t>(chunkSize, currentOffset_);
    uint64_t chunkStartOffset = currentOffset_ - actualChunkSize;

    // Map the chunk
    const unsigned char* dataPtr = mapRange(chunkStartOffset, static_cast<size_t>(actualChunkSize));
    if (!dataPtr) {
        return {nullptr, 0, 0};
    }

    // Prepare the result
    Chunk result{
        dataPtr,
        static_cast<size_t>(actualChunkSize),
        chunkStartOffset
    };

    // Update cursor for next backward read
    uint64_t step = actualChunkSize > overlap ? actualChunkSize - overlap : 0;
    currentOffset_ = currentOffset_ - step;

    return result;
}

MappedFileScanner::Chunk MappedFileScanner::readChunkForward(size_t chunkSize, size_t overlap) {
    if (currentOffset_ >= fileSize_) {
        return {nullptr, 0, 0};
    }

    // Calculate the actual chunk size (can't be larger than remaining file)
    uint64_t actualChunkSize = std::min<uint64_t>(chunkSize, fileSize_ - currentOffset_);

    // Map the chunk
    const unsigned char* dataPtr = mapRange(currentOffset_, static_cast<size_t>(actualChunkSize));
    if (!dataPtr) {
        return {nullptr, 0, 0};
    }

    // Prepare the result
    Chunk result{
        dataPtr,
        static_cast<size_t>(actualChunkSize),
        currentOffset_
    };

    // Update cursor for next forward read
    uint64_t step = actualChunkSize > overlap ? actualChunkSize - overlap : 0;
    currentOffset_ = currentOffset_ + step;

    return result;
}

// ============================================================================
// Search Methods (Zero-Copy, with Temporary Mappings)
// ============================================================================

std::optional<uint64_t> MappedFileScanner::findByteBackward(
    uint64_t startOffset,
    const std::function<bool(unsigned char)>& pred) const {
    
    if (startOffset == 0 || startOffset > fileSize_) {
        return std::nullopt;
    }

    const size_t SEARCH_CHUNK_SIZE = 64 * 1024 * 1024; // 64MB chunks for searching

    // Start from the chunk containing (startOffset - 1)
    uint64_t searchOffset = startOffset;

    while (searchOffset > 0) {
        // Calculate the range to search in this iteration
        uint64_t chunkStartOffset = searchOffset > SEARCH_CHUNK_SIZE 
            ? searchOffset - SEARCH_CHUNK_SIZE 
            : 0;
        uint64_t searchSize = searchOffset - chunkStartOffset;

        // Calculate alignment
        uint64_t alignedStart = (chunkStartOffset / allocGranularity_) * allocGranularity_;
        size_t offsetIntoAligned = static_cast<size_t>(chunkStartOffset - alignedStart);
        size_t viewSize = offsetIntoAligned + static_cast<size_t>(searchSize);

        // Create temporary mapping for this search chunk
        DWORD highOffset = static_cast<DWORD>((alignedStart >> 32) & 0xFFFFFFFF);
        DWORD lowOffset = static_cast<DWORD>(alignedStart & 0xFFFFFFFF);

        const unsigned char* searchView = static_cast<const unsigned char*>(
            MapViewOfFile(mappingHandle_, FILE_MAP_READ, highOffset, lowOffset, viewSize)
        );

        if (!searchView) {
            return std::nullopt;
        }

        const unsigned char* dataStart = searchView + offsetIntoAligned;

        // Scan backwards within this chunk
        for (uint64_t i = searchSize; i > 0; --i) {
            if (pred(dataStart[i - 1])) {
                uint64_t currentFileOffset = chunkStartOffset + i - 1;
                UnmapViewOfFile(searchView);
                return currentFileOffset;
            }
        }

        UnmapViewOfFile(searchView);

        // Move to the previous chunk
        if (chunkStartOffset == 0) {
            break; // Reached the beginning of the file
        }
        searchOffset = chunkStartOffset;
    }

    return std::nullopt;
}

std::optional<uint64_t> MappedFileScanner::findByteForward(
    uint64_t startOffset,
    const std::function<bool(unsigned char)>& pred) const {
    
    if (startOffset >= fileSize_) {
        return std::nullopt;
    }

    const size_t SEARCH_CHUNK_SIZE = 64 * 1024 * 1024; // 64MB chunks for searching

    uint64_t searchOffset = startOffset;

    while (searchOffset < fileSize_) {
        // Calculate the range to search in this iteration
        uint64_t chunkEndOffset = std::min<uint64_t>(searchOffset + SEARCH_CHUNK_SIZE, fileSize_);
        uint64_t searchSize = chunkEndOffset - searchOffset;

        // Calculate alignment
        uint64_t alignedStart = (searchOffset / allocGranularity_) * allocGranularity_;
        size_t offsetIntoAligned = static_cast<size_t>(searchOffset - alignedStart);
        size_t viewSize = offsetIntoAligned + static_cast<size_t>(searchSize);

        // Create temporary mapping for this search chunk
        DWORD highOffset = static_cast<DWORD>((alignedStart >> 32) & 0xFFFFFFFF);
        DWORD lowOffset = static_cast<DWORD>(alignedStart & 0xFFFFFFFF);

        const unsigned char* searchView = static_cast<const unsigned char*>(
            MapViewOfFile(mappingHandle_, FILE_MAP_READ, highOffset, lowOffset, viewSize)
        );

        if (!searchView) {
            return std::nullopt;
        }

        const unsigned char* dataStart = searchView + offsetIntoAligned;

        // Scan forwards within this chunk
        for (uint64_t i = 0; i < searchSize; ++i) {
            if (pred(dataStart[i])) {
                uint64_t currentFileOffset = searchOffset + i;
                UnmapViewOfFile(searchView);
                return currentFileOffset;
            }
        }

        UnmapViewOfFile(searchView);

        // Move to the next chunk
        searchOffset = chunkEndOffset;
    }

    return std::nullopt;
}
