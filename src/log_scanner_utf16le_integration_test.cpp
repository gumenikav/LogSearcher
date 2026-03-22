#include "log_scanner.h"
#include "search_strategy_utf16le.h"
#include "mapped_file_scanner.h"
#include <gtest/gtest.h>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;

class LogScannerUtf16IntegrationTest : public ::testing::Test {
protected:
    fs::path tempDir_;

    LogScanner::ScannerFactory realScannerFactory = [](const fs::path& p) {
        return std::make_unique<MappedFileScanner>(p);
    };

    void SetUp() override {
        static int suiteCounter = 0;
        tempDir_ = fs::temp_directory_path() / "utf16_integration" / std::to_string(++suiteCounter);
        fs::create_directories(tempDir_);
    }

    void TearDown() override {
        fs::remove_all(tempDir_);
    }

    fs::path createUtf16LeFile(const std::string& name, const std::string& content) {
        fs::path filepath = tempDir_ / name;
        std::ofstream file(filepath, std::ios::binary);
        
        // BOM
        file.put(0xFF);
        file.put(0xFE);
        
        // UTF-16LE content
        for (char c : content) {
            file.put(static_cast<unsigned char>(c));
            file.put(0x00);
        }
        return filepath;
    }

    // UTF-16 without BOM (heuristic test)
    fs::path createUtf16LeNoBom(const std::string& name, const std::string& content) {
        fs::path filepath = tempDir_ / name;
        std::ofstream file(filepath, std::ios::binary);
        for (char c : content) {
            file.put(static_cast<unsigned char>(c));
            file.put(0x00);
        }
        return filepath;
    }

    fs::path createAnsiFile(const std::string& name, const std::string& content) {
        fs::path filepath = tempDir_ / name;
        std::ofstream file(filepath, std::ios::binary);
        file << content;
        return filepath;
    }

    std::string decodeUtf16LeOutput(const std::string& raw) {
        size_t start = 0;
        if (raw.size() >= 2 &&
            static_cast<unsigned char>(raw[0]) == 0xFF &&
            static_cast<unsigned char>(raw[1]) == 0xFE) {
            start = 2;
        }

        std::string decoded;
        decoded.reserve((raw.size() - start) / 2);

        for (size_t i = start; i + 1 < raw.size(); i += 2) {
            decoded.push_back(raw[i]);
        }

        return decoded;
    }
};

// ============================================================================
// UTF-16 Integration Tests
// ============================================================================

// Scenario "UTF-16LE Normal Match"
// What: verifies end-to-end scan on UTF-16LE file with a regular matching line.
// Why: confirms integration between LogScanner, UTF-16LE strategy, and mapped scanner.
// How: scan one UTF-16LE file containing ERROR line and assert extracted record.
TEST_F(LogScannerUtf16IntegrationTest, Integration_Utf16NormalMatch) {
    auto file1 = createUtf16LeFile("app1_utf16.log", "INFO: Startup\nERROR: Database failed\nDEBUG");
    std::vector<fs::path> files = { file1 };
    
    std::ostringstream output;
    auto utf16Strategy = std::make_unique<SearchStrategyUtf16Le>(65536);
    
    LogScanner scanner(std::move(utf16Strategy), realScannerFactory, 65536);
    auto result = scanner.scan(files, "ERROR", output);
    
    EXPECT_EQ(result, LogScanner::Result::Found);
    EXPECT_EQ(decodeUtf16LeOutput(output.str()), "ERROR: Database failed");
}

// Scenario "UTF-16LE Trailing Zero Pairs"
// What: validates trimming of trailing UTF-16 zero code units.
// Why: preallocated files may include null tails that should be ignored.
// How: append multiple 0x00 0x00 pairs after content and assert ALERT record extraction.
TEST_F(LogScannerUtf16IntegrationTest, Integration_Utf16TrailingZeros) {
    auto file1 = createUtf16LeFile("app2_zeros.log", "WARNING\nALERT");
    // Add trailing null pairs
    {
        std::ofstream file((tempDir_ / "app2_zeros.log"), std::ios::binary | std::ios::app);
        for (int i = 0; i < 10; ++i) {
            file.put(0x00);
            file.put(0x00);
        }
    }
    
    std::vector<fs::path> files = { tempDir_ / "app2_zeros.log" };
    std::ostringstream output;
    auto utf16Strategy = std::make_unique<SearchStrategyUtf16Le>(65536);
    
    LogScanner scanner(std::move(utf16Strategy), realScannerFactory, 65536);
    auto result = scanner.scan(files, "ALERT", output);
    
    EXPECT_EQ(result, LogScanner::Result::Found);
    EXPECT_EQ(decodeUtf16LeOutput(output.str()), "ALERT");
}

