import os
import random
from pathlib import Path

import pytest

from logsearch_tester import LogGenerator, run_binary, run_binary_raw


BINARY_PATH = os.path.abspath(
    os.path.join(os.path.dirname(__file__), "..", "build", "logsearch.exe")
)


def _write_sparse_zero_file(path, size_bytes):
    """Create a sparse file logically filled with zeros up to size_bytes."""
    with open(path, "wb") as handle:
        if size_bytes > 0:
            handle.seek(size_bytes - 1)
            handle.write(b"\x00")


def _write_random_binary_file(path, size_bytes, seed):
    """Write deterministic pseudo-random binary payload for fuzz-like inputs."""
    rng = random.Random(seed)
    data = bytes(rng.getrandbits(8) for _ in range(size_bytes))
    path.write_bytes(data)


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
    """What: validates scanner behavior on empty and sparse-zero extreme inputs.

    Why: protects stability for degenerate files and very large logical sizes.

    How: builds parametrized zero/empty datasets and asserts not-found semantics.
    """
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


@pytest.mark.fuzz
@pytest.mark.parametrize("encoding", ["ansi", "utf16"])
def test_binary_garbage_fuzz_smoke(tmp_path, encoding, request):
    """What: fuzz-smoke test for random binary payloads in valid .log filenames.

    Why: ensures robustness against malformed/binary inputs and executable-like data.

    How: generates random corpora plus an MZ-prefixed file and checks no crash path.
    """
    attempts = request.config.getoption("--fuzz-attempts")
    assert attempts > 0, "--fuzz-attempts must be > 0"

    # Extremely unlikely to appear in random payloads.
    pattern = "FUZZ_NEVER_MATCH__MetaTrader_4_Server__" + ("X" * 80)

    for attempt in range(attempts):
        logs_dir = tmp_path / f"logs_{encoding}_{attempt}"
        logs_dir.mkdir(parents=True, exist_ok=True)
        seed = 10000 + attempt * 97 + (1 if encoding == "utf16" else 0)

        # Random binary corpus in valid log filenames so provider includes them.
        for day in range(1, 11):
            file_path = logs_dir / f"202601{day:02d}.log"
            # Mix odd/even sizes to stress UTF-16 validator boundaries.
            size = 257 + day * 31
            _write_random_binary_file(file_path, size_bytes=size, seed=seed * 100 + day)

        # Add executable-like signature in one file (MZ + random tail).
        exe_like = logs_dir / "20260120.log"
        mz_tail = bytes(random.Random(seed * 1000 + 20).getrandbits(8) for _ in range(1022))
        exe_like.write_bytes(b"MZ" + mz_tail)

        returncode, stdout = run_binary(
            binary_path=BINARY_PATH,
            dir_path=logs_dir,
            encoding=encoding,
            pattern=pattern,
            verbose=True,
        )

        # Robustness contract: no crashes; semantic result may be:
        # -1 (processed compatible files, no match) or -2 (all incompatible).
        assert returncode in (-1, -2), f"attempt={attempt}, encoding={encoding}, stdout={stdout!r}"
        assert pattern not in stdout, f"attempt={attempt}, encoding={encoding}"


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
    """What: verifies baseline match extraction for ANSI and UTF-16 variants.

    Why: this is the primary happy path for end-to-end search correctness.

    How: inserts known pattern at start/middle/end with BOM/no-BOM options.
    """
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
    "encoding, include_bom",
    [
        ("ansi", None),
        ("utf16", True),
        ("utf16", False),
    ],
    ids=["ansi", "utf16_with_bom", "utf16_without_bom"],
)
def test_multiple_matching_lines_returns_last(tmp_path, encoding, include_bom):
    """What: verifies extraction when a single file contains multiple matching lines.

    Why: backward search must return the most recent matching record, not the first one.

    How: writes one log file with three distinct lines containing the same pattern and
    asserts that stdout equals the third (last) line.
    """
    logs_dir = tmp_path / "logs"
    logs_dir.mkdir(parents=True, exist_ok=True)

    pattern = "Startup: MetaTrader 4 Server 4.00"
    matching_lines = [
        f"FIRST {pattern} line",
        f"SECOND {pattern} line",
        f"THIRD {pattern} line",
    ]
    noise_lines = [
        "INFO: heartbeat=ok",
        "WARN: reconnect attempt #2",
        "DEBUG: payload=7F00AA55",
        "TRACE: rotation checkpoint",
    ]

    content_lines = [
        noise_lines[0],
        matching_lines[0],
        noise_lines[1],
        matching_lines[1],
        noise_lines[2],
        matching_lines[2],
        noise_lines[3],
    ]
    content_text = "\r\n".join(content_lines) + "\r\n"
    file_path = logs_dir / "20260101.log"

    if encoding == "ansi":
        file_path.write_bytes(content_text.encode("latin-1"))
    else:
        encoded = content_text.encode("utf-16-le")
        if include_bom:
            encoded = b"\xFF\xFE" + encoded
        file_path.write_bytes(encoded)

    returncode, stdout = run_binary(
        binary_path=BINARY_PATH,
        dir_path=logs_dir,
        encoding=encoding,
        pattern=pattern,
        verbose=True,
    )

    assert returncode == 0
    assert stdout == matching_lines[-1]


