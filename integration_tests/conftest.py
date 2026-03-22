import pytest


def pytest_addoption(parser):
    parser.addoption(
        "--run-slow",
        action="store_true",
        default=False,
        help="Run slow tests (large files, 10 GB+)",
    )


def pytest_configure(config):
    config.addinivalue_line("markers", "slow: mark test as slow (skipped by default)")


def pytest_collection_modifyitems(config, items):
    if config.getoption("--run-slow"):
        return
    skip_slow = pytest.mark.skip(reason="skipped by default — use --run-slow to enable")
    for item in items:
        if item.get_closest_marker("slow"):
            item.add_marker(skip_slow)
