import os

import pytest

from logsearch_tester import LogGenerator, run_binary


BINARY_PATH = os.path.abspath(
    os.path.join(os.path.dirname(__file__), "..", "build", "logsearch.exe")
)


@pytest.mark.parametrize("encoding", ["ansi", "utf16"])
def test_simple_match(tmp_path, encoding):
    logs_dir = tmp_path / "logs"
    logs_dir.mkdir(parents=True, exist_ok=True)

    custom_pattern = (
        "This is our test string prefix Startup: MetaTrader 4 Server 4.00 "
        "This is our test string suffix"
    )

    generator = LogGenerator(
        dir_path=logs_dir,
        filename="20260101.log",
        encoding=encoding,
    )
    generator.generate(
        max_size_bytes=10240,
        custom_pattern=custom_pattern,
    )

    returncode, stdout = run_binary(
        binary_path=BINARY_PATH,
        dir_path=logs_dir,
        encoding=encoding,
        pattern="Startup: MetaTrader 4 Server 4.00",
        verbose=True,
        full_output=True,
    )

    assert returncode == 0
    assert custom_pattern == stdout
