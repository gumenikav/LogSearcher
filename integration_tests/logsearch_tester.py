import os
import random
import subprocess
import ctypes


class LogGenerator:
    def __init__(self, dir_path, filename, encoding, include_bom=True):
        self.dir_path = os.fspath(dir_path)
        self.filename = filename
        self.encoding = encoding
        self.include_bom = include_bom
        if self.encoding not in ("ansi", "utf16"):
            raise ValueError("encoding must be 'ansi' or 'utf16'")

    @property
    def file_path(self):
        return os.path.join(self.dir_path, self.filename)

    def _encode(self, text):
        if self.encoding == "ansi":
            return text.encode("latin-1", errors="replace")
        return text.encode("utf-16-le")

    def _regular_line_bytes(self, line_num, line_size_range):
        min_size, max_size = line_size_range
        prefix = f"{line_num} {self.filename}: This is line {line_num}, payload "
        base_line = prefix + "======\r\n"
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

        line = prefix + ("=" * extra_eq) + "\r\n"
        return self._encode(line)

    def _pattern_line_bytes(self, line_num, custom_pattern):
        line = f"{custom_pattern}\r\n"
        return self._encode(line)

    def generate(self, max_size_bytes, line_size_range=(100, 512), tail_zeros_cnt=0, custom_pattern=None, pattern_pos="middle", include_bom=None):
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

def normalize_exit_code(code):
    return ctypes.c_int32(code).value


def run_binary(binary_path, dir_path, encoding, pattern, verbose=True, full_output=False):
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
    stdout_text = completed.stdout.decode("latin-1" if encoding == "ansi" else "utf-16-le", errors="replace")
    if verbose:
        code = normalize_exit_code(completed.returncode)
        print(f"[{encoding.upper()}] RETURN CODE: {code}")
        print(f"[{encoding.upper()}] STDOUT LENGTH: {len(stdout_text)} bytes")
        print(f"[{encoding.upper()}] STDOUT SIZE: {len(completed.stdout)} bytes")

        if full_output:
            print(f"[{encoding.upper()}] FULL STDOUT TEXT:\n{stdout_text!r}")
        else:
            print(f"[{encoding.upper()}] STDOUT PREVIEW: {stdout_text[:150]!r}...")

        print(f"[{encoding.upper()}] {"END"}")
    return normalize_exit_code(completed.returncode), stdout_text
