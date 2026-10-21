"""Đo chi phí của bộ chuyển tiếp (forwarder) strace/sar bên trong máy IoT QEMU thật (image CIC).

So sánh 4 cách lấy strace/sar ra khỏi máy ảo trong lúc mẫu đang chạy:
  base     : đúng quy trình CIC (strace -o /strace.log, sar -o sar.out 1), không gửi gì ra. Máy chủ chỉ đọc
             ổ đĩa ảo bằng debugfs mỗi 2 s (không chạy gì thêm trong máy ảo) để xem log hiện ra trễ bao lâu.
  tail_nc  : thêm trong máy ảo `tail -F /strace.log | nc` và `tail -F -c +1 sar.out | nc` (busybox có sẵn).
  pipe_nc  : strace ghi thẳng vào ống `-o '|tee /strace.log | nc ...'` (đổi lệnh strace), sar như tail_nc.
  dirty1s  : không gửi gì ra; thêm 1 lệnh hạ thời gian ghi đĩa của máy ảo xuống 1 s (cách Quang thử trên ARM,
             nhánh feature/realtime) để máy chủ đọc ổ đĩa ảo thấy log sớm hơn.
  tail_serial: như tail_nc nhưng gửi qua 2 cổng nối tiếp phụ của máy ảo (QEMU `-serial tcp:...`) thay vì mạng, để
             lưu lượng forwarder không hiện trong sar -n và pcap (tail_nc làm lệch mạnh các cột mạng của sar).
Sau mỗi lần chạy, sar.out trong máy ảo được chép ra (sar_<cách>_<tải>_<lượt>.bin) để so đặc trưng sar giữa các cách
(exp_forwarder_shift.py).
Mỗi cách chạy với 2 tải: heavy (dd bs=1, rất nhiều syscall) và light (vòng lặp cat + sleep 1).

Đo: số syscall máy ảo làm được trong DUR giây (tải bị chậm lại bao nhiêu), CPU và mạng trong sar, độ trễ từ lúc
syscall xảy ra (giờ máy ảo, `-tt`) tới lúc máy chủ nhận được dòng đó, và độ trễ khi đọc ổ đĩa ảo.

Giờ máy ảo đặt bằng `date -s` (chỉ tới giây, lệnh đi qua console nối tiếp), nên sau khi đặt, đo lệch giờ máy ảo so
với máy chủ 5 lần (giờ `strace -tt` của 1 lệnh `true` so với điểm giữa lúc gửi lệnh và lúc nhận kết quả); độ trễ được
báo cả bản thô và bản đã trừ lệch, kèm sai số (nửa thời gian khứ hồi). `--clock-check`: chỉ boot và đo lệch giờ.

Mạng dùng QEMU user-mode (máy ảo gọi 10.0.2.2 = máy chủ), KHÔNG phải tap0/br0 như sandbox: chỉ dùng để đo chi phí
bên trong máy ảo. Cần trên máy chủ: `qemu-system-mips` (hoặc `-mipsel`), `debugfs` (e2fsprogs), image CIC (root.ext4 +
vmlinux), Python `pexpect`.
Chạy: python src/realtime/exp_forwarder_qemu.py --image-dir DIR --scratch DIR [--reps 2] [--dur 60] [--clock-check]
"""
from __future__ import annotations

import argparse
import json
import re
import shutil
import socket
import statistics
import subprocess
import threading
import time
from datetime import datetime, timezone
from pathlib import Path

import pexpect

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "outputs" / "results" / "realtime"
PORT_STRACE, PORT_SAR = 9001, 9002
WORKLOADS = {
    "heavy": "dd if=/dev/zero of=/dev/null bs=1 count=50000000",
    "light": "sh -c 'while :; do cat /proc/uptime >/dev/null; sleep 1; done'",
}
STRACE = "strace -f -tt -T -y -yy -s 2048"
TT = re.compile(rb"^\d+\s+(\d\d):(\d\d):(\d\d)\.(\d{6})\s")


class Receiver(threading.Thread):
    """Nhận 1 kết nối TCP, ghi thời điểm nhận của từng đoạn dữ liệu."""

    def __init__(self, port):
        super().__init__(daemon=True)
        self.srv = socket.socket()
        self.srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.srv.bind(("127.0.0.1", port))
        self.srv.listen(1)
        self.srv.settimeout(1.0)
        self.chunks, self.stop = [], False

    def run(self):
        conn = None
        while not self.stop and conn is None:
            try:
                conn, _ = self.srv.accept()
            except socket.timeout:
                pass
        if conn is None:
            return
        conn.settimeout(0.5)
        while not self.stop:
            try:
                b = conn.recv(65536)
            except socket.timeout:
                continue
            if not b:
                break
            self.chunks.append((time.time(), b))
        conn.close()

    def close(self):
        self.stop = True
        self.join(3)
        self.srv.close()


