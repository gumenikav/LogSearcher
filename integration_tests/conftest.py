import pytest


def pytest_addoption(parser):
    """Register custom command-line options for test selection and tuning."""
    parser.addoption(
        "--run-slow",
        action="store_true",
        default=False,
        help="Run slow tests (large files, 10 GB+)",
    )
    parser.addoption(
        "--run-fuzz",
        action="store_true",
        default=False,
        help="Run fuzz tests (skipped by default)",
    )
    parser.addoption(
        "--fuzz-only",
        action="store_true",
        default=False,
        help="Run only fuzz tests",
    )
    parser.addoption(
        "--fuzz-attempts",
        action="store",
        type=int,
        default=3,
        help="Number of attempts per fuzz test (default: 3)",
    )
    parser.addoption(
        "--performance-only",
        action="store_true",
        default=False,
        help="Run only performance tests",
    )
    parser.addoption(
        "--performance-rounds",
        action="store",
        type=int,
        default=1,
        help="Number of pytest-benchmark rounds for performance tests (default: 1)",
    )


def pytest_configure(config):
    """Register custom markers used by this test suite."""
    config.addinivalue_line("markers", "slow: mark test as slow (skipped by default)")
    config.addinivalue_line("markers", "fuzz: mark test as fuzz (skipped by default)")
    config.addinivalue_line("markers", "performance: mark test as performance benchmark (skipped by default)")


def pytest_runtest_setup(item):
    """Validate CLI option combinations before each test is executed."""
    if item.config.getoption("--fuzz-attempts") <= 0:
        raise pytest.UsageError("--fuzz-attempts must be > 0")

    if item.config.getoption("--performance-rounds") <= 0:
        raise pytest.UsageError("--performance-rounds must be > 0")

    if item.config.getoption("--fuzz-only") and item.config.getoption("--performance-only"):
        raise pytest.UsageError("--fuzz-only and --performance-only cannot be used together")


def pytest_collection_modifyitems(config, items):
    """Apply marker-based skipping rules according to CLI options."""
    run_slow = config.getoption("--run-slow")
    run_fuzz = config.getoption("--run-fuzz")
    fuzz_only = config.getoption("--fuzz-only")
    performance_only = config.getoption("--performance-only")

    skip_slow = pytest.mark.skip(reason="skipped by default — use --run-slow to enable")
    skip_fuzz = pytest.mark.skip(reason="skipped by default — use --run-fuzz to enable")
    skip_not_fuzz = pytest.mark.skip(reason="skipped by --fuzz-only (non-fuzz test)")
    skip_perf = pytest.mark.skip(reason="skipped by default — use --performance-only to run")
    skip_not_perf = pytest.mark.skip(reason="skipped by --performance-only (non-performance test)")

    if fuzz_only and performance_only:
        raise pytest.UsageError("--fuzz-only and --performance-only cannot be used together")

    for item in items:
        is_fuzz = item.get_closest_marker("fuzz") is not None
        is_slow = item.get_closest_marker("slow") is not None
        is_performance = item.get_closest_marker("performance") is not None

        if performance_only and not is_performance:
            item.add_marker(skip_not_perf)
            continue

        if fuzz_only and not is_fuzz:
            item.add_marker(skip_not_fuzz)
            continue

        if is_performance and not performance_only:
            item.add_marker(skip_perf)

        if is_fuzz and not (run_fuzz or fuzz_only):
            item.add_marker(skip_fuzz)

        if is_slow and not run_slow:
            item.add_marker(skip_slow)
