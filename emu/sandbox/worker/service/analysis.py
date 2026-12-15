import fcntl
import logging
import os
import signal
import subprocess
import time
import pexpect
import ipaddress
from dataclasses import dataclass
from zipfile import ZipFile

from config.settings import app_settings

logger = logging.getLogger(__name__)


@dataclass
class ArchConfig:
    qemu_cmd_template: str
    net_iface: str
    boot_ready_prompt: str
    qemu_timeout: int
    image_zip_path: str
    image_kernel_path: str
    image_rootfs_path: str
    cd_before_analysis: bool = True
    # MIPS/MIPSEL need an extra terminal poke after DNS setup in both phases
    extra_prompt_after_dns: bool = False
    # MIPS/MIPSEL need an extra terminal poke in the phase 2 boot before the network-ready prompt
    extra_boot_prompt_phase2: bool = False
    # Set True when the network-ready prompt may not appear (e.g. x86) — timeout is tolerated
    network_ready_prompt_optional: bool = False
    # Seconds to wait after network is up in phase 2 before exfiltrating.
    # Allows time for the filesystem from phase 1 to be fully accessible after reboot.
    exfiltrate_wait: int = 0


ARCH_CONFIGS = {
    "ARM": ArchConfig(
        qemu_cmd_template=(
            'qemu-system-arm -M virt-2.9 -kernel {kernel} -no-reboot -nographic'
            ' -device virtio-net-pci -netdev tap,id=net1,ifname=tap0,script=no,downscript=no'
            ' -device virtio-net-pci,netdev=net1 -drive file={rootfs},if=virtio,format=raw'
            ' -append "root=/dev/vda"'
        ),
        net_iface="eth1",
        boot_ready_prompt="br-lan: link becomes ready",
        qemu_timeout=100,
        image_zip_path="./ARM/image.zip",
        image_kernel_path="/image/zImage",
        image_rootfs_path="/image/root.ext4",
        cd_before_analysis=False,
        extra_prompt_after_dns=False,
        extra_boot_prompt_phase2=False,
        exfiltrate_wait=0,
    ),
    "MIPS": ArchConfig(
        qemu_cmd_template=(
            'qemu-system-mips -M malta -kernel {kernel} -hda {rootfs}'
            ' -append "root=/dev/sda" -nographic -no-reboot'
            ' -device pcnet,netdev=net0 -netdev tap,id=net0,ifname=tap0,script=no,downscript=no'
        ),
        net_iface="br-lan",
        boot_ready_prompt="entered forwarding state",
        qemu_timeout=30,
        image_zip_path="./MIPS/image.zip",
        image_kernel_path="/image/vmlinux",
        image_rootfs_path="/image/root.ext4",
        cd_before_analysis=True,
        extra_prompt_after_dns=True,
        extra_boot_prompt_phase2=True,
        exfiltrate_wait=10,
    ),
    "MIPSEL": ArchConfig(
        qemu_cmd_template=(
            'qemu-system-mipsel -m 512 -kernel {kernel} -hda {rootfs}'
            ' -append "root=/dev/sda" -nographic -no-reboot'
            ' -device pcnet,netdev=net0 -netdev tap,id=net0,ifname=tap0,script=no,downscript=no'
        ),
        net_iface="br-lan",
        boot_ready_prompt="entered forwarding state",
        qemu_timeout=30,
        image_zip_path="./MIPSEL/image.zip",
        image_kernel_path="/image/vmlinux",
        image_rootfs_path="/image/root.ext4",
        cd_before_analysis=True,
        extra_prompt_after_dns=True,
        extra_boot_prompt_phase2=True,
        exfiltrate_wait=10,
    ),
    "x86": ArchConfig(
        qemu_cmd_template=(
            'qemu-system-i386 -m 512 -kernel {kernel} -hda {rootfs}'
            ' -append "root=/dev/sda" -nographic -no-reboot'
            ' -device pcnet,netdev=net0 -netdev tap,id=net0,ifname=tap0,script=no,downscript=no'
        ),
        net_iface="br-lan",
        boot_ready_prompt="entered forwarding state",
        qemu_timeout=20,
        image_zip_path="./x86/image.zip",
        image_kernel_path="/image/vmlinux",
        image_rootfs_path="/image/root.ext4",
        cd_before_analysis=True,
        extra_prompt_after_dns=False,
        extra_boot_prompt_phase2=False,
        exfiltrate_wait=10,
        network_ready_prompt_optional=True,
    ),
}


