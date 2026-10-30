"""Thăm dò sysntpd trong máy x86 (không chạy mẫu): boot đúng lệnh QEMU + các bước mạng của analysis.py, rồi mỗi 5 s ghi
uptime khách, PID ntpd; đầu + cuối in resolv.conf / netstat -anu; cuối cùng in logread phần ntpd / procd. Chạy trong netns của máy (sandbox_worker.sh --run).
  sudo bash cli/sandbox_worker.sh x86 --run python ntp_probe.py <số giây theo dõi> [off | late: như NTP_OFF / NTP_LATE]
"""
import os
import shutil
import subprocess
import sys
import time
from zipfile import ZipFile

import pexpect

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "worker"))
from service.analysis import ARCH_CONFIGS, NTP_LATE_CMD, NTP_OFF_CMD  # noqa: E402

arch = ARCH_CONFIGS["x86"]
watch = int(sys.argv[1]) if len(sys.argv) > 1 else 240
d = "/tmp/ntpprobe"
shutil.rmtree(d, ignore_errors=True)
with ZipFile(arch.image_zip_path) as z:
    z.extractall(d)
t0 = time.time()
p = pexpect.spawn(arch.qemu_cmd_template.format(kernel=d + arch.image_kernel_path, rootfs=d + arch.image_rootfs_path),
                  encoding="utf-8", timeout=arch.qemu_timeout)
el = lambda: f"{time.time() - t0:6.1f}"
p.expect("Please press Enter to activate this console.", timeout=120)
p.sendline("")
p.expect("# ")
print(el(), "shell")
mode = {"off": NTP_OFF_CMD, "late": NTP_LATE_CMD}.get((sys.argv[2:] or [""])[0])
if mode:
    p.sendline(mode)
    p.expect("# ")
    print(el(), "đã gửi", sys.argv[2])
cap = subprocess.Popen(["tshark", "-q", "-i", "tap0", "-w", d + "/net.pcap"], stderr=subprocess.DEVNULL)
fwd = p.expect([pexpect.TIMEOUT, arch.boot_ready_prompt])        # như _configure_network: chờ tối đa qemu_timeout
print(el(), "forwarding" if fwd else "không thấy forwarding (chờ hết qemu_timeout)")
for cmd in ("ip addr add 192.168.63.3/24 brd + dev br-lan", "route add default gw 192.168.63.1 dev br-lan",
            'echo "nameserver 8.8.8.8" > /etc/resolv.conf', "cd /"):
    p.sendline(cmd)
    p.expect("# ")
print(el(), "mạng xong (≈ lúc analysis.py bắt gói)")
DIAG = ("ls -l /etc/resolv.conf; cat /etc/resolv.conf /tmp/resolv.conf* 2>&1; uci show system.ntp; ps w | grep -E '[n]tpd|[d]nsmasq';"
        " netstat -anu; echo DIAG_END")


def diag(tag):   # ntpd hỏi DNS ở đâu (loopback / ra mạng), socket UDP với ai
    p.sendline(DIAG)
    p.expect("DIAG_END\r")
    p.expect("DIAG_END")
    print(el(), tag, p.before)
    p.expect("# ")


diag("chẩn đoán đầu")
end = time.time() + watch
while time.time() < end:
    p.sendline("echo U=$(cut -d' ' -f1 /proc/uptime) P=$(pidof ntpd) R=$(grep -m1 nameserver /tmp/resolv.conf)X")
    p.expect(r"U=(\S+) P=(.*?) R=(.*?)X\r")
    print(el(), "uptime", p.match.group(1), "ntpd", p.match.group(2) or "-", "|", p.match.group(3))
    p.expect("# ")
    time.sleep(5)
diag("chẩn đoán cuối")
p.sendline("logread | grep -iE 'ntpd|sysntpd|procd|netifd' | tail -40; echo LOG_END")
p.expect("LOG_END\r")
p.expect("LOG_END")
print(p.before)
p.kill(9)
cap.terminate()
cap.wait()
out = subprocess.run(["tshark", "-r", d + "/net.pcap", "-Y", "ntp || dns.qry.name contains ntp", "-T", "fields",
                      "-e", "frame.time_epoch", "-e", "_ws.col.Info"], capture_output=True, text=True).stdout
for line in out.splitlines():
    t, info = line.split("	", 1)
    print(f"{float(t) - t0:6.1f}", info)
shutil.rmtree(d, ignore_errors=True)
