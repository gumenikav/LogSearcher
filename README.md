# LogSearcher

LogSearcher is a Windows command-line utility that searches rotated daily log files and prints the latest full record containing a target pattern.

It is optimized for large files and large directories by using memory-mapped I/O and backward chunk scanning.

## 1. User Information

### What the utility does

- Scans a directory for files matching the strict name format `YYYYMMDD.log`.
- Sorts matching files by date in descending order (newest first).
- Searches records backward to find the most recent line containing the pattern.
- Supports two encodings:
  - `ansi`
  - `utf16` (UTF-16LE, with BOM or BOM-less heuristic)
- Prints the matched record to stdout.

### CLI arguments

- `--encoding` (required): `ansi` or `utf16`
- `--dir` (optional): path to log directory, default is `./logs`
- `--pattern` (optional): search pattern, default is `Startup: MetaTrader 4 Server 4.00`

### Exit codes

- `0`: pattern found, matched record printed to stdout
- `-1`: pattern not found, stdout is empty
- `-2`: error (invalid args, invalid directory, incompatible files only, runtime failure), error message printed to stdout

> **Note:** All output — both matched records and error messages — is written to stdout. Nothing is written to stderr.

### Usage examples

Build output binary path is typically `build/logsearch.exe`.

If your logs are already in `./logs` and contain the default pattern
`Startup: MetaTrader 4 Server 4.00`, you only need to pass `--encoding`.

```powershell
# Minimal run (uses defaults: --dir ./logs and default --pattern)
.\build\logsearch.exe --encoding ansi

# Same minimal flow for UTF-16LE logs in ./logs
.\build\logsearch.exe --encoding utf16

# If logs are in a different folder, use --dir and --encoding
.\build\logsearch.exe --dir .\my\logs\are\here --encoding ansi

# You need to add --pattern when searching for a non-default text
.\build\logsearch.exe --dir .\my\logs\are\here --pattern "ERROR" --encoding ansi
```

## 2. Build Instructions

### Platform limitations

- Windows only.
- Uses WinAPI memory mapping (`CreateFileW`, `CreateFileMappingW`, `MapViewOfFile`).

### Requirements

- CMake 3.15+
- MSVC toolchain: Visual Studio 2019 (v142) or Visual Studio 2022 (v143) with C++ build tools
- C++20 standard support (project is configured with `CMAKE_CXX_STANDARD 20`)
- Internet access for first configure step (GoogleTest is fetched by CMake FetchContent)

### Build steps

Use the provided script:

```powershell
.\build.bat
```

What it does:

1. Creates `build` directory if missing.
2. Runs CMake configure in Release mode.
3. Builds all targets including `logsearch.exe` and all C++ test binaries.

No separate build command for tests is required: tests are compiled automatically during the normal build.

Manual equivalent:

```powershell
mkdir build
cd build
cmake .. -DCMAKE_BUILD_TYPE=Release
cmake --build . --config Release
```

## 3. Main Components and Their Responsibilities

### Log file filtering and ordering

- Component: `LogFileProvider`
- Files:
  - `src/log_files_provider.h`
  - `src/log_files_provider.cpp`
- Responsibility:
  - Reads a directory.
  - Keeps only files that match `YYYYMMDD.log` format (8 digits + `.log`).
  - Does not filter files by real calendar validity.
  - Returns files sorted in descending date-like order parsed from the filename.

### Windows-only file scanner

- Component: `MappedFileScanner`
- Files:
  - `src/mapped_file_scanner.h`
  - `src/mapped_file_scanner.cpp`
- Responsibility:
  - Opens files with WinAPI.
  - Maps file ranges into memory (zero-copy access).
  - Provides backward/forward chunk reads.
  - Provides byte-level forward/backward search helpers.

### Search strategies

- Interface: `ISearchStrategy` (`src/search_strategy_i.h`)
- Implementations:
  - `SearchStrategyAnsi` (`src/search_strategy_ansi.h`, `src/search_strategy_ansi.cpp`)
  - `SearchStrategyUtf16Le` (`src/search_strategy_utf16le.h`, `src/search_strategy_utf16le.cpp`)
- Responsibility:
  - Encoding-specific file compatibility checks.
  - Pattern encoding into byte sequence.
  - Alignment rules (1-byte ANSI vs 2-byte UTF-16LE boundaries).
  - Record boundary detection (line start/end).
  - Output formatting/printing for raw record bytes.

### Log scanner orchestration

- Component: `LogScanner`
- Files:
  - `src/log_scanner.h`
  - `src/log_scanner.cpp`
- Responsibility:
  - Coordinates full scan pipeline across all candidate log files.
  - Applies selected strategy (`ansi` or `utf16`).
  - Performs backward pattern search (reverse Boyer-Moore-Horspool based matching).
  - Extracts and prints the exact matched record.
  - Maps internal outcomes to CLI exit code contract (`0`, `-1`, `-2`).

### CLI entry point

- Component: `main`
- File: `src/main.cpp`
- Responsibility:
  - Parses command-line arguments.
  - Validates inputs and directories.
  - Constructs strategy and scanner.
  - Executes scan and returns final process exit code.

## 4. Test Instructions

The project includes two test layers: C++ tests (GoogleTest) and Python integration/performance tests (pytest).

### A. C++ tests (GoogleTest)

Built test executables:

- `log_files_provider_test.exe`
- `mapped_file_scanner_test.exe`
- `log_scanner_test.exe`
- `search_strategy_ansi_test.exe`
- `search_strategy_utf16le_test.exe`
- `log_scanner_ansi_integration_test.exe`
- `log_scanner_utf16le_integration_test.exe`

Run all C++ tests with the script:

```powershell
.\run_tests.bat
```

Alternative via CTest (from `build` directory):

```powershell
ctest -C Release --output-on-failure
```

### B. Python integration, fuzz, and performance tests

Location: `integration_tests/`

Main coverage:

- End-to-end CLI behavior and argument validation
- ANSI and UTF-16 matching scenarios
- Edge cases: empty files, sparse/zero-tail files, mixed encodings, long records
- Optional fuzz tests
- Optional performance benchmarks

Install dependencies:

Python 3.8 or later is required.

```powershell
# Required
pip install pytest

# Optional: enables memory metrics in performance tests
pip install psutil

# Optional: required only for --performance-only benchmarks
pip install pytest-benchmark
```

Run default integration suite (slow/fuzz/performance skipped by default):

```powershell
pytest integration_tests
```

Run slow tests:

```powershell
pytest integration_tests --run-slow
```

Run fuzz tests:

```powershell
pytest integration_tests --run-fuzz --fuzz-attempts 5
```

Run only performance benchmarks:

```powershell
pytest integration_tests --performance-only --performance-rounds 3
```