def detect_arch(binary_path: str) -> str:
    """Detect the CPU architecture of an ELF binary using the file command.
    Reads ELF magic bytes, so works on stripped and statically linked binaries."""
    result = subprocess.run(['file', binary_path], capture_output=True, text=True)
    output = result.stdout
    logger.info(f"Binary type: {output.strip()}")

    # MIPS must be checked before ARM since MIPS output never contains "ARM"
    # Endianness distinguishes MIPS (MSB, big-endian) from MIPSEL (LSB, little-endian)
    if 'MIPS' in output and 'MSB' in output:
        return 'MIPS'
    if 'MIPS' in output and 'LSB' in output:
        return 'MIPSEL'
    if 'ARM' in output:
        return 'ARM'
    if '80386' in output:
        return 'x86'

    raise ValueError(f"Unsupported or unrecognized architecture: {output.strip()}")


class Analysis:
    def __init__(self, task_id, task_dir, qemu_ip, qemu_gw, kernel_path, rootfs_path, worker):
        self.task_id = task_id
        self.task_dir = task_dir
        self.qemu_ip = qemu_ip
        self.qemu_gw = qemu_gw
        self.kernel_path = kernel_path
        self.rootfs_path = rootfs_path
        self.worker = worker
        self.worker_base_url = (
            f"http://{worker['worker_ip']}:{app_settings.port}{app_settings.app_base_url}"
        )

    def _start_qemu(self, arch: ArchConfig) -> pexpect.spawn:
        qemu_cmd = arch.qemu_cmd_template.format(kernel=self.kernel_path, rootfs=self.rootfs_path)
        logger.info("Starting QEMU...")
        proc = pexpect.spawn(qemu_cmd, encoding='utf-8', timeout=arch.qemu_timeout)
        proc.logfile = open(self.task_dir + app_settings.qemu_log_path, 'w', encoding='utf-8')
        idx = _expect_boot(proc, 'Please press Enter to activate this console.')
        if idx == 0:
            raise RuntimeError("QEMU timed out waiting for boot prompt")
        proc.sendline("")
        idx = proc.expect([pexpect.TIMEOUT, '# ', pexpect.EOF])
        if idx == 0:
            raise RuntimeError("QEMU timed out waiting for shell prompt after boot")
        logger.info("Started QEMU")
        return proc

    def _start_qemu_phase2(self, arch: ArchConfig) -> pexpect.spawn:
        """Boot QEMU for the exfiltration phase.
        MIPS/MIPSEL require an extra terminal poke after the initial prompt
        before the network-ready prompt appears."""
        proc = self._start_qemu(arch)
        if arch.extra_boot_prompt_phase2:
            proc.sendline("")
            proc.expect([pexpect.TIMEOUT, '# ', pexpect.EOF])
        return proc

    def _configure_network(self, proc: pexpect.spawn, arch: ArchConfig):
        if arch.network_ready_prompt_optional:
            idx = proc.expect([pexpect.TIMEOUT, arch.boot_ready_prompt, pexpect.EOF])
        else:
            idx = _expect_boot(proc, arch.boot_ready_prompt)
        if idx == 0 and not arch.network_ready_prompt_optional:
            raise RuntimeError("QEMU timed out waiting for network-ready prompt")
        if idx == 0:
            self._wait_iface(proc, arch)
        proc.sendline(f'ip addr add {self.qemu_ip}/24 brd + dev {arch.net_iface}')
        idx = proc.expect([pexpect.TIMEOUT, '# ', pexpect.EOF])
        if idx == 0:
            raise RuntimeError("QEMU timed out after IP assignment")
        proc.sendline(f'route add default gw {self.qemu_gw} dev {arch.net_iface}')
        idx = proc.expect([pexpect.TIMEOUT, '# ', pexpect.EOF])
        if idx == 0:
            raise RuntimeError("QEMU timed out after gateway setup")
        logger.info("Set IP in QEMU")
        proc.sendline('echo "nameserver 8.8.8.8" > /etc/resolv.conf')
        proc.expect([pexpect.TIMEOUT, '# ', pexpect.EOF])
        logger.info("Set DNS in QEMU")
        # MIPS/MIPSEL need an extra poke after DNS before the terminal is stable
        if arch.extra_prompt_after_dns:
            proc.sendline("")
            proc.expect([pexpect.TIMEOUT, '# ', pexpect.EOF])

    def _wait_iface(self, proc: pexpect.spawn, arch: ArchConfig, limit: int = 120):
        """[iot-sandbox, worker/CHANGES.md] x86 không in prompt mạng sẵn sàng, CIC chỉ chờ qemu_timeout (20 s) rồi gán IP.
        Nhiều máy x86 boot song song (QEMU không KVM) thì sau 20 s máy còn đang boot, chưa có br-lan: gán IP hỏng, curl
        không tải được mẫu, strace không tạo strace.log. Chờ trong máy tới khi cổng của bridge ở trạng thái forwarding
        (tối đa `limit` giây), trước mọi lệnh của CIC; không ảnh hưởng strace/sar (chưa bật)."""
        dev = arch.net_iface
        proc.sendline(f"i=0; until grep -qx 3 /sys/class/net/{dev}/brif/*/state 2>/dev/null"
                      f" || [ $i -ge {limit} ]; do sleep 1; i=$((i+1)); done; echo iface_wait=$i")
        idx = proc.expect([pexpect.TIMEOUT, r'iface_wait=(\d+)\r', pexpect.EOF], timeout=limit + 30)
        waited = proc.match.group(1) if idx == 1 else "?"
        proc.expect([pexpect.TIMEOUT, '# ', pexpect.EOF])
        logger.info(f"Waited {waited} s for {dev} in QEMU")

    def _run_analysis(self, proc: pexpect.spawn, arch: ArchConfig):
        if arch.cd_before_analysis:
            proc.sendline("cd /")
            proc.expect([pexpect.TIMEOUT, '# ', pexpect.EOF])

        # Keep a backup of curl in case the malware overwrites or kills it
        proc.sendline("cp /usr/bin/curl /tmp/c")
        proc.sendline("ifconfig")
        proc.expect([pexpect.TIMEOUT, '# ', pexpect.EOF])

        # Download the malware executable into the VM
        proc.sendline(
            f"/tmp/c --location '{self.worker_base_url}/get-task/{self.task_id}/file' -o exec"
        )
        idx = proc.expect([pexpect.TIMEOUT, '# ', pexpect.EOF])
        if idx == 0:
            raise RuntimeError("QEMU timed out waiting for binary download")
        logger.debug(proc.before)
        proc.sendline("chmod +x ./exec")
        idx = proc.expect([pexpect.TIMEOUT, '# ', pexpect.EOF])
        if idx == 0:
            raise RuntimeError("QEMU timed out after chmod")
        logger.debug(proc.before)
        logger.info("Got the executable inside QEMU")

        # Start network capture on the host
        net_proc = pexpect.spawn(
            f"tshark -i tap0 -w {self.task_dir}/network.pcap", encoding='utf-8', timeout=100
        )
        logger.info("Started network capture")

        # [iot-sandbox, worker/CHANGES.md] Realtime đọc RAM máy IoT (cli/ram_read.py) không đổi gì ở đây. Riêng lượt
        # chạy bật "forwarder có sẵn trong máy" (sandbox ghi file worker/<máy>/rt_agent = "cổng_strace cổng_sar"):
        # thêm 2 lệnh busybox có sẵn trong image, gửi strace.log / sar.out ra bộ thu trên IP worker (cli/rt_collect.py).
        # Bật TRƯỚC sar để sar không ghi lúc 4 tiến trình này khởi động. Không có file = chuỗi lệnh đúng CIC.
        agent = _rt_agent_ports()
        if agent:
            wip = self.worker['worker_ip']
            proc.sendline(f"tail -n +1 -F /strace.log 2>/dev/null | nc {wip} {agent[0]} >/dev/null 2>&1 &")
            proc.expect([pexpect.TIMEOUT, '# ', pexpect.EOF])
            proc.sendline(f"tail -c +1 -F /sar.out 2>/dev/null | nc {wip} {agent[1]} >/dev/null 2>&1 &")
            proc.expect([pexpect.TIMEOUT, '# ', pexpect.EOF])
            logger.info(f"Started built-in forwarder (tail | nc) → {wip}:{agent[0]},{agent[1]}")

        # Start system resource monitor inside the VM
        proc.sendline("sar -o sar.out 1 >/dev/null 2>&1 & echo $! > sar_pid")
        proc.expect([pexpect.TIMEOUT, 'root@OpenWrt:/# ', pexpect.EOF])
        logger.info(f"Started sar (PID: {proc.before.strip()})")

        # Start syscall trace and execute the malware
        proc.sendline("strace -f -tt -T -y -yy -s 2048 -o /strace.log ./exec & echo $! > strace_pid")
        _mark(self.task_dir, "strace_started")
        proc.expect([pexpect.TIMEOUT, 'root@OpenWrt:/# ', pexpect.EOF])
        logger.info(f"Started strace (PID: {proc.before.strip()})")

        # Let the malware run for the configured duration, checking for stop requests
        deadline = time.time() + app_settings.analysis_duration
        while time.time() < deadline:
            time.sleep(1)
            if os.path.exists(_STOP_FILE):
                net_proc.kill(signal.SIGINT)
                proc.kill(signal.SIGINT)
                raise AnalysisCancelled("Stop requested by user")

        proc.sendline("")
        proc.sendline("")
        proc.expect([pexpect.TIMEOUT, '# ', pexpect.EOF])
        proc.sendline("ls")
        proc.expect([pexpect.TIMEOUT, '# ', pexpect.EOF])
        logger.debug(proc.before)

        net_proc.kill(signal.SIGINT)
        logger.info("Stopped network capture")

        proc.sendline("kill -9 $(cat strace_pid)")
        proc.expect([pexpect.TIMEOUT, 'root@OpenWrt:/# ', pexpect.EOF])
        logger.debug(proc.before)
        logger.info("Killed strace")

        proc.sendline("kill -9 $(cat sar_pid)")
        proc.expect([pexpect.TIMEOUT, 'root@OpenWrt:/# ', pexpect.EOF])
        logger.debug(proc.before)
        logger.info("Killed sar")

        # [iot-sandbox] demo (SHOW_PROOF=1 trong $SBX_VAR/sandbox.conf, mặc định tắt): cho người xem thấy ngay trên console
        # mẫu còn sống trong máy IoT: tiến trình (tên đã đổi), cổng mở, kết nối đang quét. Gõ SAU khi đã dừng strace / sar /
        # bắt gói nên không đổi dữ liệu thu được; lượt dài thêm vài giây
        if _show_proof():
            proc.sendline(PROOF_CMD)
            proc.expect([pexpect.TIMEOUT, 'SBX_PROOF_END', pexpect.EOF], timeout=30)
            logger.info("Printed proof (ps / netstat)")

        # sandbox: ghi hẳn strace.log / sar.out xuống đĩa trước khi tắt (CIC chỉ chờ post_analysis_wait; khi 3 QEMU cùng
        # chạy, writeback của máy IoT có lúc chưa kịp → pha 2 đọc ra file 0 byte, gặp 2026-10-24 ARM). Sau khi đã dừng
        # strace / sar / bắt gói nên không đổi dữ liệu thu được
        # Chờ đúng dấu "SBX_SYNCED" (sync xong mới in), tối đa 60 s: mẫu vẫn chạy sau khi giết strace thì sync chậm, chờ
        # theo prompt dễ khớp nhầm (đêm 25/10: 6/180 lượt nặng mất 2–14 % đuôi strace.log vì tắt máy khi sync chưa xong).
        # Không thấy dấu thì chờ ít nhất 30 s như CIC
        proc.sendline("sync; echo SBX_SYN''CED")
        synced = proc.expect([pexpect.TIMEOUT, 'SBX_SYNCED', pexpect.EOF], timeout=60) == 1
        logger.info("Synced guest disk" if synced else "sync not confirmed in 60 s")

        # Wait for the VM filesystem to flush captured files before shutdown
        time.sleep(app_settings.post_analysis_wait if synced else max(30, app_settings.post_analysis_wait))

    def _exfiltrate(self, proc: pexpect.spawn, arch: ArchConfig):
        # Wait for the rebooted filesystem to fully settle before reading captured files
        if arch.exfiltrate_wait > 0:
            time.sleep(arch.exfiltrate_wait)
            proc.sendline("cd /")
            proc.expect([pexpect.TIMEOUT, '# ', pexpect.EOF])
            proc.sendline("ls")
            proc.expect([pexpect.TIMEOUT, '# ', pexpect.EOF])
            logger.debug(proc.before)

        logger.info("Uploading strace...")
        proc.sendline(
            f"curl --location '{self.worker_base_url}/update-task/{self.task_id}/strace'"
            f" --form 'file=@/strace.log'"
        )
        proc.expect([pexpect.TIMEOUT, '# ', pexpect.EOF])
        logger.debug(proc.before)

        logger.info("Uploading sar...")
        proc.sendline(
            f"curl --location '{self.worker_base_url}/update-task/{self.task_id}/sar'"
            f" --form 'file=@/sar.out'"
        )
        proc.expect([pexpect.TIMEOUT, '# ', pexpect.EOF])
        logger.debug(proc.before)

    def behaviour_analysis(self, arch: ArchConfig):
        # Phase 1: Boot VM, execute malware, capture strace/sar/network data
        _check_stop()
        proc = self._start_qemu(arch)
        for key, cmd in (("NTP_OFF", NTP_OFF_CMD), ("NTP_LATE", NTP_LATE_CMD)):
            if _conf_chip(key):
                proc.sendline(cmd)
                proc.expect([pexpect.TIMEOUT, '# ', pexpect.EOF])
                logger.info("sysntpd: %s", key)
        self._configure_network(proc, arch)
        self._run_analysis(proc, arch)
        logger.info("Shutting down QEMU...")
        proc.kill(signal.SIGINT)
        _wait_exit(proc)
        logger.info("QEMU shutdown complete")

        # sandbox (worker/CHANGES.md): EXFILTRATE=disk đọc thẳng strace.log / sar.out từ ổ đĩa ảo pha 1 (debugfs), bỏ boot
        # lại pha 2 (đo 2026-10-24: pha 2 tốn 25–75 s mỗi mẫu, và mẫu phá máy IoT làm mất cả lượt). Lấy không được thì
        # chạy pha 2 như CIC.
        if app_settings.exfiltrate == "disk" and _disk_exfiltrate(self.task_dir, self.rootfs_path):
            logger.info("Read strace.log / sar.out from the phase 1 disk (no phase 2 boot)")
            return

        # Phase 2: Reboot VM to exfiltrate captured log files.
        # Files are read from the same virtual disk written in phase 1.
        _check_stop()
        proc = self._start_qemu_phase2(arch)
        self._configure_network(proc, arch)
        self._exfiltrate(proc, arch)
        logger.info("Shutting down QEMU...")
        proc.kill(signal.SIGINT)
        _wait_exit(proc)              # lượt kế tiếp trên máy này bật QEMU mới ngay sau khi nhả khoá
        logger.info("QEMU shutdown complete")


