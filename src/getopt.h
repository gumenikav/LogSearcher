#pragma once

#include <cstring>
#include <string>

/**
 * @brief Minimal GNU-like long option descriptor used by getopt_long.
 */
struct option {
    const char* name;
    int has_arg;
    int* flag;
    int val;
};

constexpr int no_argument = 0;
constexpr int required_argument = 1;
constexpr int optional_argument = 2;

inline char* optarg = nullptr;
inline int optind = 1;
inline int opterr = 1;
inline int optopt = 0;

/**
 * @brief Parse one GNU-style long option from argv.
 *
 * Supported forms are --name and --name=value. For required arguments,
 * the value can be passed either with '=' or as the next argv token.
 *
 * @param argc Number of argv entries.
 * @param argv Argument vector.
 * @param Unused short-options string, kept for compatibility.
 * @param longopts Null-terminated table of supported long options.
 * @param longindex Optional output index of the matched option.
 * @return Option value, 0 when option sets a flag, -1 when parsing ends,
 *         or '?' on parse error / unknown option.
 */
inline int getopt_long(int argc,
                       char* const argv[],
                       const char*,
                       const option* longopts,
                       int* longindex) {
    static std::string valueStorage;
    optarg = nullptr;

    if (optind >= argc) {
        return -1;
    }

    const char* current = argv[optind];
    if (current == nullptr) {
        return -1;
    }

    if (std::strcmp(current, "--") == 0) {
        ++optind;
        return -1;
    }

    if (std::strncmp(current, "--", 2) != 0) {
        return -1;
    }

    std::string token = current + 2;
    std::string value;
    const size_t equalPos = token.find('=');
    if (equalPos != std::string::npos) {
        value = token.substr(equalPos + 1);
        token = token.substr(0, equalPos);
    }

    for (int i = 0; longopts[i].name != nullptr; ++i) {
        if (token != longopts[i].name) {
            continue;
        }

        if (longindex != nullptr) {
            *longindex = i;
        }

        if (longopts[i].has_arg == required_argument) {
            if (!value.empty()) {
                valueStorage = value;
                optarg = const_cast<char*>(valueStorage.c_str());
            } else if (optind + 1 < argc) {
                ++optind;
                optarg = argv[optind];
            } else {
                ++optind;
                optopt = longopts[i].val;
                return '?';
            }
        } else if (longopts[i].has_arg == optional_argument && !value.empty()) {
            valueStorage = value;
            optarg = const_cast<char*>(valueStorage.c_str());
        }

        ++optind;

        if (longopts[i].flag != nullptr) {
            *longopts[i].flag = longopts[i].val;
            return 0;
        }

        return longopts[i].val;
    }

    ++optind;
    return '?';
}
