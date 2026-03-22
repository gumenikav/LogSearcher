#include <windows.h>
#include <cstdint>
#include <cstddef>
#include <optional>
#include <filesystem>
#include <functional>
#include <string>

/**
 * @brief A high-performance, zero-copy file scanner for Windows using memory mapping.
 *
 * @warning SEH Exceptions: This class uses memory-mapped files (MapViewOfFile). 
 * Reading from the mapped memory (via Chunk::data or findByte methods) may generate 
 * OS-level Structured Exceptions (e.g., EXCEPTION_IN_PAGE_ERROR) if the underlying 
 * hardware fails, the file is truncated by another process, or a network drive disconnects.
 * Handling these SEH exceptions is the responsibility of the client application 
 * (e.g., by compiling with /EHa or using __try/__except at the application level), 
 * otherwise the process will terminate on I/O hardware failure.
 */
class MappedFileScanner {
public:
    static constexpr size_t kDefaultByteSearchChunkSize = 64 * 1024 * 1024;

    /**
     * @brief Represents a memory-mapped view of a portion of the file.
     */
    struct Chunk {
        /**
         * @warning ZERO-COPY POINTER!
         * This pointer points directly to the memory-mapped file view in RAM.
         * It becomes INVALID (dangling) immediately upon the NEXT call to 
         * readChunkBackward() or readChunkForward(), or when the scanner is destroyed.
         * 
         * Note: Calling findByteBackward() or findByteForward() does NOT invalidate this pointer.
         * DO NOT store this pointer or pass it to other threads!
         */
        const unsigned char* data; 

        /**
         * @brief The number of valid bytes accessible via 'data'.
         */
        size_t size;               

        /**
         * @brief The absolute offset of data[0] in the underlying file.
         * 
         * Use this to convert local array indices to global file offsets 
         * (e.g., absolute_pos = chunk.fileOffset + match_index).
         */
        uint64_t fileOffset;       
    };

    /**
     * @brief Opens the file and initializes handles.
     * @param filePath The path to the file.
     * @throws std::runtime_error if the file cannot be opened or mapped.
     */
    explicit MappedFileScanner(const std::filesystem::path& filePath);

    /**
     * @brief Destroys the scanner, unmapping any active views and closing handles.
     */
    ~MappedFileScanner();

    // Prevent copying to ensure exclusive ownership of OS handles.
    MappedFileScanner(const MappedFileScanner&) = delete;
    MappedFileScanner& operator=(const MappedFileScanner&) = delete;

    /**
     * @brief Retrieves the total size of the file.
     * @return The physical size of the file in bytes.
     */
    uint64_t getFileSize() const;

    /**
     * @brief Sets the internal cursor for chunk reading.
     * @param offset The absolute offset in bytes. To start reading from the end, pass getFileSize().
     */
    void setOffset(uint64_t offset);

    /**
     * @brief Maps a chunk of up to `chunkSize` bytes ENDING at the current cursor.
     * 
     * Moves the internal cursor backwards by (chunkSize - overlap).
     * If the beginning of the file is reached, returns a smaller chunk.
     * 
     * @param chunkSize The maximum number of bytes to read.
     * @param overlap The number of bytes to overlap with the next chunk.
     * @return A Chunk struct. Returns {nullptr, 0, 0} if the cursor is already at 0.
     */
    Chunk readChunkBackward(size_t chunkSize, size_t overlap);

    /**
     * @brief Maps a chunk of up to `chunkSize` bytes STARTING at the current cursor.
     * 
     * Moves the internal cursor forwards by (chunkSize - overlap).
     * 
     * @param chunkSize The maximum number of bytes to read.
     * @param overlap The number of bytes to overlap with the next chunk.
     * @return A Chunk struct. Returns {nullptr, 0, 0} if the cursor has reached the end of the file.
     */
    Chunk readChunkForward(size_t chunkSize, size_t overlap);

    /**
     * @brief Scans backwards starting from `startOffset` (exclusive).
     * 
     * Checks bytes strictly less than `startOffset`. Creates its own temporary memory 
     * view and does NOT invalidate the current Chunk.
     * 
     * @param startOffset The absolute file offset to start searching backwards from.
     * @param pred A callable that returns true for the target byte.
     * @param chunkSize The search window size in bytes used for each mapping step.
     * @return The absolute file offset of the matched byte, or std::nullopt if not found.
     */
    std::optional<uint64_t> findByteBackward(uint64_t startOffset, 
                                    const std::function<bool(unsigned char)>& pred,
                                    size_t chunkSize = kDefaultByteSearchChunkSize) const;

    /**
     * @brief Scans forwards starting from `startOffset` (inclusive).
     * 
     * Checks bytes greater than or equal to `startOffset`. Creates its own temporary memory 
     * view and does NOT invalidate the current Chunk.
     * 
     * @param startOffset The absolute file offset to start searching forwards from.
     * @param pred A callable that returns true for the target byte.
     * @param chunkSize The search window size in bytes used for each mapping step.
     * @return The absolute file offset of the matched byte, or std::nullopt if not found.
     */
    std::optional<uint64_t> findByteForward(uint64_t startOffset, 
                                    const std::function<bool(unsigned char)>& pred,
                                    size_t chunkSize = kDefaultByteSearchChunkSize) const;

private:
    /**
     * @brief Internal helper to map a specific range of the file.
     */
    const unsigned char* mapRange(uint64_t offset, size_t size);

    /**
     * @brief Internal helper to unmap the current chunk view.
     */
    void unmapCurrent();

    HANDLE fileHandle_ = INVALID_HANDLE_VALUE;
    HANDLE mappingHandle_ = NULL;
    
    uint64_t fileSize_ = 0;
    uint64_t currentOffset_ = 0;
    DWORD allocGranularity_ = 0;

    // Mapping state for readChunkBackward / readChunkForward
    const unsigned char* mappedViewStart_ = nullptr; ///< Aligned pointer from MapViewOfFile
    const unsigned char* currentDataStart_ = nullptr; ///< Offset pointer for actual data
};