@pytest.mark.parametrize(
    "encoding,line_ending",
    [
        ("ansi", "\n"),
        ("ansi", "\r\n"),
        ("utf16", "\n"),
        ("utf16", "\r\n"),
    ],
    ids=["ansi_lf", "ansi_crlf", "utf16_lf", "utf16_crlf"],
)
def test_line_endings_lf_and_crlf(tmp_path, encoding, line_ending):
    """What: validates record extraction for LF and CRLF line separators.

    Why: newline handling differences are a common source of cross-platform bugs.

    How: generates files with controlled line ending style and compares exact output.
    """
    logs_dir = tmp_path / "logs"
    logs_dir.mkdir(parents=True, exist_ok=True)

    pattern = "Startup: MetaTrader 4 Server 4.00"
    pattern_string = f"This is our test string prefix {pattern} This is our test string suffix"
    generator = LogGenerator(
        dir_path=logs_dir,
        filename="20260101.log",
        encoding=encoding,
        line_ending=line_ending,
    )
    generator.generate(
        max_size_bytes=10240,
        custom_pattern=pattern_string,
        pattern_pos="middle",
    )

    returncode, stdout = run_binary(
        binary_path=BINARY_PATH,
        dir_path=logs_dir,
        encoding=encoding,
        pattern=pattern,
        verbose=True,
    )

    assert returncode == 0
    assert stdout == pattern_string


# ========== ARGUMENT VALIDATION TESTS ==========

def test_argument_validation_missing_encoding(tmp_path):
    """What: checks CLI validation when required --encoding is omitted.

    Why: missing required arguments must fail fast with explicit diagnostics.

    How: invokes binary with raw args and asserts error code/message.
    """
    logs_dir = tmp_path / "logs"
    logs_dir.mkdir()
    
    returncode, stdout = run_binary_raw(
        binary_path=BINARY_PATH,
        args=["--dir", str(logs_dir), "--pattern", "test"],
        verbose=True,
    )
    
    assert returncode == -2
    assert "missing required argument: --encoding" in stdout.lower()


def test_argument_validation_invalid_encoding(tmp_path):
    """What: checks CLI validation for unsupported encoding values.

    Why: parser must reject invalid enum-like options deterministically.

    How: passes invalid value to --encoding and verifies -2 plus error text.
    """
    logs_dir = tmp_path / "logs"
    logs_dir.mkdir()
    
    returncode, stdout = run_binary_raw(
        binary_path=BINARY_PATH,
        args=["--encoding", "invalid", "--dir", str(logs_dir)],
        verbose=True,
    )
    
    assert returncode == -2
    assert "invalid encoding" in stdout.lower()


def test_argument_validation_unexpected_positional(tmp_path):
    """What: verifies rejection of unexpected positional CLI arguments.

    Why: strict argument contract prevents ambiguous invocation semantics.

    How: appends extra positional token and asserts parser error response.
    """
    logs_dir = tmp_path / "logs"
    logs_dir.mkdir()
    
    returncode, stdout = run_binary_raw(
        binary_path=BINARY_PATH,
        args=["--encoding", "ansi", "--dir", str(logs_dir), "extra_arg"],
        verbose=True,
    )
    
    assert returncode == -2
    assert "unexpected positional" in stdout.lower()


