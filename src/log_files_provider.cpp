#include "log_files_provider.h"
#include <algorithm>
#include <iostream>

LogFileProvider::LogFileProvider(std::filesystem::path logsDir)
    : logsDir_(std::move(logsDir)) {}

std::vector<std::filesystem::path> LogFileProvider::getFiles() const {
    std::vector<std::filesystem::path> logFiles;
    try {
        for (const auto& entry : std::filesystem::directory_iterator(logsDir_)) {
            if (entry.is_regular_file()) {
                std::string filename = entry.path().filename().string();
                if (isValidLogName(filename)) {
                    logFiles.push_back(entry.path());
                }
            }
        }
    } catch (const std::filesystem::filesystem_error&) {
        // Graceful degradation: return empty vector
        return {};
    }

    // Sort by date descending
    std::sort(logFiles.begin(), logFiles.end(), [this](const std::filesystem::path& a, const std::filesystem::path& b) {
        auto dateA = parseLogDate(a.filename().string());
        auto dateB = parseLogDate(b.filename().string());
        if (dateA && dateB) {
            return *dateA > *dateB;
        }
        return false; // If parsing fails, consider them equal (shouldn't happen for valid names)
    });

    return logFiles;
}

bool LogFileProvider::isValidLogName(std::string_view filename) const {
    if (filename.size() != 12) { // 8 digits + .log
        return false;
    }

    std::string suffix(filename.substr(8));
    for (auto& c : suffix) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    if (suffix != ".log") {
        return false;
    }

    // Check first 8 characters are digits
    for (size_t i = 0; i < 8; ++i) {
        if (!std::isdigit(static_cast<unsigned char>(filename[i]))) {
            return false;
        }
    }
    return true;
}

std::optional<int> LogFileProvider::parseLogDate(std::string_view filename) const {
    if (!isValidLogName(filename)) {
        return std::nullopt;
    }
    int year = (filename[0] - '0') * 1000 + (filename[1] - '0') * 100 + (filename[2] - '0') * 10 + (filename[3] - '0');
    int month = (filename[4] - '0') * 10 + (filename[5] - '0');
    int day = (filename[6] - '0') * 10 + (filename[7] - '0');

    if (month < 1 || month > 12 || day < 1 || day > 31) {
        return std::nullopt;
    }

    static const int daysInMonth[12] = {31,28,31,30,31,30,31,31,30,31,30,31};
    int maxDay = daysInMonth[month - 1];
    bool isLeap = (year % 4 == 0 && year % 100 != 0) || (year % 400 == 0);
    if (month == 2 && isLeap) {
        maxDay = 29;
    }
    if (day > maxDay) {
        return std::nullopt;
    }

    return year * 10000 + month * 100 + day;
}