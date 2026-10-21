#!/usr/bin/env python3
"""Thí nghiệm: đọc /strace.log và sar.out từ file root.ext4 phía host trong lúc máy ARM (lệnh QEMU của CIC) đang chạy.
Không có tap0 trong container nên thay netdev tap bằng user,restrict=on (chỉ cho thí nghiệm, 2 card virtio giữ nguyên).
Đo: kích thước file nhìn thấy từ host theo thời gian, bằng 2 cách
  A) debugfs thẳng trên image đang chạy (không replay journal)
  B) chép image ra file tạm + e2fsck -E journal_only (replay journal) rồi debugfs
và dòng strace cuối cùng thấy được (giờ -tt trong máy ảo) so với giờ máy ảo lúc đó → độ trễ.
Chương trình chạy dưới strace là vòng lặp lành tính (`ls /` mỗi giây), không phải mẫu mã độc.

  python3 rt_probe.py <thư mục image đã giải nén> <out.json> [số giây] ["lệnh chạy trước sar/strace"]
  vd biến thể hạ thời gian ghi đĩa:
  python3 rt_probe.py /tmp/arm/image out.json 120 "echo 100 > /proc/sys/vm/dirty_expire_centisecs; echo 100 > /proc/sys/vm/dirty_writeback_centisecs"
Image bị ghi trong lúc chạy: giải nén mới từ emu/cic_images/ARM/image.zip cho mỗi lần thử. Kết quả: docs/handoff_2026-10-21_realtime.md.
"""
import json, os, re, shutil, subprocess, sys, time
import pexpect

img_dir, out_json, dur = sys.argv[1], sys.argv[2], int(sys.argv[3]) if len(sys.argv) > 3 else 60
rootfs = os.path.join(img_dir, "root.ext4")
kernel = os.path.join(img_dir, "zImage")
sar_path = "/sar.out"     # shell của máy IoT đứng ở / (pwd in ra /)
pre = sys.argv[4] if len(sys.argv) > 4 else ""   # lệnh chạy trước sar/strace (biến thể hạ dirty_expire)
cmd = (f'qemu-system-arm -M virt-2.9 -kernel {kernel} -no-reboot -nographic'
       f' -device virtio-net-pci -netdev user,id=net1,restrict=on'
       f' -device virtio-net-pci,netdev=net1 -drive file={rootfs},if=virtio,format=raw -append "root=/dev/vda"')
p = pexpect.spawn("/bin/bash", ["-c", cmd], encoding="utf-8", timeout=200, codec_errors="replace")
p.logfile_read = open(out_json + ".console.log", "w")
p.expect("Please press Enter to activate this console.")
p.sendline("")
p.expect("# ")
time.sleep(20)                     # chờ boot xong hẳn (giống analysis.py chờ br-lan)
p.sendline("")
p.expect("# ")
p.sendline("date +%s; cat /proc/sys/vm/dirty_expire_centisecs /proc/sys/vm/dirty_writeback_centisecs; mount | grep ' / '; pwd")
p.expect("# ")
print(p.before, flush=True)
m = re.search(r"^(\d{10})\s*$", p.before, re.M)
guest_minus_host = int(m.group(1)) - time.time() if m else 0.0
if pre:
    p.sendline(pre); p.expect("# ")
p.sendline("sar -o sar.out 1 >/dev/null 2>&1 & echo $! > sar_pid")
p.expect("# ")
# chương trình lành tính: mỗi 0,5 s 1 lời gọi hệ thống có thể nhận ra (ls /)
p.sendline("strace -f -tt -T -y -yy -s 2048 -o /strace.log sh -c 'while true; do ls / >/dev/null; sleep 1; done' & echo $! > strace_pid")
p.expect("# ")
t_start = time.time()

TMP = out_json + ".copy.ext4"


def dbg(image, path):
    r = subprocess.run(["debugfs", "-R", f"stat {path}", image], capture_output=True, text=True)
    m = re.search(r"Size: (\d+)", r.stdout)
    return int(m.group(1)) if m else None


def last_strace_ts(image):
    r = subprocess.run(["debugfs", "-R", "cat /strace.log", image], capture_output=True, text=True, errors="replace")
    ts = re.findall(r"^\d+\s+(\d\d:\d\d:\d\d\.\d+)", r.stdout, re.M)
    return ts[-1] if ts else None, len(r.stdout.splitlines())


def hms_to_epoch(hms, ref):
    h, mi, s = hms.split(":")
    lt = time.gmtime(ref)
    base = time.mktime((lt.tm_year, lt.tm_mon, lt.tm_mday, 0, 0, 0, 0, 0, -1)) - time.timezone
    return base + int(h) * 3600 + int(mi) * 60 + float(s)


rows = []
while time.time() - t_start < dur:
    t = time.time()
    a_strace, a_sar = dbg(rootfs, "/strace.log"), dbg(rootfs, sar_path)
    a_ts, a_lines = last_strace_ts(rootfs)
    t1 = time.time()
    shutil.copyfile(rootfs, TMP)
    subprocess.run(["e2fsck", "-E", "journal_only", "-y", TMP], capture_output=True)
    b_strace, b_sar = dbg(TMP, "/strace.log"), dbg(TMP, sar_path)
    b_ts, b_lines = last_strace_ts(TMP)
    t2 = time.time()
    guest_now = t + guest_minus_host
    row = {"t": round(t - t_start, 1), "A_strace": a_strace, "A_sar": a_sar, "A_lines": a_lines,
           "A_lag": round(guest_now - hms_to_epoch(a_ts, guest_now), 1) if a_ts else None,
           "B_strace": b_strace, "B_sar": b_sar, "B_lines": b_lines,
           "B_lag": round(guest_now - hms_to_epoch(b_ts, guest_now), 1) if b_ts else None,
           "A_cost_s": round(t1 - t, 2), "B_cost_s": round(t2 - t1, 2)}
    rows.append(row)
    print(json.dumps(row), flush=True)
    time.sleep(max(0, 2 - (time.time() - t)))

# đối chứng: kích thước thật trong máy ảo lúc cuối
p.sendline("ls -l /strace.log " + sar_path)
p.expect("# ")
print("guest:", p.before, flush=True)
p.sendline("kill -9 $(cat strace_pid); kill -9 $(cat sar_pid)")
p.expect("# ")
p.kill(9)
os.remove(TMP)
json.dump({"guest_minus_host": guest_minus_host, "rows": rows}, open(out_json, "w"), indent=1)
