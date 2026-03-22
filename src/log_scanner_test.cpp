#include "search_strategy_i.h"
#include "log_scanner.h"
#include "mapped_file_scanner.h"
#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <vector>

using ::testing::_;
using ::testing::Return;
using ::testing::Invoke;
using ::testing::StrictMock;
using ::testing::HasSubstr;
using ::testing::AnyOf;
using ::testing::Truly;

namespace fs = std::filesystem;

class MockSearchStrategy : public ISearchStrategy {
public:
    MOCK_METHOD(bool, isValidFile, (const std::filesystem::path& filePath), (const, override));
    MOCK_METHOD(std::vector<uint8_t>, encodePattern, (const std::string& pattern), (const, override));
    MOCK_METHOD(size_t, alignOffset, (size_t size), (const, override));
    MOCK_METHOD(uint64_t, findLastDataOffset, (MappedFileScanner& scanner), (const, override));
    MOCK_METHOD(uint64_t, findDataStart, (MappedFileScanner& scanner, uint64_t matchAbsoluteOffset), (const, override));
    MOCK_METHOD(uint64_t, findDataEnd, (MappedFileScanner& scanner, uint64_t matchAbsoluteOffset), (const, override));
    MOCK_METHOD(void, printData, (const unsigned char* data, size_t size, std::ostream& out), (const, override));
};

class LogScannerTest : public ::testing::Test {
protected:
    fs::path tempDir_;
    std::vector<MappedFileScanner*> capturedScanners_;
    LogScanner::ScannerFactory trackingFactory_;

    void SetUp() override {
        static int suiteCounter = 0;
        tempDir_ = fs::temp_directory_path() / "log_scanner_test" / std::to_string(++suiteCounter);
        fs::create_directories(tempDir_);
        capturedScanners_.clear();
        trackingFactory_ = [this](const fs::path& p) {
            auto scanner = std::make_unique<MappedFileScanner>(p);
            capturedScanners_.push_back(scanner.get());
            return scanner;
        };
    }

    void TearDown() override {
        fs::remove_all(tempDir_);
    }

    fs::path createFile(const std::string& name, const std::string& content) {
        fs::path filepath = tempDir_ / name;
        std::ofstream file(filepath, std::ios::binary);
        file << content;
        return filepath;
    }
};

// ============================================================================
// Core Tests
// ============================================================================

// What: verifies successful search in a single file
// Why: basic happy path
// How: Mocks setup to find "ERROR" at known offset, checks output and Result::Found
TEST_F(LogScannerTest, FindsPatternSuccessfully) {
    const std::string content = "Line1\nERROR: bad\nLine3\n";
    auto file = createFile("1.log", content);
    std::vector<fs::path> files = { file };
    std::ostringstream out;

    auto mockStrategy = std::make_unique<StrictMock<MockSearchStrategy>>();
    std::vector<uint8_t> encodedPattern = {'E', 'R', 'R', 'O', 'R'};

    EXPECT_CALL(*mockStrategy, encodePattern("ERROR")).WillOnce(Return(encodedPattern));
    EXPECT_CALL(*mockStrategy, isValidFile(file)).WillOnce(Return(true));
    EXPECT_CALL(*mockStrategy, findLastDataOffset(Truly([this](const MappedFileScanner& scanner) {
        return capturedScanners_.size() > 0 && &scanner == capturedScanners_[0];
    }))).WillOnce(Return(content.size()));
    EXPECT_CALL(*mockStrategy, alignOffset(4)).WillOnce(Return(4)); // overlap = encodedPattern.size() - 1 = 4
    EXPECT_CALL(*mockStrategy, alignOffset(65536)).WillOnce(Return(65536));
    
    // We expect the search to find 'E' at index 6
    EXPECT_CALL(*mockStrategy, findDataStart(Truly([this](const MappedFileScanner& scanner) {
        return capturedScanners_.size() > 0 && &scanner == capturedScanners_[0];
    }), 6)).WillOnce(Return(6));  // Starts at 'E'
    EXPECT_CALL(*mockStrategy, findDataEnd(Truly([this](const MappedFileScanner& scanner) {
        return capturedScanners_.size() > 0 && &scanner == capturedScanners_[0];
    }), 6)).WillOnce(Return(17));   // Ends after "bad\n"
    
    // Strategy is asked to print the exact block
    EXPECT_CALL(*mockStrategy, printData(_, 11, _)).WillOnce(Invoke([](const unsigned char* data, size_t size, std::ostream& outStream) {
        outStream.write(reinterpret_cast<const char*>(data), size);
    }));

    LogScanner scanner(std::move(mockStrategy), trackingFactory_, 1024); // 1KB chunks
    auto result = scanner.scan(files, "ERROR", out);

    EXPECT_EQ(result, LogScanner::Result::Found);
    EXPECT_EQ(out.str(), "ERROR: bad\n");
}

