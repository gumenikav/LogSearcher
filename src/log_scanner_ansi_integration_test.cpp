#include "log_scanner.h"
#include "search_strategy_ansi.h"
#include "mapped_file_scanner.h"
#include <gtest/gtest.h>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;

class LogScannerAnsiIntegrationTest : public ::testing::Test {
protected:
    fs::path tempDir_;

    // Real factory for integration tests
    LogScanner::ScannerFactory realScannerFactory = [](const fs::path& p) {
        return std::make_unique<MappedFileScanner>(p);
    };

    void SetUp() override {
        static int suiteCounter = 0;
        tempDir_ = fs::temp_directory_path() / "log_scanner_integration" / std::to_string(++suiteCounter);
        fs::create_directories(tempDir_);
    }

    void TearDown() override {
        fs::remove_all(tempDir_);
    }

    fs::path createAnsiFile(const std::string& name, const std::string& content) {
        fs::path filepath = tempDir_ / name;
        std::ofstream file(filepath, std::ios::binary);
        file << content;
        return filepath;
    }

    fs::path createUtf16LeFile(const std::string& name, const std::wstring& content) {
        fs::path filepath = tempDir_ / name;
        std::ofstream file(filepath, std::ios::binary);
        // Add BOM for UTF-16 LE.
        file.put(static_cast<char>(0xFF));
        file.put(static_cast<char>(0xFE));
        for (wchar_t c : content) {
            file.put(static_cast<char>(c & 0xFF));
            file.put(static_cast<char>(c >> 8));
        }
        return filepath;
    }
};

// ============================================================================
// ANSI Integration Tests
// ============================================================================

// Scenario "ANSI Normal Match"
// What: verifies full integration pipeline on a regular ANSI file with middle-line match.
// Why: confirms scanner + strategy cooperation returns the exact matching record.
// How: scan one ANSI file with INFO/ERROR/DEBUG lines and assert extracted ERROR line.
TEST_F(LogScannerAnsiIntegrationTest, Integration_AnsiNormalMatch) {
    // Single file with match in middle of log line
    auto file1 = createAnsiFile("app1.log", "INFO: Startup\nERROR: Database connection failed\nDEBUG: Retry");
    std::vector<fs::path> files = { file1 };
    
    std::ostringstream output;
    auto ansiStrategy = std::make_unique<SearchStrategyAnsi>(65536);
    
    LogScanner scanner(std::move(ansiStrategy), realScannerFactory, 65536);
    auto result = scanner.scan(files, "ERROR", output);
    
    EXPECT_EQ(result, LogScanner::Result::Found);
    EXPECT_EQ(output.str(), "ERROR: Database connection failed");
}

// Scenario "ANSI Trailing Zeros"
// What: validates behavior when ANSI file has trailing null bytes.
// Why: logical end detection must trim null tail and still return correct match line.
// How: append \0 bytes after ALERT and assert only ALERT text is emitted.
TEST_F(LogScannerAnsiIntegrationTest, Integration_AnsiTrailingZeros) {
    // File with trailing null bytes - findLastDataOffset must trim them
    auto file1 = createAnsiFile("app2_zeros.log", "WARNING: Low memory\nALERT\0\0\0");
    std::vector<fs::path> files = { file1 };
    
    std::ostringstream output;
    auto ansiStrategy = std::make_unique<SearchStrategyAnsi>(65536);
    
    LogScanner scanner(std::move(ansiStrategy), realScannerFactory, 65536);
    auto result = scanner.scan(files, "ALERT", output);
    
    EXPECT_EQ(result, LogScanner::Result::Found);
    EXPECT_EQ(output.str(), "ALERT");  // Trailing zeros trimmed
}