// Scenario "UTF-16LE Odd Zero Tail"
// What: validates end-to-end search when UTF-16LE file ends with a single dangling 0x00.
// Why: tail zero count is not guaranteed to be even under partial writes.
// How: append one 0x00 byte and verify scanner still finds ERROR line.
TEST_F(LogScannerUtf16IntegrationTest, Integration_Utf16OddZeroTail) {
    auto file = createUtf16LeFile("odd_tail.log", "INFO\nERROR: odd zero tail");
    {
        std::ofstream append(file, std::ios::binary | std::ios::app);
        append.put(0x00);
    }

    std::vector<fs::path> files = { file };
    std::ostringstream output;
    auto utf16Strategy = std::make_unique<SearchStrategyUtf16Le>(65536);

    LogScanner scanner(std::move(utf16Strategy), realScannerFactory, 65536);
    auto result = scanner.scan(files, "ERROR", output);

    EXPECT_EQ(result, LogScanner::Result::Found);
    EXPECT_TRUE(decodeUtf16LeOutput(output.str()).find("ERROR: odd zero tail") != std::string::npos);
}

// Scenario "UTF-16LE Stops At First Match"
// What: checks first-match short-circuit behavior across multiple UTF-16LE files.
// Why: prevents unnecessary scanning after successful hit.
// How: provide three files with match in second and assert second-file result.
TEST_F(LogScannerUtf16IntegrationTest, Integration_Utf16MultipleFiles_FirstMatch) {
    auto file1 = createUtf16LeFile("no_match.log", "INFO only");
    auto file2 = createUtf16LeFile("match.log", "ERROR: Found it");
    auto file3 = createUtf16LeFile("ignored.log", "Later match");
    
    std::vector<fs::path> files = { file1, file2, file3 };
    std::ostringstream output;
    auto utf16Strategy = std::make_unique<SearchStrategyUtf16Le>(65536);
    
    LogScanner scanner(std::move(utf16Strategy), realScannerFactory, 65536);
    auto result = scanner.scan(files, "ERROR", output);
    
    EXPECT_EQ(result, LogScanner::Result::Found);
    EXPECT_EQ(decodeUtf16LeOutput(output.str()), "ERROR: Found it");
}

// Scenario "UTF-16LE Non-Match Then Match"
// What: validates that scanner continues when early file does not contain pattern.
// Why: ensures sequential search across file list still finds later valid match.
// How: scan two UTF-16LE files, first without ERROR and second with ERROR.
TEST_F(LogScannerUtf16IntegrationTest, Integration_Utf16AnsiFileSkipped) {
    auto ansiFile = createAnsiFile("ansi.log", "ANSI content");
    auto utf16File = createUtf16LeFile("utf16.log", "ERROR: UTF-16 content");
    
    std::vector<fs::path> files = { ansiFile, utf16File };
    std::ostringstream output;
    auto utf16Strategy = std::make_unique<SearchStrategyUtf16Le>(65536);
    
    LogScanner scanner(std::move(utf16Strategy), realScannerFactory, 65536);
    auto result = scanner.scan(files, "ERROR", output);
    
    EXPECT_EQ(result, LogScanner::Result::Found);
    // Output should contain the UTF-16 content (may have debug messages from skipped ANSI files)
    std::string decoded = decodeUtf16LeOutput(output.str());
    EXPECT_TRUE(decoded.find("ERROR: UTF-16 content") != std::string::npos);
}

// Scenario "UTF-16LE Without BOM"
// What: verifies heuristic acceptance of BOM-less UTF-16LE input.
// Why: some producers omit BOM but still store valid UTF-16LE content.
// How: create LE-paired file without BOM and assert search finds ERROR.
TEST_F(LogScannerUtf16IntegrationTest, Integration_Utf16NoBom_Heuristic) {
    auto file = createUtf16LeNoBom("no_bom.log", "ERROR: No BOM detected by heuristic");
    std::vector<fs::path> files = { file };
    
    std::ostringstream output;
    auto utf16Strategy = std::make_unique<SearchStrategyUtf16Le>(65536);
    
    LogScanner scanner(std::move(utf16Strategy), realScannerFactory, 65536);
    auto result = scanner.scan(files, "ERROR", output);
    
    EXPECT_EQ(result, LogScanner::Result::Found);
}

// Scenario "UTF-16LE Pattern Across Chunks"
// What: checks pattern detection with small chunk size and cross-boundary match.
// Why: overlap/alignment logic must preserve correctness for chunked processing.
// How: run scan with tiny chunk size and assert Found for boundary-spanning ERROR.
TEST_F(LogScannerUtf16IntegrationTest, Integration_Utf16SmallChunks_PatternBoundary) {
    auto file = createUtf16LeFile("small_chunks.log", "123456789012345ERROR6789012345");
    std::vector<fs::path> files = { file };
    
    std::ostringstream output;
    auto utf16Strategy = std::make_unique<SearchStrategyUtf16Le>(20); // Small chunks!
    
    LogScanner scanner(std::move(utf16Strategy), realScannerFactory, 20);
    auto result = scanner.scan(files, "ERROR", output);
    
    EXPECT_EQ(result, LogScanner::Result::Found);
    // Full extracted line regardless of chunk boundaries
}
