import os
import random
import subprocess
import ctypes
import time
import threading

try:
    import psutil  # type: ignore
except Exception:  # pragma: no cover - optional dependency in test env
    psutil = None


class LogGenerator:
    def __init__(self, dir_path, filename, encoding, include_bom=True, line_ending="\r\n"):
        """Initialize log generator parameters and validate encoding/newline options."""
        self.dir_path = os.fspath(dir_path)
        self.filename = filename
        self.encoding = encoding
        self.include_bom = include_bom
        self.line_ending = line_ending
        if self.encoding not in ("ansi", "utf16"):
            raise ValueError("encoding must be 'ansi' or 'utf16'")
        if self.line_ending not in ("\n", "\r\n", "\r"):
            raise ValueError("line_ending must be one of: '\\n', '\\r\\n', '\\r'")

    @property
    def file_path(self):
        """Return absolute path to the target log file."""
        return os.path.join(self.dir_path, self.filename)

    def _encode(self, text):
        """Encode text according to configured log encoding."""
        if self.encoding == "ansi":
            return text.encode("latin-1", errors="replace")
        return text.encode("utf-16-le")

    def _regular_line_bytes(self, line_num, line_size_range):
        """Build one regular log line padded to a randomized target size."""
        min_size, max_size = line_size_range
        prefix = f"{line_num} {self.filename}: This is line {line_num}, payload "
        base_line = prefix + "======" + self.line_ending
        base_bytes = self._encode(base_line)

        if len(base_bytes) > max_size:
            return base_bytes

        target_size = random.randint(min_size, max_size)
        if self.encoding == "utf16" and target_size % 2 != 0:
            target_size -= 1
        if target_size < len(base_bytes):
            target_size = len(base_bytes)

        step = 1 if self.encoding == "ansi" else 2
        extra_bytes = target_size - len(base_bytes)
        extra_eq = extra_bytes // step

        line = prefix + ("=" * extra_eq) + self.line_ending
        return self._encode(line)

    def _pattern_line_bytes(self, line_num, custom_pattern):
        """Build one log line containing the requested pattern payload."""
        line = custom_pattern + self.line_ending
        return self._encode(line)

    def generate_streaming(self, max_size_bytes, line_size_range=(100, 512), include_bom=None):
        """Generate log content incrementally until file size budget is reached."""
        os.makedirs(self.dir_path, exist_ok=True)
        if include_bom is not None:
            self.include_bom = include_bom

        bom_size = 2 if self.encoding == "utf16" and self.include_bom else 0
        content_budget = max_size_bytes - bom_size
        if content_budget < 0:
            raise ValueError("max_size_bytes is too small for BOM")

        current_size = 0
        line_num = 1

        with open(self.file_path, "wb") as f:
            if self.encoding == "utf16" and self.include_bom:
                f.write(b"\xFF\xFE")

            while current_size < content_budget:
                line_bytes = self._regular_line_bytes(line_num, line_size_range)
                if current_size + len(line_bytes) > content_budget:
                    break

                f.write(line_bytes)
                current_size += len(line_bytes)
                line_num += 1

            remaining = content_budget - current_size
            if remaining > 0:
                f.write(b"\x00" * remaining)

    def generate(self, max_size_bytes, line_size_range=(100, 512), tail_zeros_cnt=0, custom_pattern=None, pattern_pos="middle", include_bom=None):
        """Generate a bounded log file and optionally inject a pattern line."""
        os.makedirs(self.dir_path, exist_ok=True)
        if include_bom is not None:
            self.include_bom = include_bom

        if pattern_pos not in ("start", "middle", "end"):
            raise ValueError("pattern_pos must be one of: 'start', 'middle', 'end'")

        bom_size = 2 if self.encoding == "utf16" and self.include_bom else 0
        content_budget = max_size_bytes - bom_size - tail_zeros_cnt
        if content_budget < 0:
            raise ValueError("max_size_bytes is too small for BOM and tail zeros")

        lines = []
        current_size = 0
        line_num = 1

        while current_size < content_budget:
            line_bytes = self._regular_line_bytes(line_num, line_size_range)
            if current_size + len(line_bytes) > content_budget:
                break
            lines.append(line_bytes)
            current_size += len(line_bytes)
            line_num += 1

        if custom_pattern is not None:
            pattern_bytes = self._pattern_line_bytes(line_num, custom_pattern)

            while lines and (current_size + len(pattern_bytes) > content_budget):
                removed = lines.pop()
                current_size -= len(removed)

            if current_size + len(pattern_bytes) > content_budget:
                raise ValueError("Pattern too large")

            if pattern_pos == "start":
                insert_idx = 0
            elif pattern_pos == "middle":
                insert_idx = len(lines) // 2
            else:
                insert_idx = len(lines)
            lines.insert(insert_idx, pattern_bytes)
            current_size += len(pattern_bytes)

        with open(self.file_path, "wb") as f:
            if self.encoding == "utf16" and self.include_bom:
                f.write(b"\xFF\xFE")
            for line_bytes in lines:
                f.write(line_bytes)
            if tail_zeros_cnt > 0:
                f.write(b"\x00" * tail_zeros_cnt)

