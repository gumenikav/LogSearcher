#include <gtest/gtest.h>
#include <filesystem>
#include <vector>
#include <string>
#include <fstream>
#include <chrono>
#include "log_files_provider.h"

namespace fs = std::filesystem;

// Test fixture for temporary filesystem setup
class LogFileProviderTest : public ::testing::Test {
protected:
    // Sets up a unique temporary directory before each test
    void SetUp() override;
    
    // Removes the temporary directory and all contents after each test
    void TearDown() override;
    
    // Creates empty files with the given names in the temporary directory
    void CreateDummyFiles(const std::vector<std::string>& filenames) const;
    
    // Converts a vector of paths into file name strings for easier assertions
    std::vector<std::string> GetFileNames(const std::vector<std::filesystem::path>& paths) const;

    std::filesystem::path tempDir_;
};

void LogFileProviderTest::SetUp() {
    tempDir_ = std::filesystem::temp_directory_path() / "log_test_" / std::to_string(std::chrono::system_clock::now().time_since_epoch().count());
    std::filesystem::create_directories(tempDir_);
}

void LogFileProviderTest::TearDown() {
    std::filesystem::remove_all(tempDir_);
}

void LogFileProviderTest::CreateDummyFiles(const std::vector<std::string>& filenames) const {
    for (const auto& filename : filenames) {
        std::ofstream file(tempDir_ / filename);
    }
}

std::vector<std::string> LogFileProviderTest::GetFileNames(const std::vector<std::filesystem::path>& paths) const {
    std::vector<std::string> names;
    for (const auto& path : paths) {
        names.emplace_back(path.filename().string());
    }
    return names;
}

// 1. Scenario "Ideal Logger"
// What: verifies correct descending sorting by date for valid YYYYMMDD.log files
// Why: ensures system prioritizes newest logs first as required by the provider contract
// How: create three valid log files in shuffled order and assert sorted output is newest-first
TEST_F(LogFileProviderTest, IdealLoggerSortsDescending) {
    CreateDummyFiles({"20260301.log", "20260315.log", "20260310.log"});
    
    LogFileProvider provider(tempDir_);
    auto result = GetFileNames(provider.getFiles());
    
    std::vector<std::string> expected = {"20260315.log", "20260310.log", "20260301.log"};
    EXPECT_EQ(result, expected);
}

// 2. Scenario "Noise Pollution"
// What: ensures non-matching filenames are ignored and exactly valid logs are selected
// Why: the provider must filter out arbitrary files and extensions to avoid false positives
// How: create a mix of valid and invalid names, expect only the valid name in result
TEST_F(LogFileProviderTest, NoisePollutionIgnoresInvalidFiles) {
    CreateDummyFiles({
        "20260315.log", 
        "20260315.txt", 
        "backup_20260315.log", 
        "20260315.log.bak", 
        "random.exe"
    });
    
    LogFileProvider provider(tempDir_);
    auto result = GetFileNames(provider.getFiles());
    
    std::vector<std::string> expected = {"20260315.log"};
    EXPECT_EQ(result, expected);
}

// 3. Scenario "Date Boundaries"
// What: checks sorting with edge date boundaries across year-change and long history
// Why: ensure chronological comparison works for old dates and the current date range
// How: create earliest, boundary, and latest logs; expect ordering newest->oldest
TEST_F(LogFileProviderTest, DateBoundariesSortedCorrectly) {
    CreateDummyFiles({"19991231.log", "20000101.log", "20260320.log"});
    
    LogFileProvider provider(tempDir_);
    auto result = GetFileNames(provider.getFiles());
    
    std::vector<std::string> expected = {"20260320.log", "20000101.log", "19991231.log"};
    EXPECT_EQ(result, expected);
}

// 4. Scenario "Emptiness"
// What: validates behavior when log directory exists but contains no files
// Why: provider should return empty list instead of error or non-empty value
// How: create empty temp directory and assert getFiles() returns empty
TEST_F(LogFileProviderTest, EmptinessReturnsEmptyVector) {
    // Directory exists but no files in it
    LogFileProvider provider(tempDir_);
    EXPECT_TRUE(provider.getFiles().empty());
}

// 5. Scenario "Format Spoofing" (Edge case)
// What: catches invalid filename formats that could mimic acceptable names
// Why: strict format match must reject non-YYYYMMDD + .log patterns
// How: create malformed names with wrong digit count and letters, assert no matches
TEST_F(LogFileProviderTest, FormatSpoofingIsIgnored) {
    CreateDummyFiles({
        "123456789.log", // 9 digits
        "2026031A.log",  // letter instead of digit
        "202603.log"     // 6 digits
    });
    
    LogFileProvider provider(tempDir_);
    EXPECT_TRUE(provider.getFiles().empty());
}

// 6. Scenario "Windows Case Insensitive Extension" (Edge case)
// What: validates that .log extension matching is case-insensitive
// Why: Windows filesystem extensions may come in mixed casing and should be accepted
// How: create files with .LOG and .Log, assert both are returned sorted by date
TEST_F(LogFileProviderTest, WindowsCaseInsensitiveExtension) {
    CreateDummyFiles({"20260315.LOG", "20260316.Log"});
    
    LogFileProvider provider(tempDir_);
    auto result = GetFileNames(provider.getFiles());
    
    std::vector<std::string> expected = {"20260316.Log", "20260315.LOG"};
    EXPECT_EQ(result, expected);
}

// 7. Scenario "Missing Directory" (Error Handling)
// What: ensures missing input directory doesn't throw and returns empty result
// Why: robust behavior for unavailable log paths is required in production
// How: use a non-existent subdirectory and verify getFiles() returns empty without exception
TEST_F(LogFileProviderTest, MissingDirectoryHandlesGracefully) {
    fs::path missingDir = tempDir_ / "DoesNotExist";
    LogFileProvider provider(missingDir);
    
    // Expect no exception and an empty file list.
    EXPECT_NO_THROW({
        EXPECT_TRUE(provider.getFiles().empty());
    });
}