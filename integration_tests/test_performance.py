import os
import random
from datetime import date, timedelta
from typing import Any

import pytest

from logsearch_tester import LogGenerator, run_binary_with_metrics


BINARY_PATH = os.path.abspath(
    os.path.join(os.path.dirname(__file__), "..", "build", "logsearch.exe")
)


def _write_realistic_log_file(path, size_bytes, seed):
    """Generate an ANSI log file with realistic line distribution and target size."""
    os.makedirs(path.parent, exist_ok=True)

    random.seed(seed)
    generator = LogGenerator(
        dir_path=path.parent,
        filename=path.name,
        encoding="ansi",
        line_ending="\r\n",
    )
    generator.generate_streaming(
        max_size_bytes=size_bytes,
        line_size_range=(120, 280),
    )


def _write_single_line_log_file(path, size_bytes, pattern, pattern_position):
    """Create a large single-line ANSI file with pattern at a controlled position."""
    if pattern_position not in ("start", "middle", "end"):
        raise ValueError("pattern_position must be one of: 'start', 'middle', 'end'")

    os.makedirs(path.parent, exist_ok=True)

    pattern_bytes = pattern.encode("latin-1")
    if len(pattern_bytes) > size_bytes:
        raise ValueError("pattern is larger than file size")

    payload_size = size_bytes - len(pattern_bytes)
    if pattern_position == "start":
        prefix_size = 0
    elif pattern_position == "middle":
        prefix_size = payload_size // 2
    else:
        prefix_size = payload_size
    suffix_size = payload_size - prefix_size

    fill_chunk = b"A" * (1024 * 1024)

    with open(path, "wb") as handle:
        remaining = prefix_size
        while remaining > 0:
            chunk = fill_chunk[:min(len(fill_chunk), remaining)]
            handle.write(chunk)
            remaining -= len(chunk)

        handle.write(pattern_bytes)

        remaining = suffix_size
        while remaining > 0:
            chunk = fill_chunk[:min(len(fill_chunk), remaining)]
            handle.write(chunk)
            remaining -= len(chunk)


def _date_filename(index):
    """Return deterministic YYYYMMDD.log name by offset from a fixed base date."""
    base = date(2020, 1, 1)
    current = base + timedelta(days=index)
    return current.strftime("%Y%m%d") + ".log"


def _scenario_sizes(scenario):
    """Map benchmark scenario id to a list of file sizes in bytes."""
    mib = 1024 * 1024
    gib = 1024 * mib

    if scenario == "20_files_50mb":
        return [50 * mib] * 20
    if scenario == "10_files_100mb":
        return [100 * mib] * 10
    if scenario == "1_file_1gb":
        return [1 * gib]
    if scenario == "mixed_sizes_1gb":
        return [400 * mib, 300 * mib, 200 * mib, 100 * mib]
    raise AssertionError(f"Unknown scenario: {scenario}")


def _require_benchmark_fixture(request) -> Any:
    """Return pytest-benchmark fixture or skip when plugin is unavailable."""
    try:
        return request.getfixturevalue("benchmark")
    except pytest.FixtureLookupError:
        pytest.skip("pytest-benchmark plugin is not installed")


