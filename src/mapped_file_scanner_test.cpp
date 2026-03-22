#include "mapped_file_scanner.h"
#include <gtest/gtest.h>
#include <fstream>
#include <filesystem>
#include <memory>
#include <string>

namespace fs = std::filesystem;

class MappedFileScannerTest : public ::testing::Test {
protected:
    using Chunk = MappedFileScanner::Chunk;
    fs::path tempDir_;

    void SetUp() override {
        static int suiteCounter = 0;
        tempDir_ = fs::temp_directory_path() / "mapped_scanner_test" / 
                   std::to_string(++suiteCounter);
        fs::create_directories(tempDir_);
    }

    void TearDown() override {
        fs::remove_all(tempDir_);
    }

    fs::path createFile(const std::string& content, const std::string& namePrefix = "test") {
        static int fileCounter = 0;
        fs::path filepath = tempDir_ / (namePrefix + "_" + std::to_string(++fileCounter) + ".log");
        {
            std::ofstream file(filepath, std::ios::binary);
            file << content;
        }
        return filepath;
    }

    // Helper to quickly create a file and initialize the scanner
    std::unique_ptr<MappedFileScanner> makeScanner(const std::string& content) {
        auto filepath = createFile(content);
        // Note: constructor requires std::filesystem::path
        return std::make_unique<MappedFileScanner>(filepath);
    }
};

// ============================================================================
// 1. Initialization & Metadata Tests
// ============================================================================

// What: verifies constructor throws on invalid file path
// Why: production robustness for missing/corrupted files
// How: pass non-existent file, expect std::runtime_error
TEST_F(MappedFileScannerTest, ConstructorErrorHandling) {
    fs::path badPath = tempDir_ / "nonexistent.log";
    EXPECT_THROW({
        MappedFileScanner scanner(badPath);
    }, std::runtime_error);
}

// What: verifies behavior when file has zero bytes
// Why: empty files shouldn't crash the scanner or cause underflows
// How: create empty file, verify size is 0, read methods return empty chunks
TEST_F(MappedFileScannerTest, HandlesEmptyFile) {
    auto scanner = makeScanner("");
    ASSERT_EQ(scanner->getFileSize(), 0);

    scanner->setOffset(0);
    Chunk fwd = scanner->readChunkForward(1024, 0);
    EXPECT_EQ(fwd.size, 0);
    EXPECT_EQ(fwd.data, nullptr);

    Chunk bwd = scanner->readChunkBackward(1024, 0);
    EXPECT_EQ(bwd.size, 0);
    EXPECT_EQ(bwd.data, nullptr);
}

// What: verifies scanner can open files while another process holds write access.
// Why: production logs may be written concurrently; scanner must not fail on sharing mode.
// How: hold a writable handle with FILE_SHARE_READ|FILE_SHARE_WRITE, then construct scanner.
TEST_F(MappedFileScannerTest, CanOpenWhenWriterHandleIsPresent) {
    fs::path filePath = createFile("concurrent content", "shared_writer");

    HANDLE writerHandle = CreateFileW(
        filePath.c_str(),
        GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr
    );
    ASSERT_NE(writerHandle, INVALID_HANDLE_VALUE);

    struct HandleGuard {
        HANDLE h;
        ~HandleGuard() {
            if (h != nullptr && h != INVALID_HANDLE_VALUE) {
                CloseHandle(h);
            }
        }
    } guard{writerHandle};

    EXPECT_NO_THROW({
        MappedFileScanner scanner(filePath);
        EXPECT_EQ(scanner.getFileSize(), 18);
    });
}

// ============================================================================
// 2. Forward Reading Tests
// ============================================================================

// What: verifies basic forward sequential reading with 0 overlap
// Why: ensures offset advances correctly and returns correct sizes
// How: read two consecutive chunks, verify their data and fileOffsets
TEST_F(MappedFileScannerTest, SequentialForwardReadingNoOverlap) {
    auto scanner = makeScanner("0123456789"); // 10 bytes
    scanner->setOffset(0);

    Chunk chunk1 = scanner->readChunkForward(5, 0);
    ASSERT_EQ(chunk1.size, 5);
    EXPECT_EQ(chunk1.fileOffset, 0);
    EXPECT_EQ(0, memcmp(chunk1.data, "01234", 5));

    Chunk chunk2 = scanner->readChunkForward(5, 0);
    ASSERT_EQ(chunk2.size, 5);
    EXPECT_EQ(chunk2.fileOffset, 5);
    EXPECT_EQ(0, memcmp(chunk2.data, "56789", 5));
}