def line_arrivals(chunks):
    """Tách dòng strace, mỗi dòng lấy thời điểm nhận của đoạn chứa ký tự xuống dòng của nó."""
    out, buf = [], b""
    for t, b in chunks:
        buf += b
        *lines, buf = buf.split(b"\n")
        out += [(t, ln) for ln in lines]
    return out


def tt_seconds(line):
    m = TT.match(line)
    if not m:
        return None
    h, mi, s, us = (int(x) for x in m.groups())
    return h * 3600 + mi * 60 + s + us / 1e6


def pct(v, q):
    v = sorted(v)
    return v[min(len(v) - 1, int(q * len(v)))] if v else None


def summarize(v):
    return {"n": len(v), "p50": pct(v, .5), "p95": pct(v, .95), "p99": pct(v, .99), "max": max(v) if v else None}


def clock_offset(sh, n=5):
    """Lệch giờ máy ảo - máy chủ (giây) và sai số (nửa khứ hồi), trung vị của n lần đo."""
    probes = []
    for _ in range(n):
        t0 = time.time()
        out = sh("strace -tt -e trace=execve true 2>&1 | head -1")
        t1 = time.time()
        m = re.search(r"(\d\d):(\d\d):(\d\d)\.(\d{6})", out)
        if not m:
            continue
        h, mi, sec, us = (int(x) for x in m.groups())
        day0 = datetime.fromtimestamp(t0, timezone.utc).replace(hour=0, minute=0, second=0, microsecond=0).timestamp()
        probes.append(((day0 + h * 3600 + mi * 60 + sec + us / 1e6) - (t0 + t1) / 2, (t1 - t0) / 2))
    if not probes:
        return None
    off = statistics.median([p[0] for p in probes])
    return {"offset_s": off, "half_rtt_s": statistics.median([p[1] for p in probes]), "n": len(probes),
            "probes": [[round(a, 4), round(b, 4)] for a, b in probes]}


def boot_and_set_clock(image_dir, arch, scratch, extra=""):
    rootfs = scratch / "run.ext4"
    shutil.copy(image_dir / "root.ext4", rootfs)
    qemu = (f"qemu-system-{arch} -M malta -kernel {image_dir / 'vmlinux'} -hda {rootfs} -append \"root=/dev/sda\" "
            f"-nographic -no-reboot -device pcnet,netdev=net0 -netdev user,id=net0{extra}")
    p = pexpect.spawn(qemu, encoding="utf-8", timeout=240, codec_errors="replace")
    p.expect("entered forwarding state")
    time.sleep(3)
    sh = lambda c, t=60: (p.sendline(c), p.expect("root@OpenWrt", timeout=t), p.before)[2]
    sh("")
    while time.time() % 1 > 0.05:
        time.sleep(0.01)
    sh("date -u -s '%s' >/dev/null" % datetime.now(timezone.utc).strftime("%Y-%m-%d %H:%M:%S"))
    return p, sh


