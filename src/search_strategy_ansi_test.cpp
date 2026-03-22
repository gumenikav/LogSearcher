#include "search_strategy_ansi.h"
#include "mapped_file_scanner.h"
#include <gtest/gtest.h>
#include <filesystem>
#include <fstream>
#include <vector>

namespace fs = std::filesystem;

class SearchStrategyAnsiTest : public ::testing::Test {
protected:
    fs::path tempDir_;
    SearchStrategyAnsi strategy_{65536};

    void SetUp() override {
        static int suiteCounter = 0;
        tempDir_ = fs::temp_directory_path() / "ansi_strategy_test" / std::to_string(++suiteCounter);
        fs::create_directories(tempDir_);
    }

    void TearDown() override {
        fs::remove_all(tempDir_);
    }

    // Helper to create a file with exact bytes (including embedded nulls)
    fs::path createFile(const std::string& name, const std::vector<char>& content) {
        fs::path filepath = tempDir_ / name;
        std::ofstream file(filepath, std::ios::binary);
        file.write(content.data(), content.size());
        return filepath;
    }

    // Overload for simple strings
    fs::path createFile(const std::string& name, const std::string& content) {
        return createFile(name, std::vector<char>(content.begin(), content.end()));
    }
};

// ============================================================================
// encodePattern Tests
// ============================================================================

TEST_F(SearchStrategyAnsiTest, EncodePattern_BasicString) {
    auto encoded = strategy_.encodePattern("ERROR");
    std::vector<uint8_t> expected = {'E', 'R', 'R', 'O', 'R'};
    EXPECT_EQ(encoded, expected);
}

TEST_F(SearchStrategyAnsiTest, EncodePattern_EmptyString) {
    auto encoded = strategy_.encodePattern("");
    EXPECT_TRUE(encoded.empty());
}

TEST_F(SearchStrategyAnsiTest, EncodePattern_SpecialCharacters) {
    auto encoded = strategy_.encodePattern("Fail 123!");
    std::vector<uint8_t> expected = {'F', 'a', 'i', 'l', ' ', '1', '2', '3', '!'};
    EXPECT_EQ(encoded, expected);
}

// ============================================================================
// alignOffset Tests
// ============================================================================

TEST_F(SearchStrategyAnsiTest, AlignOffset_ReturnsSameValue) {
    EXPECT_EQ(strategy_.alignOffset(0), 0);
    EXPECT_EQ(strategy_.alignOffset(5), 5);
    EXPECT_EQ(strategy_.alignOffset(1024), 1024);
}

// ============================================================================
// findLastDataOffset Tests
// ============================================================================

TEST_F(SearchStrategyAnsiTest, FindLastDataOffset_NoTrailingZeros) {
    const std::string text = "Normal log line\nAnother line";
    auto file = createFile("normal.log", text);
    
    MappedFileScanner scanner(file);
    // Since there are no trailing zeros, it should return the exact file size
    EXPECT_EQ(strategy_.findLastDataOffset(scanner), text.size());
}

TEST_F(SearchStrategyAnsiTest, FindLastDataOffset_WithTrailingZeros) {
    // We create a string manually to include null bytes
    std::vector<char> content = {'H', 'e', 'l', 'l', 'o', '\n', '\0', '\0', '\0'};
    auto file = createFile("zeros.log", content);
    
    MappedFileScanner scanner(file);
    // Total size is 9. It should skip the three '\0' and return 6.
    EXPECT_EQ(strategy_.findLastDataOffset(scanner), 6);
}

TEST_F(SearchStrategyAnsiTest, FindLastDataOffset_AllZerosFile) {
    std::vector<char> content = {'\0', '\0', '\0', '\0', '\0'};
    auto file = createFile("empty_zeros.log", content);
    
    MappedFileScanner scanner(file);
    // Should skip everything and return 0
    EXPECT_EQ(strategy_.findLastDataOffset(scanner), 0);
}

TEST_F(SearchStrategyAnsiTest, FindLastDataOffset_ZerosInMiddleAreIgnored) {
    // It should only strip zeros at the VERY END.
    std::vector<char> content = {'L', 'i', 'n', 'e', '1', '\0', 'A', '\0', '\0'};
    auto file = createFile("middle_zeros.log", content);
    
    MappedFileScanner scanner(file);
    // Total size is 9. Two zeros at the end. The zero in the middle must NOT be stripped.
    // It should return 7.
    EXPECT_EQ(strategy_.findLastDataOffset(scanner), 7);
}

// ============================================================================
// isValidFile Tests
// ============================================================================

