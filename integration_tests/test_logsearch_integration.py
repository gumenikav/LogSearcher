import os
from pathlib import Path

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
        pytest.param(
            {
                "name": "one_file_10gb_zeros",
                "files": [("20260101.log", ("zeros", 10_000_000_000))],
                "expected": -1,
            },
            marks=pytest.mark.slow,
        ),
    ],
    ids=lambda case: case["name"] if isinstance(case, dict) else case.values[0]["name"],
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


@pytest.mark.parametrize(
    "encoding, pattern_pos, tail_zeros_cnt",
    [
        # ANSI
        ("ansi", "start", 0),
        ("ansi", "middle", 1000),
        ("ansi", "end", 10000),
        # UTF-16
        ("utf16", "start", 0),
        ("utf16", "middle", 1000),
        ("utf16", "end", 10000),
        # Edge cases
        ("ansi", "end", 0),       # pattern at end, no trailing zeros
        ("utf16", "end", 50000),  # pattern at end, many trailing zeros
    ],
)
def test_tail_zeros(tmp_path, encoding, pattern_pos, tail_zeros_cnt):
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
        max_size_bytes=max(20480, tail_zeros_cnt + 4096),
        custom_pattern=custom_pattern,
        pattern_pos=pattern_pos,
        tail_zeros_cnt=tail_zeros_cnt,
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


def _make_single_line_file(path, encoding, line_size_bytes, tail_zeros_cnt, pattern) -> str:
    """Write a file with exactly one line: [BOM] + padding + pattern + CRLF + tail zeros.

    The padding fills the space before the pattern with 'A' characters so the total
    file size is approximately line_size_bytes. This exercises findDataStart scanning
    backward through a large run of data with no intermediate newlines.

    Returns the full expected line string (padding + pattern) that logsearch will output.
    """
    bom = b"\xFF\xFE" if encoding == "utf16" else b""
    if encoding == "utf16":
        pattern_line = (pattern + "\r\n").encode("utf-16-le")
        pad_unit = b"A\x00"
    else:
        pattern_line = (pattern + "\r\n").encode("latin-1")
        pad_unit = b"A"

    unit = len(pad_unit)
    content_size = line_size_bytes - len(bom) - tail_zeros_cnt
    pad_units = max(0, content_size - len(pattern_line)) // unit

    with open(path, "wb") as f:
        f.write(bom)
        f.write(pad_unit * pad_units)
        f.write(pattern_line)
        if tail_zeros_cnt > 0:
            f.write(b"\x00" * tail_zeros_cnt)

    return "A" * pad_units + pattern


@pytest.mark.parametrize(
    "encoding, line_size_bytes, tail_zeros_cnt, full_output",
    [
        # Small line
        ("ansi", 100, 0, True),
        ("utf16", 100, 0, True),
        # Medium — 1 MB
        ("ansi", 1024 * 1024, 1000, False),
        ("utf16", 1024 * 1024, 1000, False),
        # Large — 100 MB (skip full stdout print to keep output manageable)
        pytest.param("ansi", 100 * 1024 * 1024, 10000, False, marks=pytest.mark.slow),
        pytest.param("utf16", 100 * 1024 * 1024, 10000, False, marks=pytest.mark.slow),
    ],
)
def test_single_line(tmp_path, encoding, line_size_bytes, tail_zeros_cnt, full_output):
    logs_dir = tmp_path / "logs"
    logs_dir.mkdir(parents=True, exist_ok=True)

    custom_pattern = (
        "This is our test string prefix Startup: MetaTrader 4 Server 4.00 "
        "This is our test string suffix"
    )

    file_path = logs_dir / "20260101.log"
    expected = _make_single_line_file(file_path, encoding, line_size_bytes, tail_zeros_cnt, custom_pattern)

    returncode, stdout = run_binary(
        binary_path=BINARY_PATH,
        dir_path=logs_dir,
        encoding=encoding,
        pattern="Startup: MetaTrader 4 Server 4.00",
        verbose=True,
        full_output=full_output,
    )

    assert returncode == 0
    assert expected == stdout


