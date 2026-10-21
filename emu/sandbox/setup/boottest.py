#!/usr/bin/env python3
"""Bật thử máy IoT để kiểm cô lập từ BÊN TRONG máy IoT và đo RAM thật (handoff 2026-10-21 mục 4.1, 4.4).

Hai chế độ:
  boottest.py vm <chip> [--idle 120]
      Chạy trong netns của chip, đúng môi trường của worker (sandbox_env.sh gọi qua
      `sandbox_worker.sh <chip> --run`). Dùng nguyên ARCH_CONFIGS và Analysis._start_qemu / _configure_network của
      worker CIC: cùng lệnh QEMU, cùng IP (.3), gateway (.1), DNS 8.8.8.8. Image giải nén mới, không e2fsck.
      Kết quả: ~/sandbox_var/logs/boottest/<chip>.json
  boottest.py report --chips arm,mips,... --base-used MB --min-avail MB [--server-mb MB] [--write]
      Gộp kết quả, in bảng RAM; --write ghi số đo vào setup/ram_profile.conf.
"""
import argparse
import datetime
import fcntl
import http.server
import json
import os
import re
import shutil
import signal
import subprocess
import sys
import threading
import time
from zipfile import ZipFile

SETUP_DIR = os.path.dirname(os.path.abspath(__file__))
WORKER_DIR = os.path.normpath(os.path.join(SETUP_DIR, "..", "worker"))
PROFILE = os.path.join(SETUP_DIR, "ram_profile.conf")
NET = {"arm": 60, "mips": 61, "mipsel": 62, "x86": 63}
ARCH = {"arm": "ARM", "mips": "MIPS", "mipsel": "MIPSEL", "x86": "x86"}
PORT = 8011


def var_dir():
    return os.environ.get("SBX_VAR") or os.path.expanduser("~/sandbox_var")


def result_path(chip):
    return os.path.join(var_dir(), "logs", "boottest", chip + ".json")


def kb_field(pid, field):
    """VmRSS / VmHWM của 1 tiến trình, đơn vị MB; None nếu tiến trình đã thoát."""
    try:
        with open(f"/proc/{pid}/status") as f:
            for line in f:
                if line.startswith(field + ":"):
                    return int(line.split()[1]) / 1024
    except OSError:
        return None
    return None