def generate_logs_from_specs(
    dir_path,
    encoding,
    file_specs,
    line_size_range=(100, 512),
    include_bom=True,
):
    """Generate multiple log files from (filename, size_bytes, tail_zeros_cnt) tuples.

    Args:
        dir_path: Directory where files will be generated.
        encoding: Log encoding, either "ansi" or "utf16".
        file_specs: Iterable of tuples (filename, max_size_bytes, tail_zeros_cnt).
        line_size_range: Min/max generated line size in bytes used by LogGenerator.
        include_bom: Whether UTF-16 files should include BOM.

    Returns:
        List of generated file paths.
    """
    generated_paths = []

    for spec in file_specs:
        if len(spec) != 3:
            raise ValueError("Each file spec must be a tuple: (filename, max_size_bytes, tail_zeros_cnt)")

        filename, max_size_bytes, tail_zeros_cnt = spec

        if max_size_bytes < 0:
            raise ValueError(f"max_size_bytes must be >= 0 for file '{filename}'")
        if tail_zeros_cnt < 0:
            raise ValueError(f"tail_zeros_cnt must be >= 0 for file '{filename}'")

        generator = LogGenerator(
            dir_path=dir_path,
            filename=filename,
            encoding=encoding,
            include_bom=include_bom,
        )
        generator.generate(
            max_size_bytes=max_size_bytes,
            line_size_range=line_size_range,
            tail_zeros_cnt=tail_zeros_cnt,
        )
        generated_paths.append(generator.file_path)

    return generated_paths


def normalize_exit_code(code):
    """Normalize process return code to signed 32-bit semantics on Windows."""
    return ctypes.c_int32(code).value


def _decode_stdout(stdout_bytes, encoding, return_code):
    """Decode process stdout according to success/error output contract."""
    # On success (0), stdout contains the matched record in requested log encoding.
    # On non-zero codes, stdout contains diagnostics printed as ordinary narrow text.
    if return_code == 0:
        decode_encoding = "latin-1" if encoding == "ansi" else "utf-16-le"
    else:
        decode_encoding = "latin-1"
    return stdout_bytes.decode(decode_encoding, errors="replace")


def run_binary(binary_path, dir_path, encoding, pattern, verbose=True, full_output=False):
    """Run the binary with standard required arguments and decode stdout."""
    completed = subprocess.run(
        [
            os.fspath(binary_path),
            "--dir",
            os.fspath(dir_path),
            "--encoding",
            encoding,
            "--pattern",
            pattern,
        ],
        capture_output=True,
    )
    code = normalize_exit_code(completed.returncode)
    stdout_text = _decode_stdout(completed.stdout, encoding, code)
    if verbose:
        print(f"[{encoding.upper()}] RETURN CODE: {code}")
        print(f"[{encoding.upper()}] STDOUT LENGTH: {len(stdout_text)} bytes")
        print(f"[{encoding.upper()}] STDOUT SIZE: {len(completed.stdout)} bytes")

        if full_output:
            print(f"[{encoding.upper()}] FULL STDOUT TEXT:\n{stdout_text!r}")
        else:
            print(f"[{encoding.upper()}] STDOUT PREVIEW: {stdout_text[:150]!r}...")

        print(f"[{encoding.upper()}] {"END"}")
    return normalize_exit_code(completed.returncode), stdout_text


