import pytest


def pytest_addoption(parser):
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


def pytest_configure(config):
    config.addinivalue_line("markers", "slow: mark test as slow (skipped by default)")
    config.addinivalue_line("markers", "fuzz: mark test as fuzz (skipped by default)")


def pytest_collection_modifyitems(config, items):
    run_slow = config.getoption("--run-slow")
    run_fuzz = config.getoption("--run-fuzz")
    fuzz_only = config.getoption("--fuzz-only")

    skip_slow = pytest.mark.skip(reason="skipped by default — use --run-slow to enable")
    skip_fuzz = pytest.mark.skip(reason="skipped by default — use --run-fuzz to enable")
    skip_not_fuzz = pytest.mark.skip(reason="skipped by --fuzz-only (non-fuzz test)")

    for item in items:
        is_fuzz = item.get_closest_marker("fuzz") is not None
        is_slow = item.get_closest_marker("slow") is not None

        if fuzz_only and not is_fuzz:
            item.add_marker(skip_not_fuzz)
            continue

        if is_fuzz and not (run_fuzz or fuzz_only):
            item.add_marker(skip_fuzz)

        if is_slow and not run_slow:
            item.add_marker(skip_slow)