def run_once(image_dir, arch, variant, workload, dur, scratch, rep=0):
    rootfs = scratch / "run.ext4"
    shutil.copy(image_dir / "root.ext4", rootfs)  # image mới mỗi lần, như CIC
    kernel = image_dir / "vmlinux"
    qemu = (f"qemu-system-{arch} -M malta -kernel {kernel} -hda {rootfs} -append \"root=/dev/sda\" -nographic "
            f"-no-reboot -device pcnet,netdev=net0 -netdev user,id=net0")
    if variant == "tail_serial":
        qemu += f" -serial mon:stdio -serial tcp:127.0.0.1:{PORT_STRACE} -serial tcp:127.0.0.1:{PORT_SAR}"
    rs, rr = Receiver(PORT_STRACE), Receiver(PORT_SAR)
    rs.start(); rr.start()
    p = pexpect.spawn(qemu, encoding="utf-8", timeout=240, codec_errors="replace")
    p.logfile_read = open(scratch / f"console_{variant}_{workload}.log", "w")
    p.expect("entered forwarding state")
    time.sleep(3)
    sh = lambda c, t=60: (p.sendline(c), p.expect("root@OpenWrt", timeout=t), p.before)[2]
    sh("")
    # Đặt giờ máy ảo theo máy chủ (UTC) để so được giờ `-tt` với giờ nhận
    while time.time() % 1 > 0.05:
        time.sleep(0.01)
    sh("date -u -s '%s' >/dev/null" % datetime.now(timezone.utc).strftime("%Y-%m-%d %H:%M:%S"))
    clock = clock_offset(sh)
    sh("ifconfig br-lan 10.0.2.15 netmask 255.255.255.0 up")
    sh("cd /")
    cmds = []
    if variant == "dirty1s":
        cmds.append("echo 100 > /proc/sys/vm/dirty_expire_centisecs; echo 100 > /proc/sys/vm/dirty_writeback_centisecs")
    if variant in ("tail_nc", "pipe_nc"):
        cmds.append(f"tail -F -c +1 sar.out 2>/dev/null | nc 10.0.2.2 {PORT_SAR} &")
    if variant == "tail_nc":
        cmds.append(f"tail -F -n +1 /strace.log 2>/dev/null | nc 10.0.2.2 {PORT_STRACE} &")
    serial = {}
    if variant == "tail_serial":
        # QEMU -serial thứ 2, 3 -> ttyS1 (I/O 0x2f8), ttyS2 (MMIO, CBUS) trên malta. busybox không có stty nên tty để
        # mặc định (ONLCR: mỗi \n thành \r\n); máy chủ đổi ngược \r\n -> \n, chính xác vì chỉ \n gốc sinh ra \n.
        ports = ["/dev/ttyS1", "/dev/ttyS2"]
        serial = {"ports": ports, "note": "không có stty trong máy ảo; đổi ngược ONLCR ở máy chủ"}
        cmds.append(f"tail -F -c +1 sar.out 2>/dev/null > {ports[1]} &")
        cmds.append(f"tail -F -n +1 /strace.log 2>/dev/null > {ports[0]} &")
    cmds.append("sar -o sar.out 1 >/dev/null 2>&1 & echo $! > sar_pid")
    if variant == "pipe_nc":
        cmds.append(f"{STRACE} -o '|tee /strace.log | nc 10.0.2.2 {PORT_STRACE}' {WORKLOADS[workload]} & echo $! > strace_pid")
    else:
        cmds.append(f"{STRACE} -o /strace.log {WORKLOADS[workload]} & echo $! > strace_pid")
    for c in cmds:
        sh(c)
    t_start = time.time()
    qpid = p.pid
    cpu0 = _proc_cpu(qpid)
    polls = []  # đọc ổ đĩa ảo từ máy chủ, không chạy gì trong máy ảo
    while time.time() - t_start < dur:
        t = time.time()
        r = subprocess.run(["debugfs", "-R", "cat /strace.log", str(rootfs)], capture_output=True)
        polls.append((t, r.stdout.count(b"\n"), r.returncode))
        time.sleep(max(0, 2 - (time.time() - t)))
    cpu1 = _proc_cpu(qpid)
    sh("kill -9 $(cat strace_pid)")
    sh("kill -9 $(cat sar_pid)")
    time.sleep(3)
    n_guest = int(re.findall(r"\n(\d+)", sh("wc -l < /strace.log"))[-1])
    cpu_avg = sh("sar -u -f sar.out | tail -1")
    net_avg = sh("sar -n DEV -f sar.out | grep Average")
    sar_size = int(re.findall(r"\n(\d+)", sh("wc -c < sar.out"))[-1])
    p.sendline("sync; poweroff")
    try:
        p.expect(pexpect.EOF, timeout=60)
    except pexpect.TIMEOUT:
        p.terminate(force=True)
    rs.close(); rr.close()
    sar_dump = scratch / f"sar_{variant}_{workload}_{rep}.bin"
    subprocess.run(["debugfs", "-R", f"dump /sar.out {sar_dump}", str(rootfs)], capture_output=True)

    res = {"arch": arch, "variant": variant, "workload": workload, "dur_s": dur,
           "guest_lines": n_guest, "guest_syscalls_per_s": n_guest / dur,
           "qemu_host_cpu_s_per_s": (cpu1 - cpu0) / dur if cpu0 is not None else None,
           "sar_cpu_average": cpu_avg.strip().splitlines()[-1] if cpu_avg.strip() else "",
           "sar_net_average": [l.strip() for l in net_avg.splitlines() if "Average" in l and "IFACE" not in l],
           "sar_bytes_guest": sar_size, "sar_dump": str(sar_dump), **({"serial": serial} if serial else {})}
    # Độ trễ dòng strace tới máy chủ
    arr = line_arrivals(rs.chunks)          # tail_serial: dòng kết thúc bằng \r\n, phần đầu dòng vẫn đọc được
    lat = []
    day0 = datetime.fromtimestamp(t_start, timezone.utc).replace(hour=0, minute=0, second=0, microsecond=0).timestamp()
    for t, ln in arr:
        s = tt_seconds(ln)
        if s is not None:
            lat.append(t - (day0 + s))
    res["forwarded_lines"] = len(arr)
    res["forward_latency_s"] = summarize(lat)
    res["clock"] = clock
    if clock:
        # giờ máy ảo nhanh hơn máy chủ offset_s -> độ trễ thật = độ trễ thô + offset_s (± half_rtt_s)
        res["forward_latency_corrected_s"] = summarize([x + clock["offset_s"] for x in lat])
    # sar: số byte nhận và độ trễ giữa 2 lần nhận
    sar_recv = b"".join(b for _, b in rr.chunks)
    if variant == "tail_serial":
        sar_recv = sar_recv.replace(b"\r\n", b"\n")
    res["sar_bytes_received"] = len(sar_recv)
    if sar_recv:
        (scratch / f"sar_recv_{variant}_{workload}.bin").write_bytes(sar_recv)
        res["sar_recv_identical_prefix"] = sar_dump.exists() and sar_dump.read_bytes()[:len(sar_recv)] == sar_recv
    # Đọc ổ đĩa ảo: dòng thứ i hiện ra lần đầu ở lần đọc nào -> trễ so với giờ của dòng trong log cuối
    final = subprocess.run(["debugfs", "-R", "cat /strace.log", str(rootfs)], capture_output=True).stdout.split(b"\n")
    ev = [tt_seconds(l) for l in final]
    vis = []
    seen = 0
    for t, n, _ in polls:
        for i in range(seen, min(n, len(ev))):
            if ev[i] is not None:
                vis.append(t - (day0 + ev[i]))
        seen = max(seen, n)
    res["hostread_polls"] = len(polls)
    res["hostread_errors"] = sum(1 for *_, rc in polls if rc != 0)
    res["hostread_visible_lines"] = seen
    res["hostread_latency_s"] = summarize(vis)
    res["hostread_visible_curve"] = [(round(t - t_start, 1), n) for t, n, _ in polls]
    return res