TEST_F(SearchStrategyAnsiTest, IsValidFile_RejectsUtf16BOM) {
    // UTF-16 LE BOM
    std::vector<char> content = {'\xFF', '\xFE', 'L', '\0'};
    auto file = createFile("utf16.log", content);
    EXPECT_FALSE(strategy_.isValidFile(file));

    // UTF-16 BE BOM
    std::vector<char> contentBE = {'\xFE', '\xFF', '\0', 'L'};
    auto fileBE = createFile("utf16be.log", contentBE);
    EXPECT_FALSE(strategy_.isValidFile(fileBE));
}

TEST_F(SearchStrategyAnsiTest, IsValidFile_AcceptsNormalFile) {
    auto file = createFile("ansi.log", "Just a normal file");
    EXPECT_TRUE(strategy_.isValidFile(file));
}

TEST_F(SearchStrategyAnsiTest, IsValidFile_AcceptsEmptyFile) {
    auto file = createFile("empty.log", "");
    EXPECT_TRUE(strategy_.isValidFile(file));
}

// ============================================================================
// findDataStart Tests
// ============================================================================

TEST_F(SearchStrategyAnsiTest, FindDataStart_PatternAtFileStart) {
    const std::string content = "ERROR\nNext";
    auto file = createFile("start_file_begin.log", content);

    MappedFileScanner scanner(file);
    // Pattern starts at offset 0, so line start must be file start.
    EXPECT_EQ(strategy_.findDataStart(scanner, 0), 0);
}

TEST_F(SearchStrategyAnsiTest, FindDataStart_PatternAfterNewline) {
    const std::string content = "Line1\nERROR text";
    auto file = createFile("start_after_newline.log", content);

    MappedFileScanner scanner(file);
    // 'E' starts at offset 6 (right after '\n' at offset 5).
    EXPECT_EQ(strategy_.findDataStart(scanner, 6), 6);
}

TEST_F(SearchStrategyAnsiTest, FindDataStart_PatternInMiddleOfLongLine) {
    const std::string content = "Very long line without newlines ERROR";
    auto file = createFile("start_long_line.log", content);

    MappedFileScanner scanner(file);
    // No previous newline exists, so line start is file start.
    EXPECT_EQ(strategy_.findDataStart(scanner, 25), 0);
}

TEST_F(SearchStrategyAnsiTest, FindDataStart_MultipleNewlines) {
    const std::string content = "Line1\nLine2\nERROR";
    auto file = createFile("start_multi_newline.log", content);

    MappedFileScanner scanner(file);
    // Closest previous '\n' is at offset 11, so start is 12.
    EXPECT_EQ(strategy_.findDataStart(scanner, 12), 12);
}

// ============================================================================
// findDataEnd Tests
// ============================================================================

TEST_F(SearchStrategyAnsiTest, FindDataEnd_PatternBeforeNewline) {
    const std::string content = "ERROR\nNext";
    auto file = createFile("end_before_newline.log", content);

    MappedFileScanner scanner(file);
    // Newline is at offset 5; record end is expected before newline.
    EXPECT_EQ(strategy_.findDataEnd(scanner, 0), 5);
}

TEST_F(SearchStrategyAnsiTest, FindDataEnd_PatternAtFileEnd) {
    const std::string content = "Line1\nERROR";
    auto file = createFile("end_file_end.log", content);

    MappedFileScanner scanner(file);
    // No trailing newline, so end is EOF (offset 11).
    EXPECT_EQ(strategy_.findDataEnd(scanner, 6), 11);
}

TEST_F(SearchStrategyAnsiTest, FindDataEnd_CRLFHandling) {
    const std::string content = "ERROR\r\nNext";
    auto file = createFile("end_crlf.log", content);

    MappedFileScanner scanner(file);
    // CRLF sequence should produce end offset before CR.
    EXPECT_EQ(strategy_.findDataEnd(scanner, 0), 5);
}

// ============================================================================
// Combined Tests
// ============================================================================

TEST_F(SearchStrategyAnsiTest, CompleteLineExtraction) {
    const std::string content = "Prefix\nERROR: bad thing\nNext";
    auto file = createFile("combined_extract.log", content);

    MappedFileScanner scanner(file);

    const uint64_t start = strategy_.findDataStart(scanner, 12);
    const uint64_t end = strategy_.findDataEnd(scanner, 12);

    EXPECT_EQ(start, 7);
    EXPECT_EQ(end, 23);

    const uint64_t blockSize = end - start;
    EXPECT_EQ(blockSize, 16);

    // Extract and verify the full expected log line.
    scanner.setOffset(start);
    const auto chunk = scanner.readChunkForward(static_cast<size_t>(blockSize), 0);
    const std::string extracted(reinterpret_cast<const char*>(chunk.data), chunk.size);
    EXPECT_EQ(extracted, "ERROR: bad thing");
}
