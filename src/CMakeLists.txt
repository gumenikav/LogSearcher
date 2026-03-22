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

# NOTE: /EHa is required for _set_se_translator in main.cpp to translate
# Windows SEH exceptions into C++ exceptions (SEHException).
add_compile_options(/EHa)

set(STATIC_LIB_TARGETS
    log_files_provider
    mapped_file_scanner
    log_scanner
    search_strategy_ansi
    search_strategy_utf16le
)

foreach(target IN LISTS STATIC_LIB_TARGETS)
    target_include_directories(${target} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
endforeach()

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

add_executable(log_scanner_utf16le_integration_test
    log_scanner_utf16le_integration_test.cpp
)

add_executable(logsearch
    main.cpp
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

target_link_libraries(log_scanner_utf16le_integration_test
    PRIVATE
        log_scanner
        search_strategy_utf16le
        mapped_file_scanner
        GTest::gtest_main
)

target_link_libraries(logsearch
    PRIVATE
        log_files_provider
        log_scanner
        search_strategy_ansi
        search_strategy_utf16le
        mapped_file_scanner
)

# Put test binaries directly into the root of the build directory.
set(TEST_TARGETS
    log_files_provider_test
    mapped_file_scanner_test
    log_scanner_test
    search_strategy_ansi_test
    search_strategy_utf16le_test
    log_scanner_ansi_integration_test
    log_scanner_utf16le_integration_test
)

foreach(target IN LISTS TEST_TARGETS)
    set_target_properties(${target} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
        RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}"
        RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
        RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}"
        RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}"
    )
endforeach()

set_target_properties(logsearch PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}"
)

include(GoogleTest)
foreach(target IN LISTS TEST_TARGETS)
    gtest_discover_tests(${target})
endforeach()