def test_argument_validation_invalid_flag(tmp_path):
    """What: verifies rejection of unknown option flags.

    Why: robust CLI should fail clearly on unsupported options.

    How: invokes binary with --unknown-flag and checks error status/message.
    """
    logs_dir = tmp_path / "logs"
    logs_dir.mkdir()
    
    returncode, stdout = run_binary_raw(
        binary_path=BINARY_PATH,
        args=["--encoding", "ansi", "--unknown-flag", "value"],
        verbose=True,
    )
    
    assert returncode == -2
    assert "invalid command" in stdout.lower()


def test_argument_validation_invalid_pattern_chunk_size(tmp_path):
    """What: checks CLI validation for invalid --pattern-chunk-size values.

    Why: performance tuning flags must fail fast on malformed input.

    How: passes zero MB and asserts -2 with a specific validation message.
    """
    logs_dir = tmp_path / "logs"
    logs_dir.mkdir()

    returncode, stdout = run_binary_raw(
        binary_path=BINARY_PATH,
        args=[
            "--encoding", "ansi",
            "--dir", str(logs_dir),
            "--pattern-chunk-size", "0",
        ],
        verbose=True,
    )

    assert returncode == -2
    assert "invalid value for --pattern-chunk-size" in stdout.lower()


def test_chunk_size_arguments_accept_valid_values(tmp_path):
    """What: verifies scanner accepts explicit chunk-size tuning arguments.

    Why: tests need deterministic runtime tuning through CLI options.

    How: runs a normal ANSI match using --pattern-chunk-size and --byte-chunk-size.
    """
    logs_dir = tmp_path / "logs"
    logs_dir.mkdir(parents=True, exist_ok=True)

    pattern = "Startup: MetaTrader 4 Server 4.00"
    expected_line = f"This is our test string prefix {pattern} This is our test string suffix"
    generator = LogGenerator(
        dir_path=logs_dir,
        filename="20260101.log",
        encoding="ansi",
    )
    generator.generate(
        max_size_bytes=4096,
        custom_pattern=expected_line,
        pattern_pos="middle",
    )

    returncode, stdout = run_binary_raw(
        binary_path=BINARY_PATH,
        args=[
            "--dir", str(logs_dir),
            "--encoding", "ansi",
            "--pattern", pattern,
            "--pattern-chunk-size", "1",
            "--byte-chunk-size", "64",
        ],
        verbose=True,
    )

    assert returncode == 0
    assert stdout == expected_line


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
    """What: verifies matching when files contain trailing zero padding.

    Why: real logs can include preallocated zero tails that must be ignored.

    How: generates parametrized files with pattern position and zero-tail size matrix.
    """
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
    """What: validates extraction from a file containing one very large logical line.

    Why: long-line workloads stress backward/forward boundary scans across big chunks.

    How: writes one-line files from 100B to 100MB with optional trailing zero tails.
    """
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
    """What: verifies file-order traversal across rotated daily logs.

    Why: scanner must continue through files and return first actual match.

    How: creates three dated files with match only in the middle one.
    """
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
    """What: validates directory-level error and edge handling.

    Why: operational failures (missing dir, file instead of dir, junk content) are common.

    How: parametrizes directory states and checks expected code/message semantics.
    """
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
    """What: checks behavior for Windows paths exceeding MAX_PATH constraints.

    Why: long-path failures should be handled predictably without crashes.

    How: attempts to create a >260-char path and validates graceful application error.
    """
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