// What: verifies it returns NotFound if pattern doesn't exist
// Why: must scan the whole file and exit cleanly
// How: Mock doesn't return any data boundaries, checks Result::NotFound
TEST_F(LogScannerTest, ReturnsNotFoundWhenPatternMissing) {
    const std::string content = "Nothing to see here";
    auto file = createFile("1.log", content);
    std::vector<fs::path> files = { file };
    std::ostringstream out;

    auto mockStrategy = std::make_unique<StrictMock<MockSearchStrategy>>();
    std::vector<uint8_t> encodedPattern = {'E', 'R', 'R', 'O', 'R'};

    EXPECT_CALL(*mockStrategy, encodePattern("ERROR")).WillOnce(Return(encodedPattern));
    EXPECT_CALL(*mockStrategy, isValidFile(file)).WillOnce(Return(true));
    EXPECT_CALL(*mockStrategy, findLastDataOffset(Truly([this](const MappedFileScanner& scanner) {
        return capturedScanners_.size() > 0 && &scanner == capturedScanners_[0];
    }))).WillOnce(Return(content.size()));
    EXPECT_CALL(*mockStrategy, alignOffset(4)).WillOnce(Return(4));

    // Ensure these are never called because the search should fail
    EXPECT_CALL(*mockStrategy, findDataStart(Truly([this](const MappedFileScanner& scanner) {
        return capturedScanners_.size() > 0 && &scanner == capturedScanners_[0];
    }), _)).Times(0);
    EXPECT_CALL(*mockStrategy, findDataEnd(Truly([this](const MappedFileScanner& scanner) {
        return capturedScanners_.size() > 0 && &scanner == capturedScanners_[0];
    }), _)).Times(0);
    EXPECT_CALL(*mockStrategy, printData(_, _, _)).Times(0);

    LogScanner scanner(std::move(mockStrategy), trackingFactory_, 1024);
    auto result = scanner.scan(files, "ERROR", out);

    EXPECT_EQ(result, LogScanner::Result::NotFound);
    EXPECT_TRUE(out.str().empty());
}

// What: verifies behavior when multiple files are provided
// Why: Should skip files without match and stop at the first match
// How: File1 has no match, File2 has match. Should not process File3.
TEST_F(LogScannerTest, StopsAtFirstFoundFile) {
    const std::string file1Content = "Clean";
    const std::string file2Content = "ERROR inside";
    auto file1 = createFile("1.log", file1Content);
    auto file2 = createFile("2.log", file2Content);
    auto file3 = createFile("3.log", "Should not be read");
    std::vector<fs::path> files = { file1, file2, file3 };
    std::ostringstream out;

    auto mockStrategy = std::make_unique<StrictMock<MockSearchStrategy>>();
    std::vector<uint8_t> encodedPattern = {'E', 'R', 'R', 'O', 'R'};

    EXPECT_CALL(*mockStrategy, encodePattern("ERROR")).WillOnce(Return(encodedPattern));
    
    EXPECT_CALL(*mockStrategy, isValidFile(file1)).WillOnce(Return(true));
    EXPECT_CALL(*mockStrategy, isValidFile(file2)).WillOnce(Return(true));
    testing::Sequence scannerOffsets;
    EXPECT_CALL(*mockStrategy, findLastDataOffset(Truly([this](const MappedFileScanner& scanner) {
        return capturedScanners_.size() > 0 && &scanner == capturedScanners_[0];
    }))).InSequence(scannerOffsets).WillOnce(Return(file1Content.size()));   // File 1
    EXPECT_CALL(*mockStrategy, findLastDataOffset(Truly([this](const MappedFileScanner& scanner) {
        return capturedScanners_.size() > 1 && &scanner == capturedScanners_[1];
    }))).InSequence(scannerOffsets).WillOnce(Return(file2Content.size()));  // File 2
    EXPECT_CALL(*mockStrategy, alignOffset(4))
        .Times(2)
        .WillOnce(Return(4))
        .WillOnce(Return(4));
    EXPECT_CALL(*mockStrategy, alignOffset(65536)).WillOnce(Return(65536));

    EXPECT_CALL(*mockStrategy, findDataStart(Truly([this](const MappedFileScanner& scanner) {
        return capturedScanners_.size() > 1 && &scanner == capturedScanners_[1];
    }), 0)).WillOnce(Return(0));
    EXPECT_CALL(*mockStrategy, findDataEnd(Truly([this](const MappedFileScanner& scanner) {
        return capturedScanners_.size() > 1 && &scanner == capturedScanners_[1];
    }), 0)).WillOnce(Return(12));
    EXPECT_CALL(*mockStrategy, printData(_, 12, _)).WillOnce(Invoke([](const unsigned char*, size_t, std::ostream& outStream) {
        outStream << "printed";
    }));

    // Explicitly guarantee File 3 is never touched
    EXPECT_CALL(*mockStrategy, isValidFile(file3)).Times(0);

    LogScanner scanner(std::move(mockStrategy), trackingFactory_, 1024);
    auto result = scanner.scan(files, "ERROR", out);

    EXPECT_EQ(result, LogScanner::Result::Found);
    EXPECT_EQ(out.str(), "printed");
}

