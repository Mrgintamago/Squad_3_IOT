"""Đo dư âm khi chạy mẫu sau mà KHÔNG reset máy IoT (chỉ dùng chương trình vô hại thay cho mã độc).

CIC và sandbox của Quang luôn giải nén image mới và boot lại cho mỗi mẫu, nên bình thường không có dư âm.
Thí nghiệm này cho biết nếu bỏ bước reset thì dư âm hiện ra thế nào trong sar và strace của mẫu sau:
  fresh    : boot mới, ghi mẫu B (vòng lặp nhẹ) DUR giây.
  leftover : boot mới, ghi "mẫu" A (chương trình vô hại: vòng lặp bận CPU chạy nền + 20 MB trong /tmp + 1 kết nối
             TCP mở), kết thúc ghi A như CIC (kill -9 strace/sar: A vẫn chạy tiếp), rồi KHÔNG boot lại mà ghi ngay
             mẫu B như trên.
Cần trên máy chủ: `qemu-system-mips`, image CIC MIPS (root.ext4 + vmlinux), Python `pexpect`.
Chạy: python src/realtime/exp_carryover_qemu.py --image-dir DIR --scratch DIR [--dur 60]
"""
from __future__ import annotations

import argparse
import json
import re
import shutil
import socket
import threading
import time
from pathlib import Path

import pexpect

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "outputs" / "results" / "realtime"
STRACE = "strace -f -tt -T -y -yy -s 2048"
SAMPLE_A = ("sh -c 'dd if=/dev/zero of=/tmp/blob bs=1M count=20 2>/dev/null; "
            "(sleep 3600 | nc 10.0.2.2 9003 &); while :; do :; done'")
SAMPLE_B = "sh -c 'while :; do cat /proc/uptime >/dev/null; sleep 1; done'"


def idle_listener(port):
    s = socket.socket()
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(("127.0.0.1", port)); s.listen(4)
    keep = []
    threading.Thread(target=lambda: [keep.append(s.accept()) for _ in range(4)], daemon=True).start()
    return s


def record(sh, tag, cmd, dur):
    sh(f"sar -o sar_{tag}.out 1 >/dev/null 2>&1 & echo $! > sar_pid")
    sh(f"{STRACE} -o /strace_{tag}.log {cmd} & echo $! > strace_pid")
    time.sleep(dur)
    sh("kill -9 $(cat strace_pid)")
    sh("kill -9 $(cat sar_pid)")
    time.sleep(2)
    n = int(re.findall(r"\n(\d+)", sh(f"wc -l < /strace_{tag}.log"))[-1])
    # -T: thời gian mỗi syscall, lấy trung vị
    ts = sh(f"grep -o '<[0-9.]*>$' /strace_{tag}.log | tr -d '<>' | sort -n | awk '{{a[NR]=$1}} END{{print a[int(NR/2)+1]}}'")
    cpu = sh(f"sar -u -f sar_{tag}.out | tail -1").strip().splitlines()[-1]
    q = sh(f"sar -q -f sar_{tag}.out | tail -1").strip().splitlines()[-1]
    first = sh(f"sar -u -f sar_{tag}.out | sed -n 4p").strip().splitlines()[-1]
    mem = sh(f"sar -r -f sar_{tag}.out | tail -1").strip().splitlines()[-1]
    sock = sh(f"sar -n SOCK -f sar_{tag}.out | tail -1").strip().splitlines()[-1]
    med = re.findall(r"\n([0-9.]+)\s*$", ts)
    return {"syscalls": n, "syscalls_per_s": n / dur, "median_syscall_time_s": float(med[-1]) if med else None,
            "sar_cpu_avg": cpu, "sar_cpu_first_second": first, "sar_queue_avg": q, "sar_mem_avg": mem,
            "sar_sock_avg": sock}


def boot(image_dir, scratch, tag):
    rootfs = scratch / f"{tag}.ext4"
    shutil.copy(image_dir / "root.ext4", rootfs)
    p = pexpect.spawn(f"qemu-system-mips -M malta -kernel {image_dir / 'vmlinux'} -hda {rootfs} "
                      f"-append \"root=/dev/sda\" -nographic -no-reboot -device pcnet,netdev=net0 -netdev user,id=net0",
                      encoding="utf-8", timeout=240, codec_errors="replace")
    p.logfile_read = open(scratch / f"console_{tag}.log", "w")
    p.expect("entered forwarding state")
    time.sleep(3)
    sh = lambda c, t=60: (p.sendline(c), p.expect("root@OpenWrt", timeout=t), p.before)[2]
    sh("")
    sh("ifconfig br-lan 10.0.2.15 netmask 255.255.255.0 up")
    sh("cd /")
    return p, sh


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--image-dir", type=Path, required=True)
    ap.add_argument("--scratch", type=Path, required=True)
    ap.add_argument("--dur", type=int, default=60)
    a = ap.parse_args()
    a.scratch.mkdir(parents=True, exist_ok=True)
    lst = idle_listener(9003)
    res = {"env": "QEMU TCG MIPS (image CIC), mạng user-mode, chương trình vô hại thay cho mã độc", "dur_s": a.dur}
    p, sh = boot(a.image_dir, a.scratch, "fresh")
    res["fresh_B"] = record(sh, "B", SAMPLE_B, a.dur)
    p.terminate(force=True)
    p, sh = boot(a.image_dir, a.scratch, "leftover")
    res["leftover_A"] = record(sh, "A", SAMPLE_A, a.dur)
    res["after_A_ps"] = sh("ps w | grep -v ' \\[' | tail -n +2 | wc -l").strip().splitlines()[-1]
    res["leftover_B"] = record(sh, "B", SAMPLE_B, a.dur)
    p.terminate(force=True)
    lst.close()
    OUT.mkdir(parents=True, exist_ok=True)
    (OUT / "carryover_qemu.json").write_text(json.dumps(res, indent=1, ensure_ascii=False))
    print(json.dumps(res, indent=1, ensure_ascii=False))


if __name__ == "__main__":
    main()