BOOT_EXTRA_WAIT = 120


def _disk_exfiltrate(task_dir, rootfs):
    """[iot-sandbox] Chép /strace.log, /sar.out của ổ đĩa máy IoT (đã tắt) vào task_dir, đúng chỗ update-task ghi.
    QEMU bị tắt kiểu rút điện nên journal ext4 có thể chưa ghi vào chỗ chính: e2fsck chỉ chạy lại journal (như kernel
    làm khi boot pha 2), rồi debugfs đọc. Ổ đĩa là bản giải nén riêng của lượt này, xoá sau lượt. True nếu đủ 2 file."""
    subprocess.run(["e2fsck", "-fy", "-E", "journal_only", rootfs], capture_output=True, timeout=120)
    ok = True
    for name in ("strace.log", "sar.out"):
        out = os.path.join(task_dir, name)
        subprocess.run(["debugfs", "-R", f"dump /{name} {out}", rootfs], capture_output=True, timeout=120)
        if not (os.path.isfile(out) and os.path.getsize(out)):
            ok = False
    return ok


def _expect_boot(proc: pexpect.spawn, pattern: str) -> int:
    """[iot-sandbox, worker/CHANGES.md] Chờ 1 prompt lúc boot như CIC (qemu_timeout); hết giờ thì chờ thêm tối đa
    BOOT_EXTRA_WAIT giây cùng prompt đó trước khi bỏ lượt. Nhiều máy QEMU boot cùng lúc (không KVM) chậm hơn 1 máy mỗi
    container của CIC: MIPS/MIPSEL quá 30 s là bỏ. Không gửi thêm lệnh nào vào máy."""
    idx = proc.expect([pexpect.TIMEOUT, pattern, pexpect.EOF])
    if idx == 0:
        logger.info(f"Boot slow: still waiting for {pattern!r} (up to {BOOT_EXTRA_WAIT} s more)")
        idx = proc.expect([pexpect.TIMEOUT, pattern, pexpect.EOF], timeout=BOOT_EXTRA_WAIT)
    return idx