@pytest.mark.parametrize("encoding", ["ansi", "utf16"])
def test_pattern_in_second_file(tmp_path, encoding):
    logs_dir = tmp_path / "logs"
    logs_dir.mkdir()

    custom_pattern = "ROTATION: Startup: MetaTrader 4 Server 4.00 SECOND_FILE"

    # File 1: 20260101.log — no pattern (very old file)
    generator1 = LogGenerator(logs_dir, "20260101.log", encoding)
    generator1.generate(max_size_bytes=10240)

    # File 2: 20260102.log — contains the pattern (old file)
    generator2 = LogGenerator(logs_dir, "20260102.log", encoding)
    generator2.generate(
        max_size_bytes=10240,
        custom_pattern=custom_pattern,
        pattern_pos="start",
    )

    # File 3: 20260103.log — no pattern (new file)
    generator3 = LogGenerator(logs_dir, "20260103.log", encoding)
    generator3.generate(max_size_bytes=10240)

    returncode, stdout = run_binary(
        binary_path=BINARY_PATH,
        dir_path=logs_dir,
        encoding=encoding,
        pattern="Startup: MetaTrader 4 Server 4.00",
        verbose=True,
        full_output=True,
    )

    assert returncode == 0
    assert custom_pattern == stdout  # found in the second file


@pytest.mark.parametrize(
    "case",
    [
        {
            "name": "dir_exists_but_empty",
            "kind": "empty_dir",
            "expected": -1,
        },
        {
            "name": "dir_missing",
            "kind": "missing_dir",
            "expected": -2,
            "error_contains": "Log directory does not exist:",
        },
        {
            "name": "path_is_file",
            "kind": "path_is_file",
            "expected": -2,
            "error_contains": "Path is not a directory:",
        },
        {
            "name": "dir_with_non_log_files",
            "kind": "junk_files",
            "expected": -1,
        },
    ],
    ids=lambda case: case["name"],
)
def test_logs_dir_problems(tmp_path, case):
    logs_path = tmp_path / "logs"

    if case["kind"] == "empty_dir":
        logs_path.mkdir(parents=True, exist_ok=True)
    elif case["kind"] == "missing_dir":
        # Intentionally do not create logs_path.
        pass
    elif case["kind"] == "path_is_file":
        logs_path.write_text("this is not a directory", encoding="latin-1")
    elif case["kind"] == "junk_files":
        logs_path.mkdir(parents=True, exist_ok=True)
        (logs_path / "note.txt").write_text("noise", encoding="latin-1")
        (logs_path / "20260101.bin").write_bytes(b"\x00\x01\x02")
        (logs_path / "server.log.bak").write_text("backup", encoding="latin-1")
    else:
        raise AssertionError(f"Unknown case kind: {case['kind']}")

    returncode, stdout = run_binary(
        binary_path=BINARY_PATH,
        dir_path=logs_path,
        encoding="ansi",
        pattern="Startup: MetaTrader 4 Server 4.00",
        verbose=True,
    )

    assert returncode == case["expected"]
    if case["expected"] == -2:
        assert stdout != ""
        assert case["error_contains"] in stdout
    else:
        assert stdout == ""


def test_logs_dir_very_long_path(tmp_path):
    # 300+ chars exceed Windows MAX_PATH=260
    long_name = "a" * 300
    long_path = tmp_path / long_name / "logs"
    
    # Try to create the directory; if Windows rejects it, that's the test!
    try:
        long_path.mkdir(parents=True, exist_ok=True)
        created = True
    except (FileNotFoundError, OSError):
        # Windows can't create paths > 260 chars without \\?\ prefix
        created = False

    assert not created, "Test setup should not be able to create a path longer than MAX_PATH on Windows"

    # Windows rejected the path; this is expected behavior for long paths
    # Verify that app also rejects it
    returncode, stdout = run_binary(
        binary_path=BINARY_PATH,
        dir_path=long_path,
        encoding="ansi",
        pattern="Startup: MetaTrader 4 Server 4.00",
        verbose=True,
    )
    # Should return error code
    assert returncode == -2
    assert "Log directory does not exist:" in stdout

