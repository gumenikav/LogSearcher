import os

import pytest

from logsearch_tester import LogGenerator, run_binary


BINARY_PATH = os.path.abspath(
    os.path.join(os.path.dirname(__file__), "..", "build", "logsearch.exe")
)


def _write_sparse_zero_file(path, size_bytes):
    with open(path, "wb") as handle:
        if size_bytes > 0:
            handle.seek(size_bytes - 1)
            handle.write(b"\x00")


@pytest.mark.parametrize(
    "case",
    [
        {
            "name": "empty_file",
            "files": [("20260101.log", "")],
            "expected": -1,
        },
        {
            "name": "two_empty_files",
            "files": [("20260101.log", ""), ("20260102.log", "")],
            "expected": -1,
        },
        {
            "name": "two_files_10kb_zeros",
            "files": [
                ("20260101.log", ("zeros", 10240)),
                ("20260102.log", ("zeros", 10240)),
            ],
            "expected": -1,
        },
        {
            "name": "one_file_10gb_zeros",
            "files": [("20260101.log", ("zeros", 10_000_000_000))],
            "expected": -1,
        },
    ],
    ids=lambda case: case["name"],
)
def test_extreme_cases(tmp_path, case):
    logs_dir = tmp_path / "logs"
    logs_dir.mkdir(parents=True, exist_ok=True)

    for filename, content in case["files"]:
        file_path = logs_dir / filename
        if isinstance(content, tuple) and content[0] == "zeros":
            _write_sparse_zero_file(file_path, content[1])
        elif isinstance(content, str):
            file_path.write_text(content, encoding="latin-1")
        else:
            file_path.write_bytes(content)

    returncode, stdout = run_binary(
        binary_path=BINARY_PATH,
        dir_path=logs_dir,
        encoding="ansi",
        pattern="NONEXISTENT",
        verbose=True,
    )

    assert returncode == case["expected"]
    assert stdout == ""


@pytest.mark.parametrize(
    "encoding, pattern_pos, include_bom",
    [
        # ANSI — no BOM
        ("ansi", "start", None),
        ("ansi", "middle", None),
        ("ansi", "end", None),
        # UTF-16 with BOM
        ("utf16", "start", True),
        ("utf16", "middle", True),
        ("utf16", "end", True),
        # UTF-16 without BOM (heuristic detection)
        ("utf16", "start", False),
        ("utf16", "middle", False),
        ("utf16", "end", False),
    ],
)
def test_simple_match(tmp_path, encoding, pattern_pos, include_bom):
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
        pattern_pos=pattern_pos,
        include_bom=include_bom,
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