_LOCK_FILE = "/tmp/sandbox_worker.lock"
_STOP_FILE = "/tmp/sandbox_stop_requested"


class AnalysisCancelled(RuntimeError):
    """Raised when a stop is requested via the /stop endpoint."""
    pass


def request_stop():
    """Create the stop-signal file. Called by the server process."""
    open(_STOP_FILE, 'w').close()


def clear_stop():
    """Remove the stop-signal file. Called by the poller before each task."""
    try:
        os.remove(_STOP_FILE)
    except FileNotFoundError:
        pass


def _check_stop():
    if os.path.exists(_STOP_FILE):
        raise AnalysisCancelled("Stop requested by user")


def _wait_exit(proc: pexpect.spawn, timeout: float = 30):
    """[iot-sandbox, worker/CHANGES.md] Chờ QEMU pha 1 thoát hẳn (nhả tap0) trước khi bật pha 2. CIC bật pha 2 ngay sau
    SIGINT; khi nhiều QEMU chạy cùng lúc, QEMU cũ thoát chậm → QEMU mới báo "could not configure /dev/net/tun (tap0):
    Device or resource busy", pha 2 không có máy, mất strace.log + sar.out. Quá timeout thì giết hẳn."""
    deadline = time.time() + timeout
    while proc.isalive() and time.time() < deadline:
        time.sleep(0.2)
    if proc.isalive():
        proc.terminate(force=True)