class _Ok(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(200)
        self.end_headers()
        self.wfile.write(b"boottest\n")

    def log_message(self, *a):
        pass


# ---------------------------------------------------------------- chế độ vm
def run_vm(chip, idle, hostonly_ip):
    os.environ.setdefault("PORT", str(PORT))
    os.environ.setdefault("APP_BASE_URL", "/api/v1/sandbox-worker")
    sys.path.insert(0, WORKER_DIR)
    import pexpect
    from service.analysis import ARCH_CONFIGS, Analysis

    arch_name = ARCH[chip]
    arch = ARCH_CONFIGS[arch_name]
    n = NET[chip]
    wip, vmip, gw = f"192.168.{n}.2", f"192.168.{n}.3", f"192.168.{n}.1"
    res = {"chip": chip, "arch": arch_name, "started": datetime.datetime.now().isoformat(timespec="seconds"),
           "idle_seconds": idle, "ok": False, "tests": [], "error": None}
    os.makedirs(os.path.dirname(result_path(chip)), exist_ok=True)

    # Giữ khoá của worker CIC (/tmp riêng của chip) để `sandbox run` không chạy mẫu chen vào lúc này.
    lock = open("/tmp/sandbox_worker.lock", "w")
    try:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except BlockingIOError:
        res["error"] = "chip đang chạy mẫu, bỏ qua"
        json.dump(res, open(result_path(chip), "w"), ensure_ascii=False, indent=1)
        print(res["error"])
        return 2

    task_dir = "/tmp/boottest"
    shutil.rmtree(task_dir, ignore_errors=True)
    os.makedirs(task_dir)
    httpd = None
    proc = tshark = None
    try:
        with ZipFile(arch.image_zip_path) as z:
            z.extractall(path=task_dir)
        res["qemu_cmd"] = arch.qemu_cmd_template.format(kernel=task_dir + arch.image_kernel_path,
                                                        rootfs=task_dir + arch.image_rootfs_path)
        res["qemu_version"] = subprocess.run(res["qemu_cmd"].split()[0:1] + ["--version"], capture_output=True,
                                             text=True).stdout.splitlines()[0]
        # Cổng worker phải có người nghe để phân biệt "tới được" với "bị chặn". Worker đang chạy thì dùng luôn.
        try:
            httpd = http.server.ThreadingHTTPServer(("0.0.0.0", PORT), _Ok)
            threading.Thread(target=httpd.serve_forever, daemon=True).start()
            res["listener"] = "boottest"
        except OSError:
            res["listener"] = "worker đang chạy"

        an = Analysis("boottest", task_dir, vmip, gw, task_dir + arch.image_kernel_path,
                      task_dir + arch.image_rootfs_path, {"worker_ip": wip})
        t0 = time.time()
        print(f"[{chip}] bật QEMU: {res['qemu_cmd']}", flush=True)
        proc = an._start_qemu(arch)
        an._configure_network(proc, arch)
        res["boot_seconds"] = round(time.time() - t0, 1)
        print(f"[{chip}] đã boot và đặt mạng sau {res['boot_seconds']} s, kiểm cô lập từ trong máy IoT", flush=True)

        def vm(cmd, timeout=30):
            proc.sendline(cmd + ' ; echo "@@RC=$?@@"')
            i = proc.expect([r"@@RC=(\d+)@@", pexpect.TIMEOUT, pexpect.EOF], timeout=timeout)
            rc = int(proc.match.group(1)) if i == 0 else None
            proc.expect([pexpect.TIMEOUT, "# "], timeout=5)
            return rc

        tests = [("tới cổng worker", "tcp", wip, PORT, "open"),
                 ("cổng khác của worker", "tcp", wip, 22, "blocked"),
                 ("Ubuntu qua gateway", "tcp", gw, 22, "blocked"),
                 ("ping Ubuntu (gateway)", "ping", gw, None, "blocked")]
        if hostonly_ip:
            tests.append(("Ubuntu qua IP Host-only", "tcp", hostonly_ip, 22, "blocked"))
        for other, m in NET.items():
            if other != chip:
                tests.append((f"máy IoT khác ({other}, worker)", "tcp", f"192.168.{m}.2", PORT, "blocked"))
        tests += [("Internet (DNS, TCP)", "tcp", "8.8.8.8", 53, "blocked"),
                  ("Internet (HTTPS)", "tcp", "1.1.1.1", 443, "blocked"),
                  ("Internet (ping)", "ping", "8.8.8.8", None, "blocked")]
        all_ok = True
        for desc, kind, dst, port, want in tests:
            if kind == "tcp":
                # curl: 0 = có trả lời, 7 = bị từ chối (vẫn tới được), 28 = hết giờ (bị DROP)
                rc = vm(f"curl -s -o /dev/null --max-time 4 http://{dst}:{port}/", timeout=15)
                got = "blocked" if rc == 28 else ("open" if rc in (0, 7, 52, 56) else f"rc={rc}")
            else:
                rc = vm(f"ping -c 1 -W 2 {dst} >/dev/null 2>&1", timeout=15)
                got = "open" if rc == 0 else "blocked"
            ok = got == want
            all_ok &= ok
            res["tests"].append({"desc": desc, "dst": f"{dst}:{port}" if port else dst, "want": want, "got": got})
            print(f"[{chip}]   {'ĐẠT' if ok else 'HỎNG'}: {desc} {dst}{':' + str(port) if port else ''}"
                  f" → {'tới được' if got == 'open' else 'bị chặn' if got == 'blocked' else got}", flush=True)
        res["isolation_ok"] = all_ok

        # Đứng yên, đo RAM. tshark chạy như lúc thu dữ liệu (analysis.py: tshark -i tap0 -w ...).
        tshark = subprocess.Popen(["tshark", "-i", "tap0", "-w", task_dir + "/idle.pcap"],
                                  stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        print(f"[{chip}] đứng yên {idle} s để đo RAM", flush=True)
        peak = last = tpeak = 0.0
        end = time.time() + idle
        while time.time() < end:
            time.sleep(2)
            last = kb_field(proc.pid, "VmRSS") or last
            peak = max(peak, kb_field(proc.pid, "VmHWM") or 0)
            # tshark gọi dumpcap làm tiến trình con: tính cả hai
            tr = kb_field(tshark.pid, "VmHWM") or 0
            for c in subprocess.run(["pgrep", "-P", str(tshark.pid)], capture_output=True, text=True).stdout.split():
                tr += kb_field(int(c), "VmHWM") or 0
            tpeak = max(tpeak, tr)
        res.update(qemu_rss_peak_mb=round(peak), qemu_rss_end_mb=round(last), tshark_peak_mb=round(tpeak),
                   python_peak_mb=round(kb_field(os.getpid(), "VmHWM") or 0))
        res["ok"] = all_ok
    except Exception as e:  # ghi lỗi vào kết quả, không để rơi
        res["error"] = f"{type(e).__name__}: {e}"
        print(f"[{chip}] LỖI: {res['error']} (xem {task_dir}/qemu.log)", flush=True)
    finally:
        if tshark:
            tshark.send_signal(signal.SIGINT)
            try:
                tshark.wait(10)
            except subprocess.TimeoutExpired:
                tshark.kill()
        if proc is not None:
            proc.kill(signal.SIGINT)        # như CIC: ngắt QEMU bằng SIGINT
            time.sleep(1)
            if proc.isalive():
                proc.terminate(force=True)
        if httpd:
            httpd.shutdown()
        log = os.path.join(var_dir(), "logs", "boottest", chip + "_qemu.log")
        if os.path.exists(task_dir + "/qemu.log"):
            shutil.copy(task_dir + "/qemu.log", log)
        shutil.rmtree(task_dir, ignore_errors=True)
        res["finished"] = datetime.datetime.now().isoformat(timespec="seconds")
        with open(result_path(chip), "w") as f:
            json.dump(res, f, ensure_ascii=False, indent=1)
    return 0 if res["ok"] else 1


# ---------------------------------------------------------------- chế độ report
def read_profile():
    vals = {}
    with open(PROFILE) as f:
        for line in f:
            m = re.match(r"^([A-Z0-9_]+)=([^#]*)", line)
            if m:
                vals[m.group(1)] = m.group(2).strip()
    return vals


def write_profile(updates):
    lines = open(PROFILE).read().splitlines(keepends=True)
    out = []
    for line in lines:
        m = re.match(r"^([A-Z0-9_]+)=([^#\n]*)(.*)$", line.rstrip("\n"))
        if m and m.group(1) in updates:
            rest = m.group(3)
            line = f"{m.group(1)}={updates[m.group(1)]}{('  ' + rest.strip()) if rest.strip() else ''}\n"
        out.append(line)
    with open(PROFILE, "w") as f:
        f.writelines(out)


def report(chips, base_used, min_avail, mem_total, server_mb, write, skip_base=False):
    results = {}
    for c in chips:
        try:
            results[c] = json.load(open(result_path(c)))
        except (OSError, ValueError):
            results[c] = {"error": "không có kết quả"}
    print()
    print(f"{'Máy IoT':<8} {'boot':>6} {'cô lập':>8} {'QEMU đỉnh':>10} {'tshark':>7} {'python':>7}  ghi chú")
    for c in chips:
        r = results[c]
        iso = "ĐẠT" if r.get("isolation_ok") else ("HỎNG" if "isolation_ok" in r else "-")
        print(f"{c:<8} {str(r.get('boot_seconds', '-')) + ' s':>6} {iso:>8} {str(r.get('qemu_rss_peak_mb', '-')) + ' MB':>10}"
              f" {str(r.get('tshark_peak_mb', '-')) + ' MB':>7} {str(r.get('python_peak_mb', '-')) + ' MB':>7}  {r.get('error') or ''}")
    good = {c: r for c, r in results.items() if r.get("qemu_rss_peak_mb")}
    peak_used = mem_total - min_avail
    print(f"\nUbuntu trước khi bật máy IoT: {base_used} MB đang dùng (MemTotal {mem_total} MB)")
    print(f"Đỉnh khi {len(good)} máy IoT chạy cùng lúc: {peak_used} MB đang dùng, tăng {peak_used - base_used} MB")
    if not good:
        return 1
    extra = [r["tshark_peak_mb"] + r["python_peak_mb"] + (server_mb or r["python_peak_mb"]) for r in good.values()]
    per_chip = round(max(extra))
    print(f"Mỗi chip thêm (tshark + analysis.py + server.py): khoảng {per_chip} MB"
          + ("" if server_mb else " (server.py chưa chạy, lấy bằng RSS python của bài thử)"))
    today = datetime.date.today().isoformat()
    upd = {}
    for c, r in good.items():
        upd[f"QEMU_RSS_{c.upper()}"] = str(r["qemu_rss_peak_mb"])
    if len(good) == 4:
        upd.update(QEMU_RSS_SRC="measured", QEMU_RSS_AT=today)
    upd.update(PER_CHIP_EXTRA=str(per_chip), PER_CHIP_EXTRA_SRC="measured", PER_CHIP_EXTRA_AT=today)
    if skip_base:
        print("Đang chạy trong container, không phải máy ảo Ubuntu: KHÔNG ghi UBUNTU_BASE (không đại diện).")
    else:
        upd.update(UBUNTU_BASE=str(base_used), UBUNTU_BASE_SRC="measured", UBUNTU_BASE_AT=today)
    if len(good) < 4:
        print("Chưa đủ 4 máy cùng lúc: chỉ cập nhật số của máy đã đo, nhãn QEMU_RSS_SRC giữ nguyên.")
    if write:
        try:
            write_profile(upd)
        except OSError as e:
            print(f"Không ghi được {PROFILE}: {e}. Repo phải thuộc user đang chạy (chown), hoặc sửa tay theo dòng dưới.")
            print("Số đo: " + ", ".join(f"{k}={v}" for k, v in upd.items()))
            return 1
        print(f"Đã ghi vào {PROFILE}: " + ", ".join(f"{k}={v}" for k, v in upd.items()))
    else:
        print("Số sẽ ghi nếu đồng ý: " + ", ".join(f"{k}={v}" for k, v in upd.items()))
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="mode", required=True)
    v = sub.add_parser("vm")
    v.add_argument("chip", choices=list(NET))
    v.add_argument("--idle", type=int, default=120)
    v.add_argument("--hostonly-ip", default="")
    r = sub.add_parser("report")
    r.add_argument("--chips", required=True)
    r.add_argument("--base-used", type=int, required=True)
    r.add_argument("--min-avail", type=int, required=True)
    r.add_argument("--mem-total", type=int, required=True)
    r.add_argument("--server-mb", type=int, default=0)
    r.add_argument("--write", action="store_true")
    r.add_argument("--skip-base", action="store_true", help="không ghi UBUNTU_BASE (vd đang chạy trong container)")
    a = ap.parse_args()
    if a.mode == "vm":
        return run_vm(a.chip, a.idle, a.hostonly_ip)
    return report(a.chips.split(","), a.base_used, a.min_avail, a.mem_total, a.server_mb, a.write, a.skip_base)


if __name__ == "__main__":
    sys.exit(main())