@pytest.mark.parametrize(
    "param_encoding, real_encoding",
    [
        ("ansi", "utf16"),      # ANSI parameter + UTF-16 files! → -2 (all incompatible)
        ("utf16", "ansi"),      # UTF-16 parameter + ANSI files! → -2 (all incompatible)
        ("ansi", "mixed"),      # Mixed encodings in directory!
    ],
    ids=lambda param: f"param_{param[0]}_real_{param[1]}",
)
def test_encoding_mismatch(tmp_path, param_encoding, real_encoding):
    """What: validates behavior when runtime encoding parameter mismatches file encoding.

    Why: mixed or wrong encoding configuration is a frequent production misconfiguration.

    How: covers all-incompatible and mixed-compatibility datasets with expected codes.
    """
    logs_dir = tmp_path / "logs"
    logs_dir.mkdir()
    
    custom_pattern = "Startup: MetaTrader 4 Server 4.00"
    
    if real_encoding == "utf16":
        # Create single UTF-16 file WITH pattern, search with ANSI → ALL incompatible!
        generator = LogGenerator(logs_dir, "20260101.log", "utf16")
        generator.generate(
            max_size_bytes=10240,
            custom_pattern=custom_pattern,
            pattern_pos="middle",
        )
    elif real_encoding == "ansi":
        # Create single ANSI file WITH pattern, search with UTF-16 → ALL incompatible!
        generator = LogGenerator(logs_dir, "20260101.log", "ansi")
        generator.generate(
            max_size_bytes=10240,
            custom_pattern=custom_pattern,
            pattern_pos="middle",
        )
    elif real_encoding == "mixed":
        # Create mixed: UTF-16 with pattern (20260102) + ANSI without pattern (20260101)
        # When searching ANSI, UTF-16 file won't decode correctly, but ANSI file will be processed
        gen_utf16 = LogGenerator(logs_dir, "20260102.log", "utf16")
        gen_utf16.generate(
            max_size_bytes=5120,
            custom_pattern=custom_pattern,  # ← pattern is in UTF-16 file
            pattern_pos="middle",
        )
        gen_ansi = LogGenerator(logs_dir, "20260101.log", "ansi")
        gen_ansi.generate(
            max_size_bytes=5120,
            custom_pattern=None,  # ← no pattern in ANSI file
            pattern_pos="middle",
        )
    
    # Use mismatched encoding parameter
    returncode, stdout = run_binary(
        binary_path=BINARY_PATH,
        dir_path=logs_dir,
        encoding=param_encoding,  # ← Does NOT match file encoding!
        pattern=custom_pattern,
        verbose=True,
    )
    
    if real_encoding == "mixed":
        # Mixed: ANSI file is processed but has no pattern, UTF-16 file is skipped
        # → NotFound (-1)
        # Note: UTF-16 file will produce debug output like "20260102.log: encoding mismatch, skipping"
        assert returncode == -1, f"Expected not found (-1), got {returncode}"
        # stdout may contain debug messages about skipped files
        if "skipping" not in stdout:
            assert stdout == "", f"Expected empty output or skip messages, got: {stdout}"
    else:
        # Single file with ALL files incompatible → Error (-2)
        # (We don't check the error message text since it may be decoded incorrectly
        #  by the test harness depending on the encoding parameter)
        assert returncode == -2, f"Expected error/all incompatible (-2), got {returncode}"


def test_mixed_encodings_continue(tmp_path):
    """What: ensures scanner continues when encountering incompatible files.

    Why: mixed-encoding directories should degrade gracefully, not abort early.

    How: places match in compatible ANSI file and keeps UTF-16 file as skipped noise.
    """
    logs_dir = tmp_path / "logs"
    logs_dir.mkdir()
    
    custom_pattern = "STARTUP: MetaTrader 4 Server 4.00 FOUND"
    
    # File 1: ANSI with pattern
    gen_ansi = LogGenerator(logs_dir, "20260101.log", "ansi")
    gen_ansi.generate(
        max_size_bytes=5120,
        custom_pattern=custom_pattern,
        pattern_pos="middle",
    )
    
    # File 2: UTF-16 without pattern (will be skipped with debug message)
    gen_utf16 = LogGenerator(logs_dir, "20260102.log", "utf16")
    gen_utf16.generate(
        max_size_bytes=5120,
        custom_pattern=None,  # No pattern in UTF-16 file
        pattern_pos="middle",
    )
    
    # Search with ANSI parameter → should find pattern in file 1, skip file 2
    returncode, stdout = run_binary(
        binary_path=BINARY_PATH,
        dir_path=logs_dir,
        encoding="ansi",  # ← Only accepts ANSI
        pattern=custom_pattern,
        verbose=True,
        full_output=True,
    )
    
    # FOUND in ANSI file → returncode=0
    assert returncode == 0, f"Expected found (0), got {returncode}"
    # Output should contain the found pattern (and may have skip messages from UTF-16 file)
    assert custom_pattern in stdout, f"Expected pattern '{custom_pattern}' in output, got: {stdout}"