def _mark(task_dir, name):
    """[iot-sandbox, worker/CHANGES.md] Ghi giờ Ubuntu (epoch) vào <task_dir>/<name>: mốc 0 của thời gian phát hiện
    (cli/edge_ndjson.py, run_start) theo đồng hồ Ubuntu, vì đồng hồ máy IoT trôi khi nhiều QEMU chạy cùng lúc. Chỉ ghi
    file phía Ubuntu, không gửi gì vào máy."""
    try:
        with open(os.path.join(task_dir, name), "w") as f:
            f.write(f"{time.time():.6f}\n")
    except OSError:
        pass


def _rt_agent_ports():
    """[iot-sandbox] (cổng strace, cổng sar) nếu lượt này bật forwarder có sẵn trong máy, không thì None.
    File $SBX_VAR/worker/$SBX_SLOT/rt_agent do lệnh sandbox ghi trước khi gửi mẫu, xoá khi lấy xong log."""
    path = os.path.join(os.environ.get("SBX_VAR", ""), "worker", os.environ.get("SBX_SLOT", ""), "rt_agent")
    try:
        ports = [int(x) for x in open(path).read().split()]
    except (OSError, ValueError):
        return None
    return ports if len(ports) == 2 and all(1024 < p < 65536 for p in ports) else None