// What: verifies overlapping chunk logic when pattern crosses chunk boundaries
// Why: backward reading with small chunks MUST find patterns cut in half
// How: set chunk size to 10. String is 20 chars. Pattern "ERR" crosses offset 10.
TEST_F(LogScannerTest, FindsPatternAcrossChunkBoundaries) {
    const std::string content = "12345678ERROR6789012";
    auto file = createFile("overlap.log", content); // "ERROR" starts at 8
    std::vector<fs::path> files = { file };
    std::ostringstream out;

    auto mockStrategy = std::make_unique<StrictMock<MockSearchStrategy>>();
    std::vector<uint8_t> encodedPattern = {'E', 'R', 'R', 'O', 'R'};

    EXPECT_CALL(*mockStrategy, encodePattern("ERROR")).WillOnce(Return(encodedPattern));
    EXPECT_CALL(*mockStrategy, isValidFile(file)).WillOnce(Return(true));
    EXPECT_CALL(*mockStrategy, findLastDataOffset(Truly([this](const MappedFileScanner& scanner) {
        return capturedScanners_.size() > 0 && &scanner == capturedScanners_[0];
    }))).WillOnce(Return(content.size()));
    EXPECT_CALL(*mockStrategy, alignOffset(4)).WillOnce(Return(4)); // overlap = 4
    EXPECT_CALL(*mockStrategy, alignOffset(65536)).WillOnce(Return(65536));

    // Chunk is 10, overlap is 4.
    // Chunk 1: [10..20] -> "ROR67890" (Does not contain "ERROR")
    // Chunk 2: [10 - (10 - 4)] = [4..14] -> "5678ERROR" (BINGO!)
    // The match happens exactly because of the overlap!
    
    EXPECT_CALL(*mockStrategy, findDataStart(Truly([this](const MappedFileScanner& scanner) {
        return capturedScanners_.size() > 0 && &scanner == capturedScanners_[0];
    }), 8)).WillOnce(Return(8));
    EXPECT_CALL(*mockStrategy, findDataEnd(Truly([this](const MappedFileScanner& scanner) {
        return capturedScanners_.size() > 0 && &scanner == capturedScanners_[0];
    }), 8)).WillOnce(Return(13));
    EXPECT_CALL(*mockStrategy, printData(_, 5, _)).WillOnce(Invoke([](const unsigned char*, size_t, std::ostream& outStream) {
        outStream << "ERROR";
    }));

    LogScanner scanner(std::move(mockStrategy), trackingFactory_, 10); // CRITICAL: 10 byte chunks!
    auto result = scanner.scan(files, "ERROR", out);

    EXPECT_EQ(result, LogScanner::Result::Found);
    EXPECT_EQ(out.str(), "ERROR");
}

// What: verifies error handling when MappedFileScanner throws (e.g. invalid permissions)
// Why: strict requirement to return Result::Error (-2) and print error text
// How: Pass a non-existent file path, which throws std::runtime_error internally.
TEST_F(LogScannerTest, CatchesExceptionsAndReturnsError) {
    fs::path badFile = tempDir_ / "missing.log";
    std::vector<fs::path> files = { badFile };
    std::ostringstream out;

    auto mockStrategy = std::make_unique<StrictMock<MockSearchStrategy>>();
    std::vector<uint8_t> encodedPattern = {'T'};

    EXPECT_CALL(*mockStrategy, encodePattern("T")).WillOnce(Return(encodedPattern));
    EXPECT_CALL(*mockStrategy, isValidFile(badFile)).WillOnce(Return(true));

    LogScanner scanner(std::move(mockStrategy), trackingFactory_, 1024);
    auto result = scanner.scan(files, "T", out);

    EXPECT_EQ(result, LogScanner::Result::Error);
    // Makes the check more resilient to exact error wording
    EXPECT_THAT(out.str(), AnyOf(HasSubstr("Error"), HasSubstr("Failed"), HasSubstr("No such file"), HasSubstr("cannot open"))); 
}
