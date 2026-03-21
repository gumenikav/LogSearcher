add_library(log_files_provider STATIC
    log_files_provider.cpp
)

add_library(mapped_file_scanner STATIC
    mapped_file_scanner.cpp
)

add_library(log_scanner STATIC
    log_scanner.cpp
)

add_library(search_strategy_ansi STATIC
    search_strategy_ansi.cpp
)

add_library(search_strategy_utf16le STATIC
    search_strategy_utf16le.cpp
)

target_include_directories(log_files_provider PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_include_directories(mapped_file_scanner PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_include_directories(log_scanner PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_include_directories(search_strategy_ansi PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_include_directories(search_strategy_utf16le PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

include(FetchContent)
FetchContent_Declare(
  googletest
  URL https://github.com/google/googletest/archive/refs/tags/v1.15.0.zip
)
FetchContent_MakeAvailable(googletest)

enable_testing()

add_executable(log_files_provider_test
    log_files_provider_test.cpp
)

target_link_libraries(log_files_provider_test
    PRIVATE
        log_files_provider
        GTest::gtest_main
)

add_executable(mapped_file_scanner_test
    mapped_file_scanner_test.cpp
)

target_link_libraries(mapped_file_scanner_test
    PRIVATE
        mapped_file_scanner
        GTest::gtest_main
)

add_executable(log_scanner_test
    log_scanner_test.cpp
)

add_executable(search_strategy_ansi_test
    search_strategy_ansi_test.cpp
)

add_executable(search_strategy_utf16le_test
    search_strategy_utf16le_test.cpp
)

add_executable(log_scanner_ansi_integration_test
    log_scanner_ansi_integration_test.cpp
)

target_link_libraries(log_scanner_test
    PRIVATE
        log_scanner
        mapped_file_scanner
        GTest::gtest_main
        GTest::gmock
)

target_link_libraries(search_strategy_ansi_test
    PRIVATE
        search_strategy_ansi
        mapped_file_scanner
        GTest::gtest_main
)

target_link_libraries(search_strategy_utf16le_test
    PRIVATE
    search_strategy_utf16le
        mapped_file_scanner
        GTest::gtest_main
)

target_link_libraries(log_scanner_ansi_integration_test
    PRIVATE
        log_scanner
        search_strategy_ansi
        mapped_file_scanner
        GTest::gtest_main
)

# Чтобы бинарник теста (и другие артефакты) оказался прямо в корне сборочного каталога build.
set_target_properties(log_files_provider_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}"
)
set_target_properties(log_files_provider PROPERTIES
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    ARCHIVE_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}"
    ARCHIVE_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
    ARCHIVE_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}"
    ARCHIVE_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}"
)


set_target_properties(mapped_file_scanner_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}"
)

set_target_properties(log_scanner_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}"
)

set_target_properties(search_strategy_ansi_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}"
)

set_target_properties(search_strategy_utf16le_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}"
)

set_target_properties(log_scanner_ansi_integration_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}"
)

include(GoogleTest)
gtest_discover_tests(log_files_provider_test)
gtest_discover_tests(mapped_file_scanner_test)
gtest_discover_tests(log_scanner_test)
gtest_discover_tests(search_strategy_ansi_test)
gtest_discover_tests(search_strategy_utf16le_test)
gtest_discover_tests(log_scanner_ansi_integration_test)