@pytest.mark.performance
@pytest.mark.parametrize(
    "scenario",
    [
        "20_files_50mb",
        "10_files_100mb",
        "1_file_1gb",
        "mixed_sizes_1gb",
    ],
)
@pytest.mark.parametrize("pattern_chunk_size_mb", [2])
def test_performance_benchmark(tmp_path, scenario, pattern_chunk_size_mb, request):
    """What: benchmarks end-to-end scan latency on large log files filled with realistic text.

    Why: validates scanning cost on production-like volumes without relying on synthetic all-zero sparse data.

    How: creates scenario-specific ANSI log files using the log generator and measures one
    full scan round for several pattern-search chunk sizes. Only the minimal leftover tail
    that does not fit a complete line is zero-padded.
    """
    benchmark = _require_benchmark_fixture(request)

    logs_dir = tmp_path / "logs"
    logs_dir.mkdir(parents=True, exist_ok=True)

    sizes = _scenario_sizes(scenario)
    for i, size in enumerate(sizes):
        file_path = logs_dir / _date_filename(i)
        _write_realistic_log_file(file_path, size, seed=10_000 + i)

    total_bytes = sum(sizes)
    mib = 1024 * 1024
    performance_rounds = request.config.getoption("--performance-rounds")

    def _run_once():
        """Execute one full benchmark scan and collect telemetry metadata."""
        returncode, stdout, metrics = run_binary_with_metrics(
            binary_path=BINARY_PATH,
            dir_path=logs_dir,
            encoding="ansi",
            pattern="PERF_PATTERN_THAT_SHOULD_NOT_EXIST",
            extra_args=["--pattern-chunk-size", str(pattern_chunk_size_mb)],
        )
        elapsed = metrics["elapsed_sec"]
        peak_rss_mib = metrics["peak_rss_bytes"] / mib
        peak_wset_mib = metrics["peak_working_set_bytes"] / mib
        benchmark.extra_info["scenario"] = scenario
        benchmark.extra_info["pattern_chunk_size_mb"] = pattern_chunk_size_mb
        benchmark.extra_info["performance_rounds"] = performance_rounds
        benchmark.extra_info["files_count"] = len(sizes)
        benchmark.extra_info["total_size_gib"] = total_bytes / (1024 * mib)
        benchmark.extra_info["peak_rss_mib"] = round(peak_rss_mib, 2)
        benchmark.extra_info["peak_working_set_mib"] = round(peak_wset_mib, 2)
        benchmark.extra_info["psutil_used"] = metrics["psutil_used"]
        return returncode, stdout, elapsed

    # Single heavy run per scenario; benchmark still captures standardized output.
    returncode, stdout, elapsed = benchmark.pedantic(
        _run_once,
        iterations=1,
        rounds=performance_rounds,
        warmup_rounds=0,
    )

    # Perf scenarios are expected to scan and report "not found".
    assert returncode == -1, f"Unexpected code={returncode}, stdout={stdout!r}"
    assert stdout == ""


@pytest.mark.performance
@pytest.mark.parametrize("byte_chunk_size_mb", [16, 32])
def test_single_line_record_boundary_benchmark(tmp_path, byte_chunk_size_mb, request):
    """What: benchmarks record-boundary scanning on one huge single-line log.

    Why: isolates byte-boundary search cost without mixing in heavy stdout output
    or full-file backward pattern scan time.

    How: creates one 500 MB ANSI file with the pattern at the end of the only line,
    runs the binary in quiet mode, and measures end-to-end latency.
    """
    benchmark = _require_benchmark_fixture(request)

    logs_dir = tmp_path / "single_line_logs"
    logs_dir.mkdir(parents=True, exist_ok=True)

    log_path = logs_dir / "20260101.log"

    SINGLE_LINE_FILE_SIZE_BYTES = 500 * 1024 * 1024
    SINGLE_LINE_PATTERN = "PERF_SINGLE_LINE_PATTERN"

    _write_single_line_log_file(
        log_path,
        size_bytes=SINGLE_LINE_FILE_SIZE_BYTES,
        pattern=SINGLE_LINE_PATTERN,
        pattern_position="end",
    )

    performance_rounds = request.config.getoption("--performance-rounds")
    mib = 1024 * 1024

    def _run_once():
        """Execute one single-line benchmark run and attach metric extras."""
        returncode, stdout, metrics = run_binary_with_metrics(
            binary_path=BINARY_PATH,
            dir_path=logs_dir,
            encoding="ansi",
            pattern=SINGLE_LINE_PATTERN,
            extra_args=["--byte-chunk-size", str(byte_chunk_size_mb)],
        )
        benchmark.extra_info["pattern_position"] = "end"
        benchmark.extra_info["byte_chunk_size_mb"] = byte_chunk_size_mb
        benchmark.extra_info["file_size_mib"] = SINGLE_LINE_FILE_SIZE_BYTES / mib
        benchmark.extra_info["performance_rounds"] = performance_rounds
        benchmark.extra_info["peak_rss_mib"] = round(metrics["peak_rss_bytes"] / mib, 2)
        benchmark.extra_info["peak_working_set_mib"] = round(metrics["peak_working_set_bytes"] / mib, 2)
        benchmark.extra_info["psutil_used"] = metrics["psutil_used"]
        return returncode, stdout

    returncode, stdout = benchmark.pedantic(
        _run_once,
        iterations=1,
        rounds=performance_rounds,
        warmup_rounds=0,
    )

    assert returncode == 0, stdout
    assert stdout == ""

