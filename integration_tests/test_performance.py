import os
from datetime import date, timedelta

import pytest

from logsearch_tester import run_binary_with_metrics


BINARY_PATH = os.path.abspath(
    os.path.join(os.path.dirname(__file__), "..", "build", "logsearch.exe")
)


def _write_sparse_zero_file(path, size_bytes):
    with open(path, "wb") as handle:
        if size_bytes > 0:
            handle.seek(size_bytes - 1)
            handle.write(b"\x00")


def _date_filename(index):
    base = date(2020, 1, 1)
    current = base + timedelta(days=index)
    return current.strftime("%Y%m%d") + ".log"


def _scenario_sizes(scenario):
    mib = 1024 * 1024
    gib = 1024 * mib

    if scenario == "20_files_500mb":
        return [500 * mib] * 20
    if scenario == "10_files_1gb":
        return [1 * gib] * 10
    if scenario == "1_file_10gb":
        return [10 * gib]
    if scenario == "mixed_sizes_10gb":
        return [4 * gib, 3 * gib, 2 * gib, 1 * gib]
    raise AssertionError(f"Unknown scenario: {scenario}")


@pytest.mark.performance
@pytest.mark.parametrize(
    "scenario",
    [
        "20_files_500mb",
        "10_files_1gb",
        "1_file_10gb",
        "mixed_sizes_10gb",
    ],
)
@pytest.mark.parametrize("pattern_chunk_size_mb", [1, 32, 64])
def test_performance_benchmark(tmp_path, scenario, pattern_chunk_size_mb, request):
    """What: benchmarks end-to-end scan latency for large sparse log datasets.

    Why: validates performance envelope for production-like total volumes (~10 GiB).

    How: creates scenario-specific sparse files and measures one full scan round
    for several pattern-search chunk sizes.
    """
    try:
        benchmark = request.getfixturevalue("benchmark")
    except pytest.FixtureLookupError:
        # pytest-benchmark plugin is optional in local environments.
        pytest.skip("pytest-benchmark plugin is not installed")

    logs_dir = tmp_path / "logs"
    logs_dir.mkdir(parents=True, exist_ok=True)

    sizes = _scenario_sizes(scenario)
    for i, size in enumerate(sizes):
        file_path = logs_dir / _date_filename(i)
        _write_sparse_zero_file(file_path, size)

    total_bytes = sum(sizes)
    mib = 1024 * 1024

    def _run_once():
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
        rounds=1,
        warmup_rounds=0,
    )

    # Perf scenarios are expected to scan and report "not found".
    assert returncode == -1, f"Unexpected code={returncode}, stdout={stdout!r}"
    assert stdout == ""