// What: verifies forward reading with overlap
// Why: overlapping is critical for finding patterns across chunk boundaries
// How: request chunks with overlap, ensure the second chunk starts earlier
TEST_F(MappedFileScannerTest, ForwardReadingWithOverlap) {
    auto scanner = makeScanner("ABCDEFGHIJKLMNOP"); // 16 bytes
    scanner->setOffset(0);

    Chunk chunk1 = scanner->readChunkForward(10, 3);
    ASSERT_EQ(chunk1.size, 10);
    EXPECT_EQ(chunk1.fileOffset, 0);
    
    // Internal offset should now be 10 - 3 (overlap) = 7
    Chunk chunk2 = scanner->readChunkForward(10, 3);
    // There are only 9 bytes left from offset 7
    ASSERT_EQ(chunk2.size, 9);
    EXPECT_EQ(chunk2.fileOffset, 7); 
    EXPECT_EQ(0, memcmp(chunk2.data, "HIJKLMNOP", 9));
}

// What: verifies forward reading correctly hits EOF and terminates 
//       when remaining file size is smaller than the overlap.
// Why: prevents infinite loops (step = 0) near the end of the file.
// How: use a small file (5 bytes), request chunk 10, overlap 10.
TEST_F(MappedFileScannerTest, ForwardReadingTerminatesWhenSmallerThanOverlap) {
    auto scanner = makeScanner("12345"); // 5 bytes total
    scanner->setOffset(0);

    // Call 1: Offset 0. Remaining 5. Read 5.
    Chunk chunk1 = scanner->readChunkForward(10, 10);
    ASSERT_EQ(chunk1.size, 5);
    EXPECT_EQ(chunk1.fileOffset, 0);
    
    // Call 2: The internal offset MUST have been updated to fileSize (5).
    // If there is a bug, offset will still be 0 (step=0), returning size 5 again.
    Chunk chunk2 = scanner->readChunkForward(10, 10);
    EXPECT_EQ(chunk2.size, 0);
    EXPECT_EQ(chunk2.data, nullptr);
}

// ============================================================================
// 3. Backward Reading Tests
// ============================================================================

// What: verifies basic backward sequential reading from EOF
// Why: log tailing usually starts from the end
// How: start at EOF, read backwards in chunks, check data and absolute offsets
TEST_F(MappedFileScannerTest, SequentialBackwardReadingNoOverlap) {
    auto scanner = makeScanner("0123456789");
    scanner->setOffset(scanner->getFileSize()); // 10

    Chunk chunk1 = scanner->readChunkBackward(4, 0);
    ASSERT_EQ(chunk1.size, 4);
    EXPECT_EQ(chunk1.fileOffset, 6);
    EXPECT_EQ(0, memcmp(chunk1.data, "6789", 4));

    Chunk chunk2 = scanner->readChunkBackward(6, 0);
    ASSERT_EQ(chunk2.size, 6);
    EXPECT_EQ(chunk2.fileOffset, 0);
    EXPECT_EQ(0, memcmp(chunk2.data, "012345", 6));
}

// What: verifies backward reading with overlap and hitting the beginning
// Why: math must clamp correctly at 0 without integer underflow
// How: ask for larger chunks than available near BOF
TEST_F(MappedFileScannerTest, BackwardReadingWithOverlapAndBOF) {
    auto scanner = makeScanner("Line1\nLine2\n"); // 12 bytes
    scanner->setOffset(scanner->getFileSize());

    Chunk chunk1 = scanner->readChunkBackward(8, 3);
    ASSERT_EQ(chunk1.size, 8);
    EXPECT_EQ(chunk1.fileOffset, 4); // 12 - 8
    
    // Internal offset is now 4 + 3 = 7. 
    // Ask for 10 bytes backwards, should clamp to 7 bytes.
    Chunk chunk2 = scanner->readChunkBackward(10, 3);
    ASSERT_EQ(chunk2.size, 7);
    EXPECT_EQ(chunk2.fileOffset, 0);
    EXPECT_EQ(0, memcmp(chunk2.data, "Line1\nL", 7));
}

// What: verifies backward reading correctly hits 0 and terminates 
//       when remaining file size is smaller than the overlap.
// Why: prevents infinite loops (step = 0) near the beginning of the file.
// How: use a small file (5 bytes), request chunk 10, overlap 10.
TEST_F(MappedFileScannerTest, BackwardReadingTerminatesWhenSmallerThanOverlap) {
    auto scanner = makeScanner("12345"); // 5 bytes total
    scanner->setOffset(5);

    // Call 1: We are at offset 5. Chunk size 10, overlap 10.
    // It should read the whole file [0..5).
    Chunk chunk1 = scanner->readChunkBackward(10, 10);
    ASSERT_EQ(chunk1.size, 5);
    EXPECT_EQ(chunk1.fileOffset, 0);
    EXPECT_EQ(0, memcmp(chunk1.data, "12345", 5));

    // Call 2: The internal offset MUST have been updated to 0.
    // Therefore, the next call MUST return an empty chunk to break the loop.
    // If there is a bug, currentOffset_ will still be 5 (or >0), and this will return size 5 again.
    Chunk chunk2 = scanner->readChunkBackward(10, 10);
    EXPECT_EQ(chunk2.size, 0);
    EXPECT_EQ(chunk2.data, nullptr);
}

