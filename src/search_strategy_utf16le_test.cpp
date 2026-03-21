#include "search_strategy_utf16le.h"
#include "mapped_file_scanner.h"
#include <gtest/gtest.h>
#include <filesystem>
#include <fstream>
#include <vector>

namespace fs = std::filesystem;

// Test fixture for isolated temporary-file UTF-16LE scenarios.
class SearchStrategyUtf16LeTest : public ::testing::Test {
protected:
    fs::path tempDir_;
    SearchStrategyUtf16Le strategy_{65536};

    void SetUp() override {
        static int suiteCounter = 0;
        tempDir_ = fs::temp_directory_path() / "utf16_strategy_test" / std::to_string(++suiteCounter);
        fs::create_directories(tempDir_);
    }

    void TearDown() override {
        fs::remove_all(tempDir_);
    }

    fs::path createFile(const std::string& name, const std::vector<uint8_t>& content) {
        fs::path filepath = tempDir_ / name;
        std::ofstream file(filepath, std::ios::binary);
        file.write(reinterpret_cast<const char*>(content.data()), content.size());
        return filepath;
    }

    fs::path createFile(const std::string& name, const std::string& content) {
        return createFile(name, std::vector<uint8_t>(content.begin(), content.end()));
    }

    std::vector<uint8_t> utf16lePattern(const std::string& text) {
        std::vector<uint8_t> result;
        for (char c : text) {
            result.push_back(static_cast<uint8_t>(c));
            result.push_back(0x00);
        }
        return result;
    }

    std::vector<uint8_t> utf16leBomText(const std::string& text) {
        std::vector<uint8_t> result = {0xFF, 0xFE};
        auto content = utf16lePattern(text);
        result.insert(result.end(), content.begin(), content.end());
        return result;
    }
};

// ============================================================================
// BOM Detection Tests
// ============================================================================

// 1. Scenario "UTF-16LE BOM Accepted"
// What: validates that file with FF FE BOM is accepted by UTF-16LE strategy.
// Why: this is the canonical and safest UTF-16LE file format.
// How: create BOM-prefixed UTF-16LE content and expect true from isValidFile().
TEST_F(SearchStrategyUtf16LeTest, IsValidFile_AcceptsUtf16LeBom) {
    auto file = createFile("utf16le_bom.log", utf16leBomText("Hello"));
    EXPECT_TRUE(strategy_.isValidFile(file));
}

// 2. Scenario "UTF-16BE BOM Rejected"
// What: verifies that FE FF BOM is not accepted by LE-only strategy.
// Why: LE strategy must not silently process BE files with incompatible byte order.
// How: create a BE BOM file and assert isValidFile() returns false.
TEST_F(SearchStrategyUtf16LeTest, IsValidFile_RejectsUtf16BeBom) {
    std::vector<uint8_t> beBom = {0xFE, 0xFF, 0x00, 0x48, 0x00, 0x65};
    auto file = createFile("utf16be_bom.log", beBom);
    EXPECT_FALSE(strategy_.isValidFile(file));
}

// 3. Scenario "ANSI Rejected"
// What: checks that plain single-byte text is rejected.
// Why: prevents false positives when ANSI files accidentally match UTF-16 shape.
// How: create regular ASCII file and expect false.
TEST_F(SearchStrategyUtf16LeTest, IsValidFile_RejectsAnsi) {
    auto file = createFile("ansi.log", "Normal ANSI text");
    EXPECT_FALSE(strategy_.isValidFile(file));
}

// 4. Scenario "BOM-less UTF-16LE Accepted"
// What: validates BOM-less UTF-16LE input in LE two-byte layout.
// Why: UTF-16LE files may legally omit BOM in some pipelines.
// How: write LE pairs without BOM and expect true.
TEST_F(SearchStrategyUtf16LeTest, IsValidFile_AcceptsUtf16NoBomPureAscii) {
    auto file = createFile("no_bom_ascii.log", utf16lePattern("Hello"));
    EXPECT_TRUE(strategy_.isValidFile(file));
}

// ============================================================================
// encodePattern Tests
// ============================================================================

// 5. Scenario "ASCII Pattern Encoding"
// What: verifies byte+0x00 conversion for ASCII pattern.
// Why: scanner matching depends on exact UTF-16LE byte representation.
// How: encode "ERROR" and compare with expected LE bytes.
TEST_F(SearchStrategyUtf16LeTest, EncodePattern_Utf16LeBasic) {
    auto encoded = strategy_.encodePattern("ERROR");
    std::vector<uint8_t> expected = {'E', 0x00, 'R', 0x00, 'R', 0x00, 'O', 0x00, 'R', 0x00};
    EXPECT_EQ(encoded, expected);
}

