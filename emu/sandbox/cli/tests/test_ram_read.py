"""Kiểm cli/ram_read.scan_buf bằng RAM dựng tay: trang của strace.log nằm lộn xộn giữa trang rác.

    ~/sandbox_var/venv/bin/python -m unittest discover -s emu/sandbox/cli/tests -v
"""
import os
import random
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import ram_read  # noqa: E402


def ram(lines, seed=1, junk=5):
    data = b"".join(lines)
    pages = [data[i:i + ram_read.PAGE].ljust(ram_read.PAGE, b"\0") for i in range(0, len(data), ram_read.PAGE)]
    rnd = random.Random(seed)
    pages += [bytes(rnd.getrandbits(8) for _ in range(ram_read.PAGE)) for _ in range(junk)]
    rnd.shuffle(pages)
    return b"".join(pages)


class TestScan(unittest.TestCase):
    def test_pid_width(self):
        # strace in PID canh trái rộng 5: 3 chữ số → 3 dấu cách (ARM), 5 chữ số → 1 dấu cách
        lines = [f"{pid}{' ' * max(1, 6 - len(str(pid)))}12:00:00.{i:06d} read(3, \"\", 1) = 0 <0.000010>\n".encode()
                 for i, pid in enumerate([946] * 50 + [1853] * 50 + [12345] * 50)]
        self.assertEqual(ram_read.scan_buf(ram(lines)), set(lines))

    def test_lines_across_pages(self):
        lines = [f"{1800 + i % 3}  12:00:{i // 1000:02d}.{i % 1000:03d}{i % 1000:03d} read(3, \"{'x' * (i % 90)}\", "
                 f"100) = 1 <0.000010>\n".encode() for i in range(3000)]
        found = ram_read.scan_buf(ram(lines))
        self.assertEqual(found, set(lines))            # đủ cả dòng vắt qua 2 trang, không dòng thừa

    def test_partial_last_page(self):
        lines = [f"1800  12:00:00.{i:06d} write(1, \"abc\", 3) = 3 <0.000010>\n".encode() for i in range(200)]
        data = b"".join(lines)
        cut = len(data) - 30                           # dòng cuối đang ghi dở
        lines_ok = set(lines[:-1])
        found = ram_read.scan_buf(ram([data[:cut]]))
        self.assertTrue(found <= set(lines))
        self.assertEqual(found, lines_ok)


if __name__ == "__main__":
    unittest.main()
