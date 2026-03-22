import os

from logsearch_tester import LogGenerator, run_binary


BINARY_PATH = os.path.abspath(
    os.path.join(os.path.dirname(__file__), "..", "build", "logsearch.exe")
)


def test_ansi_simple_match(tmp_path):
    logs_dir = tmp_path / "logs"
    logs_dir.mkdir(parents=True, exist_ok=True)

    custom_pattern = (
        "This is our test string prefix Startup: MetaTrader 4 Server 4.00 "
        "This is our test string suffix"
    )

    generator = LogGenerator(
        dir_path=logs_dir,
        filename="20260101.log",
        encoding="ansi",
    )
    generator.generate(
        max_size_bytes=10240,
        custom_pattern=custom_pattern,
    )

    returncode, stdout_bytes = run_binary(
        binary_path=BINARY_PATH,
        dir_path=logs_dir,
        encoding="ansi",
        pattern="Startup: MetaTrader 4 Server 4.00",
        verbose=True,
        full_output=True,
    )

    assert returncode == 0
    assert custom_pattern.encode("latin-1") in stdout_bytes