# uci: S98sysntpd / trigger reload sau đó không bật lại ntpd (lúc vào shell S98 thường chưa chạy); stop: nếu đã chạy
NTP_OFF_CMD = "uci set system.ntp.enabled=0; uci commit system; /etc/init.d/sysntpd stop"
# hoãn: tắt như trên, rồi chạy nền chờ lệnh của CIC ghi 8.8.8.8 vào resolv.conf và netifd ghi lại 127.0.0.1 (~5 s sau)
# mới bật ntpd → ntpd luôn hỏi DNS qua dnsmasq loopback (im, như dataset), không lọt ra mạng trong 5 s đó (31/10)
NTP_LATE_CMD = (NTP_OFF_CMD + "; (until grep -q 8.8.8.8 /tmp/resolv.conf; do sleep 1; done;"
                " until grep -q 127.0.0.1 /tmp/resolv.conf; do sleep 1; done;"
                " uci set system.ntp.enabled=1; uci commit system; /etc/init.d/sysntpd start) >/dev/null 2>&1 &")


# ps bỏ luồng nhân ([kthreadd]...); netstat của BusyBox, thiếu thì /proc/net/tcp; đếm kết nối ESTABLISHED|SYN_SENT (responder
# của sandbox trả SYN-ACK giả nên kết nối quét hiện ESTABLISHED, gói vẫn chỉ tới gateway ngõ cụt)
PROOF_CMD = ("echo '===== SBX: tien trinh trong may IoT ====='; ps w | grep -v ' [[]' | grep -v 'ps w'; "
             "echo '===== SBX: cong mo / ket noi ====='; "
             "(netstat -antu 2>/dev/null || cat /proc/net/tcp /proc/net/udp) | grep -v TIME_WAIT | head -30; "
             "echo \"===== SBX: tong ket noi TCP mau dang mo: $(netstat -ant 2>/dev/null | grep -cE 'ESTABLISHED|SYN_SENT')"
             " (cong 23: $(netstat -ant 2>/dev/null | grep -E 'ESTABLISHED|SYN_SENT' | grep -c ':23 ')) =====\"; "
             "echo SBX_PROOF_''END")