// ============================================================================
// 4. Searching (findByte) Tests
// ============================================================================

// What: verifies findByteBackward uses exclusive startOffset properly
// Why: to avoid infinite loops, backward search must skip the starting byte itself
// How: place target byte at startOffset, ensure it finds the previous occurrence
TEST_F(MappedFileScannerTest, FindByteBackwardIsExclusive) {
    auto scanner = makeScanner("A_A_A_A_");
    
    auto isA = [](unsigned char c) { return c == 'A'; };
    
    // Start at index 4 (which is 'A'). It should skip 4 and find index 2.
    auto pos = scanner->findByteBackward(4, isA);
    ASSERT_TRUE(pos.has_value());
    EXPECT_EQ(pos.value(), 2);
}

// What: verifies findByteForward uses inclusive startOffset properly
// Why: forward search should instantly match if the current byte is the target
// How: start exactly on the target byte, ensure it returns startOffset
TEST_F(MappedFileScannerTest, FindByteForwardIsInclusive) {
    auto scanner = makeScanner("A_A_A_A_");
    
    auto isA = [](unsigned char c) { return c == 'A'; };
    
    auto pos = scanner->findByteForward(4, isA);
    ASSERT_TRUE(pos.has_value());
    EXPECT_EQ(pos.value(), 4);
}

// What: behavior when the target byte is not in the file
// Why: must gracefully return nullopt
// How: search for a char that doesn't exist
TEST_F(MappedFileScannerTest, FindByteNotFound) {
    auto scanner = makeScanner("abcdefgh");
    
    auto posBack = scanner->findByteBackward(scanner->getFileSize(), [](unsigned char c) { return c == '\n'; });
    EXPECT_FALSE(posBack.has_value());

    auto posFwd = scanner->findByteForward(0, [](unsigned char c) { return c == '\n'; });
    EXPECT_FALSE(posFwd.has_value());
}

// What: search across Allocation Granularity boundaries (64KB default on Windows)
// Why: tests the chunked scanning logic inside the search loops
// How: create a 100KB file, search from end to start
TEST_F(MappedFileScannerTest, SearchBackwardAcrossMemoryBoundaries) {
    std::string bigData(100 * 1024, 'X'); // 100 KB
    bigData[5] = 'T';                     // Target near the start
    
    auto scanner = makeScanner(bigData);
    auto pos = scanner->findByteBackward(scanner->getFileSize(), [](unsigned char c){ return c == 'T'; });
    
    ASSERT_TRUE(pos.has_value());
    EXPECT_EQ(pos.value(), 5);
}

// What: search across Allocation Granularity boundaries (64KB default on Windows)
// Why: tests the chunked scanning logic inside the search loops
// How: create a 100KB file, search from start to end
TEST_F(MappedFileScannerTest, SearchForwardAcrossMemoryBoundaries) {
    std::string bigData(100 * 1024, 'X'); // 100 KB
    bigData[bigData.length() - 5] = 'T';  // Target near the end
    
    auto scanner = makeScanner(bigData);
    auto pos = scanner->findByteForward(0, [](unsigned char c){ return c == 'T'; });
    
    ASSERT_TRUE(pos.has_value());
    EXPECT_EQ(pos.value(), bigData.length() - 5);
}

// ============================================================================
// 5. SAFETY & ZERO-COPY GUARANTEES
// ============================================================================

// What: verifies that findByte... methods DO NOT invalidate the active readChunk view
// Why: crucial architectural guarantee for zero-copy pattern
// How: read a chunk, run a search, verify the chunk's data pointer is still valid
TEST_F(MappedFileScannerTest, SearchDoesNotInvalidateChunk) {
    auto scanner = makeScanner("Hello\nWorld\nSafetyTest");
    scanner->setOffset(scanner->getFileSize());

    // 1. Map a chunk at the end
    Chunk chunk = scanner->readChunkBackward(10, 0);
    ASSERT_NE(chunk.data, nullptr);
    unsigned char firstByteBefore = chunk.data[0];

    // 2. Perform a search that covers the whole file (forcing MapViewOfFile internally)
    auto pos = scanner->findByteBackward(scanner->getFileSize(), [](unsigned char c) { return c == 'H'; });
    ASSERT_TRUE(pos.has_value());

    // 3. The original chunk pointer MUST still be alive and hold the same data
    unsigned char firstByteAfter = chunk.data[0];
    EXPECT_EQ(firstByteBefore, firstByteAfter);
    
    // If it was unmapped, reading chunk.data[0] would cause an Access Violation crash here.
}