// Scenario "ANSI Stops At First Match"
// What: checks multi-file scan stops once first matching file is found.
// Why: avoids unnecessary I/O and preserves expected first-hit behavior.
// How: provide three files with match only in second and assert second-file output.
TEST_F(LogScannerAnsiIntegrationTest, Integration_AnsiMultipleFiles_StopsAtFirstMatch) {
    // File1: No match, File2: Match, File3: Should NOT be processed
    auto file1 = createAnsiFile("no_match.log", "INFO only");
    auto file2 = createAnsiFile("has_match.log", "ERROR: Found it");
    auto file3 = createAnsiFile("ignored.log", "Should not be read");
    
    std::vector<fs::path> files = { file1, file2, file3 };
    std::ostringstream output;
    auto ansiStrategy = std::make_unique<SearchStrategyAnsi>(65536);
    
    LogScanner scanner(std::move(ansiStrategy), realScannerFactory, 65536);
    auto result = scanner.scan(files, "ERROR", output);
    
    EXPECT_EQ(result, LogScanner::Result::Found);
    EXPECT_EQ(output.str(), "ERROR: Found it");
    // File3 was never processed - no side effects
}

// Scenario "ANSI Skips UTF-16 Input"
// What: verifies ANSI strategy ignores UTF-16 file and continues scanning others.
// Why: incompatible encoding must not produce false matches or decode errors.
// How: place UTF-16 file before ANSI file and assert result comes from ANSI file.
TEST_F(LogScannerAnsiIntegrationTest, Integration_AnsiUtf16FileSkipped) {
    // UTF-16 file should be rejected by isValidFile
    auto utf16File = createUtf16LeFile("unicode.log", L"ERROR in UTF-16");
    auto ansiFile = createAnsiFile("fallback.log", "ANSI content only");
    
    std::vector<fs::path> files = { utf16File, ansiFile };
    std::ostringstream output;
    auto ansiStrategy = std::make_unique<SearchStrategyAnsi>(65536);
    
    LogScanner scanner(std::move(ansiStrategy), realScannerFactory, 65536);
    auto result = scanner.scan(files, "ANSI", output);
    
    EXPECT_EQ(result, LogScanner::Result::Found);
    // Output should contain the ANSI content and may include debug messages about skipped files
    EXPECT_TRUE(output.str().find("ANSI content only") != std::string::npos);
}

// ============================================================================
// Edge Cases
// ============================================================================

// Scenario "ANSI Empty Files"
// What: confirms empty files produce NotFound without output.
// Why: scanner should handle empty sources gracefully.
// How: scan two empty files for absent pattern and assert NotFound + empty stream.
TEST_F(LogScannerAnsiIntegrationTest, Integration_AnsiEmptyFiles) {
    auto empty1 = createAnsiFile("empty1.log", "");
    auto empty2 = createAnsiFile("empty2.log", "");
    std::vector<fs::path> files = { empty1, empty2 };
    
    std::ostringstream output;
    auto ansiStrategy = std::make_unique<SearchStrategyAnsi>(65536);
    
    LogScanner scanner(std::move(ansiStrategy), realScannerFactory, 65536);
    auto result = scanner.scan(files, "NONEXISTENT", output);
    
    EXPECT_EQ(result, LogScanner::Result::NotFound);
    EXPECT_TRUE(output.str().empty());
}

// Scenario "ANSI Pattern Across Chunks"
// What: validates pattern detection when match spans chunk boundaries.
// Why: overlap logic is critical for correctness on large files/chunked reads.
// How: use small chunk size and assert full line extraction still succeeds.
TEST_F(LogScannerAnsiIntegrationTest, Integration_AnsiPatternSpanningChunks) {
    // Pattern crosses chunk boundary (10-byte chunks)
    auto file = createAnsiFile("chunk_boundary.log", "12345678ERROR6789012345");
    std::vector<fs::path> files = { file };
    
    std::ostringstream output;
    auto ansiStrategy = std::make_unique<SearchStrategyAnsi>(10);  // Small chunks!
    
    LogScanner scanner(std::move(ansiStrategy), realScannerFactory, 10);
    auto result = scanner.scan(files, "ERROR", output);
    
    EXPECT_EQ(result, LogScanner::Result::Found);
    EXPECT_EQ(output.str(), "12345678ERROR6789012345");  // Full line is printed
}