def _proc_cpu(pid):
    try:
        f = Path(f"/proc/{pid}/stat").read_text().rsplit(")", 1)[1].split()
        return (int(f[11]) + int(f[12])) / 100.0
    except Exception:
        return None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--image-dir", type=Path, required=True, help="thư mục có root.ext4 + vmlinux (MIPS/MIPSEL)")
    ap.add_argument("--arch", default="mips")
    ap.add_argument("--reps", type=int, default=2)
    ap.add_argument("--dur", type=int, default=60)
    ap.add_argument("--scratch", type=Path, required=True)
    ap.add_argument("--variants", default="base,tail_nc,pipe_nc")
    ap.add_argument("--workloads", default="heavy,light")
    ap.add_argument("--rep-start", type=int, default=0, help="số thứ tự lượt đầu (chạy tiếp sau khi tạm dừng)")
    ap.add_argument("--clock-check", type=int, default=0, help="chỉ đo lệch giờ sau khi đặt giờ, N lần boot")
    a = ap.parse_args()
    a.scratch.mkdir(parents=True, exist_ok=True)
    OUT.mkdir(parents=True, exist_ok=True)
    if a.clock_check:
        checks = []
        for _ in range(a.clock_check):
            p, sh = boot_and_set_clock(a.image_dir, a.arch, a.scratch)
            checks.append(clock_offset(sh, 7))
            p.terminate(force=True)
            print(json.dumps(checks[-1]), flush=True)
        (OUT / "forwarder_clock_check.json").write_text(json.dumps(
            {"note": "lệch giờ máy ảo - máy chủ ngay sau 'date -s' như exp_forwarder_qemu (giây); dương = máy ảo nhanh hơn",
             "boots": checks}, indent=1, ensure_ascii=False))
        return
    runs = []
    for rep in range(a.rep_start, a.rep_start + a.reps):
        for wl in a.workloads.split(","):
            for v in a.variants.split(","):
                r = run_once(a.image_dir, a.arch, v, wl, a.dur, a.scratch, rep)
                r["rep"] = rep
                runs.append(r)
                # ghi ngay từng lần chạy, để dừng giữa chừng không mất kết quả
                with open(OUT / "forwarder_qemu_runs.jsonl", "a") as f:
                    f.write(json.dumps(r, ensure_ascii=False) + "\n")
                print(json.dumps({k: r[k] for k in ["variant", "workload", "rep", "guest_syscalls_per_s",
                                                     "forwarded_lines", "forward_latency_s", "hostread_latency_s",
                                                     "sar_cpu_average", "qemu_host_cpu_s_per_s"]}, ensure_ascii=False),
                      flush=True)
    (OUT / "forwarder_qemu.json").write_text(json.dumps(
        {"env": "QEMU TCG trên máy trạm 4 nhân (container), mạng user-mode, image CIC " + a.arch.upper()
                + "; KHÔNG phải sandbox thật của Quang", "runs": runs}, indent=1, ensure_ascii=False))


if __name__ == "__main__":
    main()