def run_binary_with_metrics(
    binary_path,
    dir_path,
    encoding,
    pattern,
    extra_args=None,
    sample_interval_sec=0.02,
):
    """Run binary and collect lightweight process memory metrics.

    Returns:
        (returncode, stdout_text, metrics)

    metrics fields:
        peak_rss_bytes: max observed RSS while process was running
        peak_working_set_bytes: max observed Windows working set peak (if available)
        elapsed_sec: wall-clock duration
        psutil_used: whether psutil metrics were collected
    """
    command = [
        os.fspath(binary_path),
        "--dir",
        os.fspath(dir_path),
        "--encoding",
        encoding,
        "--pattern",
        pattern,
    ]
    if extra_args:
        command.extend(extra_args)

    start = time.perf_counter()
    proc = subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)

    # Drain stdout in a background thread to prevent pipe-buffer deadlock.
    # If the process outputs large data (e.g. a huge matched line),
    # the pipe buffer (~64 KB on Windows) can fill up and the child blocks on write.
    stdout_chunks: list[bytes] = []

    def _read_stdout():
        """Read child process stdout continuously to avoid pipe deadlock."""
        assert proc.stdout is not None
        while True:
            data = proc.stdout.read(65536)
            if not data:
                break
            stdout_chunks.append(data)

    stdout_reader = threading.Thread(target=_read_stdout, daemon=True)
    stdout_reader.start()

    peak_rss = 0
    peak_wset = 0
    ps_proc = None
    if psutil is not None:
        try:
            ps_proc = psutil.Process(proc.pid)
        except Exception:
            ps_proc = None

    while proc.poll() is None:
        if ps_proc is not None:
            try:
                mem = ps_proc.memory_info()
                rss = int(getattr(mem, "rss", 0))
                peak_rss = max(peak_rss, rss)
                wset = int(getattr(mem, "peak_wset", rss))
                peak_wset = max(peak_wset, wset)
            except Exception:
                pass
        time.sleep(sample_interval_sec)

    stdout_reader.join()
    proc.wait()
    stdout_bytes = b"".join(stdout_chunks)
    elapsed = time.perf_counter() - start
    code = normalize_exit_code(proc.returncode)
    stdout_text = _decode_stdout(stdout_bytes, encoding, code)

    metrics = {
        "peak_rss_bytes": peak_rss,
        "peak_working_set_bytes": peak_wset,
        "elapsed_sec": elapsed,
        "psutil_used": ps_proc is not None,
    }

    return code, stdout_text, metrics


def run_binary_raw(binary_path, args, verbose=True):
    """Run binary with arbitrary command-line arguments.
    
    Args:
        binary_path: Path to logsearch.exe
        args: List of command-line arguments (e.g., ["--encoding", "ansi", "--pattern", "test"])
        verbose: Print debug output
        
    Returns:
        (returncode, stdout_text) tuple
    """
    completed = subprocess.run(
        [os.fspath(binary_path)] + args,
        capture_output=True,
    )
    # Try to decode as latin-1 (most permissive for error text)
    stdout_text = completed.stdout.decode("latin-1", errors="replace")
    
    if verbose:
        code = normalize_exit_code(completed.returncode)
        print(f"[RAW] RETURN CODE: {code}")
        print(f"[RAW] STDOUT: {stdout_text!r}")
    
    return normalize_exit_code(completed.returncode), stdout_text