def _show_proof():
    """[iot-sandbox] SHOW_PROOF=1 trong $SBX_VAR/sandbox.conf (đọc mỗi lượt: bật / tắt không cần khởi động lại worker)."""
    try:
        lines = open(os.path.join(os.environ.get("SBX_VAR", ""), "sandbox.conf")).read().splitlines()
    except OSError:
        return False
    v = [ln.split("=", 1)[1].strip().strip('"') for ln in lines if ln.startswith("SHOW_PROOF=")]
    return bool(v) and v[-1] == "1"


def _conf_chip(key):
    """[iot-sandbox] True nếu chip của máy này có trong <key>="chip ..." của $SBX_VAR/responder.conf (NTP_OFF, NTP_LATE)."""
    try:
        lines = open(os.path.join(os.environ.get("SBX_VAR", ""), "responder.conf")).read().splitlines()
    except OSError:
        return False
    v = [ln.split("=", 1)[1].strip('"') for ln in lines if ln.startswith(key + "=")]
    return bool(v) and os.environ.get("SBX_CHIP", "") in v[-1].split()


def dynamic_analysis(task_id, task_dir="", worker={}):
    with open(_LOCK_FILE, 'w') as _lock:
        try:
            fcntl.flock(_lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            raise RuntimeError("Another analysis is already running on this worker")
        _run_analysis_locked(task_id, task_dir, worker)


def _run_analysis_locked(task_id, task_dir="", worker={}):
    logger.info(f"Starting task: {task_id}")

    binary_path = task_dir + "/" + task_id
    arch_name = detect_arch(binary_path)
    logger.info(f"Detected architecture: {arch_name}")

    arch_config = ARCH_CONFIGS[arch_name]

    qemu_ip = str(ipaddress.IPv4Address(worker["worker_ip"]) + 1)
    qemu_gw = str(ipaddress.ip_network(qemu_ip + '/24', strict=False).network_address + 1)

    with ZipFile(arch_config.image_zip_path, 'r') as z:
        z.extractall(path=task_dir)

    kernel_path = task_dir + arch_config.image_kernel_path
    rootfs_path = task_dir + arch_config.image_rootfs_path

    analysis = Analysis(task_id, task_dir, qemu_ip, qemu_gw, kernel_path, rootfs_path, worker)
    analysis.behaviour_analysis(arch_config)