def test_mixed_encodings_ansi_search_no_ansi_files(tmp_path):
    """What: verifies error path when no file is compatible with selected encoding.

    Why: all-incompatible datasets represent configuration errors, not simple not-found.

    How: creates UTF-16-only logs and searches in ANSI mode.
    """
    logs_dir = tmp_path / "logs"
    logs_dir.mkdir()
    
    custom_pattern = "Startup: MetaTrader 4 Server 4.00"
    
    # Both files are UTF-16
    for i, filename in enumerate(["20260101.log", "20260102.log"], 1):
        gen = LogGenerator(logs_dir, filename, "utf16")
        gen.generate(
            max_size_bytes=5120,
            custom_pattern=custom_pattern,
            pattern_pos="middle",
        )
    
    # Search with ANSI → no compatible files
    returncode, stdout = run_binary(
        binary_path=BINARY_PATH,
        dir_path=logs_dir,
        encoding="ansi",  # ← But all files are UTF-16!
        pattern=custom_pattern,
        verbose=True,
    )
    
    # Should return error (-2) because no compatible files found
    assert returncode == -2, f"Expected error (-2), got {returncode}"
    # Output should contain error message or skip messages
    assert "compatible" in stdout.lower() or "skipping" in stdout.lower()


def test_mixed_encodings_pattern_in_utf16(tmp_path):
    """What: validates not-found when pattern exists only in incompatible files.

    Why: scanner must not report false positives from files it cannot decode.

    How: keeps compatible file without pattern and incompatible file with pattern.
    """
    logs_dir = tmp_path / "logs"
    logs_dir.mkdir()
    
    custom_pattern = "Startup: MetaTrader 4 Server 4.00"
    
    # File 1: ANSI without pattern
    gen_ansi = LogGenerator(logs_dir, "20260101.log", "ansi")
    gen_ansi.generate(max_size_bytes=5120, custom_pattern=None)
    
    # File 2: UTF-16 with pattern (incompatible with ANSI search)
    gen_utf16 = LogGenerator(logs_dir, "20260102.log", "utf16")
    gen_utf16.generate(
        max_size_bytes=5120,
        custom_pattern=custom_pattern,
        pattern_pos="middle",
    )
    
    # Search with ANSI
    returncode, stdout = run_binary(
        binary_path=BINARY_PATH,
        dir_path=logs_dir,
        encoding="ansi",  # ← pattern is in UTF-16 file!
        pattern=custom_pattern,
        verbose=True,
    )
    
    # NOT FOUND (-1) because pattern is only in incompatible file
    assert returncode == -1, f"Expected not found (-1), got {returncode}"
    # stdout may contain debug messages about skipped UTF-16 file
    if "skipping" not in stdout:
        assert stdout == "", f"Expected empty output or skip messages, got: {stdout}"


def test_mixed_encodings_multiple_compatible_files(tmp_path):
    """What: verifies successful match across multiple compatible files with skips.

    Why: realistic directories often mix compatible and incompatible logs over time.

    How: injects match in the latest compatible file while skipping UTF-16 noise.
    """
    logs_dir = tmp_path / "logs"
    logs_dir.mkdir()
    
    custom_pattern = "ROTATION SUCCESS: MetaTrader 4 Server 4.00"
    
    # File 1: ANSI without pattern
    gen1 = LogGenerator(logs_dir, "20260101.log", "ansi")
    gen1.generate(max_size_bytes=5120)
    
    # File 2: UTF-16 without pattern (skip)
    gen2 = LogGenerator(logs_dir, "20260102.log", "utf16")
    gen2.generate(max_size_bytes=5120)
    
    # File 3: ANSI with pattern (found!)
    gen3 = LogGenerator(logs_dir, "20260103.log", "ansi")
    gen3.generate(
        max_size_bytes=5120,
        custom_pattern=custom_pattern,
        pattern_pos="start",
    )
    
    returncode, stdout = run_binary(
        binary_path=BINARY_PATH,
        dir_path=logs_dir,
        encoding="ansi",
        pattern=custom_pattern,
        verbose=True,
        full_output=True,
    )
    
    assert returncode == 0
    assert custom_pattern == stdout