// 6. Scenario "Empty Pattern Encoding"
// What: ensures empty input produces empty encoded buffer.
// Why: avoids accidental access and keeps engine behavior predictable.
// How: encode empty string and assert result is empty.
TEST_F(SearchStrategyUtf16LeTest, EncodePattern_EmptyUtf16) {
    auto encoded = strategy_.encodePattern("");
    EXPECT_TRUE(encoded.empty());
}

// 7. Scenario "Non-ASCII Pattern Encoding"
// What: verifies strategy output matches helper-produced LE pair layout.
// Why: protects against regressions in byte expansion logic.
// How: encode Cyrillic pattern and compare with utf16lePattern helper result.
TEST_F(SearchStrategyUtf16LeTest, EncodePattern_CyrillicUtf16) {
    std::string pattern = "ОШИБКА";
    auto encoded = strategy_.encodePattern(pattern);
    std::vector<uint8_t> expected = utf16lePattern(pattern);
    EXPECT_EQ(encoded, expected);
}

// ============================================================================
// Complete Line Extraction
// ============================================================================

// 8. Scenario "Line Boundary Extraction"
// What: validates UTF-16LE line start/end location around a match.
// Why: record extraction must return full logical line containing the pattern.
// How: find offsets around "ERROR" and assert expected boundaries and block size.
TEST_F(SearchStrategyUtf16LeTest, CompleteLineExtraction_Utf16LeBom) {
    std::string line = "PREFIX\nERROR: bad thing\nNEXT";
    auto content = utf16leBomText(line);
    
    auto file = createFile("full_line_utf16.log", content);
    MappedFileScanner scanner(file);

    const uint64_t patternOffset = 2 + 14;
    const uint64_t start = strategy_.findDataStart(scanner, patternOffset);
    const uint64_t end = strategy_.findDataEnd(scanner, patternOffset);
    
    EXPECT_EQ(start, 2 + 14);
    EXPECT_EQ(end, 2 + 48);
    
    scanner.setOffset(start);
    size_t blockSize = end - start;
    auto chunk = scanner.readChunkForward(blockSize, 0);
    EXPECT_EQ(chunk.size, blockSize);
}

// ============================================================================
// Edge Cases UTF-16
// ============================================================================

// 9. Scenario "Trailing UTF-16 Zero Pairs"
// What: verifies logical end trims trailing 0x00 0x00 code units.
// Why: preallocated files may contain nullable tail that should not be scanned.
// How: append two zero code units and expect reduced last-data offset.
TEST_F(SearchStrategyUtf16LeTest, TrailingNullsUtf16) {
    auto content = utf16leBomText("Last line");
    content.insert(content.end(), {0x00, 0x00, 0x00, 0x00});
    
    auto file = createFile("trailing_nulls.log", content);
    MappedFileScanner scanner(file);
    
    EXPECT_EQ(strategy_.findLastDataOffset(scanner), content.size() - 4);
}

// 10. Scenario "Surrogate Pair Payload"
// What: ensures UTF-16 content with non-BMP-like bytes remains valid.
// Why: strategy validation should not reject valid binary structure by codepoint shape.
// How: create LE BOM file with surrogate-like bytes and assert validity.
TEST_F(SearchStrategyUtf16LeTest, SurrogatePairs) {
    std::vector<uint8_t> emojiContent = {
        0xFF, 0xFE,
        0xD8, 0x3D, 0xDC, 0x68,
        0x00, 0x20, 0x00, 0x45
    };
    auto file = createFile("surrogate.log", emojiContent);
    EXPECT_TRUE(strategy_.isValidFile(file));
}

// 11. Scenario "Odd Tail Byte Robustness"
// What: checks findDataStart behavior with intentionally odd-sized file tail.
// Why: boundary search must stay stable under misaligned trailing noise.
// How: append one extra byte after UTF-16LE content and verify start offset.
TEST_F(SearchStrategyUtf16LeTest, FindDataStart_WrongAlignmentCrash) {
    std::vector<uint8_t> content = {
        0xFF, 0xFE,  // BOM
        'P', 0x00, 'R', 0x00, 'E', 0x00,
        '\n', 0x00,
        'E', 0x00, 'R', 0x00, 'R', 0x00,
        0xFF  // Odd trailing byte keeps file intentionally misaligned
    };
    
    auto file = createFile("misaligned_chunk.log", content);
    MappedFileScanner scanner(file);
    
    uint64_t patternOffset = 10; // Starts at the first byte after UTF-16 LE newline
    
    uint64_t start = strategy_.findDataStart(scanner, patternOffset);
    
    EXPECT_EQ(start, 10); // After BOM + "PRE\n"
}
