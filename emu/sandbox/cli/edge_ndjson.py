"""Luồng NDJSON v1 cho pipeline sống của Tâm (docs/research_notes/Tâm/kien_truc_pipeline_thoi_gian_thuc.md mục 9).

realtime.py gọi các hàm dưới đây trong lúc đọc 1 lượt chạy mẫu; mỗi sự kiện 1 dòng JSON (UTF-8), luôn ghi vào
live/<máy>/<sha>/edge.ndjson (phát lại được), và gửi thêm tới RT_EDGE nếu đặt trong sandbox.conf:
  RT_EDGE="127.0.0.1:9100"           TCP (máy biên nghe, forwarder kết nối tới)
  RT_EDGE="unix:/run/iot-edge.sock"  Unix socket
Máy biên chưa nghe / rớt kết nối thì vẫn ghi file, sự kiện không gửi được thì đếm (`dropped`), thử nối lại mỗi 2 s.

Sự kiện (mọi sự kiện có v, type, chip, slot, run_id, t_host = giờ Ubuntu lúc forwarder có dữ liệu):
  run_start   sha256, run_kind, fake_net, read (ram | agent | disk), cfg (ANALYSIS_DURATION...),
              t_exec_host: giờ Ubuntu lúc worker gửi lệnh `strace ... ./exec` (data/<sha>/strace_started) = MỐC 0 của
              thời gian phát hiện; t_host của run_start = t_exec_host. Không có file (worker cũ) thì phát lúc thấy dòng
              strace đầu, t_exec_host = null. t_guest_exec: giờ máy IoT trên dòng execve đầu (khi đã thấy)
  strace      seq, line (nguyên văn `strace -f -tt -T -y -yy`), t_guest (HH:MM:SS.us trên dòng, giờ máy IoT)
  sar         seq, t_guest ("YYYY-MM-DD HH:MM:SS" của bản ghi), row: 1 bản ghi đã giải mã bằng sadf 12.7.9 và làm phẳng
              đúng tên cột dataset (convert/sar_table.flatten) — máy biên không cần sadf
  pcap_window seq, row: 39 đặc trưng của 1 cửa sổ 10 gói như dataset (convert/pcap_windows, giống pcap2csv CICIoT2023,
              đã bỏ gói của forwarder trong máy nếu read = agent), t_pkt_last: giờ gói cuối (giờ Ubuntu, tshark)
  heartbeat   mỗi ~1 s: số dòng/bản ghi/cửa sổ đã phát, dropped
  run_end     reason, tổng số, verified (đã đối chiếu strace.log pha 2), t_guest_offset_s cuối
t_guest_offset_s: giờ Ubuntu − giờ máy IoT, ước lượng = min(t_host − t_guest) trên mọi dòng strace đã nhận (cận trên).
CHỈ để tham khảo: khi 3–4 QEMU chạy cùng lúc không KVM, đồng hồ máy IoT trôi −3…+14 s trong 1 lượt (đo 2026-10-22),
nên thời gian phát hiện tính bằng t_host − t_exec_host, không bằng giờ máy IoT.
Lượt read = agent: cột mạng sar còn lưu lượng của forwarder (convert/sar_agent.py trừ được khi convert, chưa trừ sống):
nên dùng read = ram cho pipeline sống.
"""
import calendar
import json
import os
import socket
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "convert"))
import pcap_windows  # noqa: E402
import sar_table  # noqa: E402

V = 1
RECONNECT_S = 2.0
MAX_PENDING = 20000          # sự kiện chờ gửi tối đa khi máy biên chậm; quá thì bỏ cũ nhất và đếm


class _Socket:
    def __init__(self, spec):
        self.spec, self.sock, self.next_try = spec, None, 0.0
        self.pending, self.sent, self.dropped, self.error = [], 0, 0, None

    def _connect(self):
        if self.spec.startswith("unix:"):
            s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            s.settimeout(2)
            s.connect(self.spec[5:])
        else:
            host, _, port = self.spec.rpartition(":")
            s = socket.create_connection((host, int(port)), timeout=2)
        s.settimeout(5)
        return s

    def send(self, lines):
        self.pending += lines
        if len(self.pending) > MAX_PENDING:
            self.dropped += len(self.pending) - MAX_PENDING
            self.pending = self.pending[-MAX_PENDING:]
        if self.sock is None:
            if time.time() < self.next_try:
                return
            try:
                self.sock = self._connect()
            except OSError as ex:
                self.error, self.next_try = f"{type(ex).__name__}: {ex}"[:200], time.time() + RECONNECT_S
                return
        try:
            self.sock.sendall("".join(self.pending).encode())
            self.sent += len(self.pending)
            self.pending = []
        except OSError as ex:
            self.error, self.next_try = f"{type(ex).__name__}: {ex}"[:200], time.time() + RECONNECT_S
            self.close()

    def close(self):
        if self.sock is not None:
            try:
                self.sock.close()
            except OSError:
                pass
            self.sock = None


def _guest_epoch(hms, ref):
    """'HH:MM:SS.us' (giờ máy IoT, UTC) → epoch, lấy ngày gần ref nhất (qua nửa đêm)."""
    h, m, s = hms.split(":")
    day = ref - ref % 86400
    t = day + int(h) * 3600 + int(m) * 60 + float(s)
    return min((t - 86400, t, t + 86400), key=lambda x: abs(x - ref))


class EdgeStream:
    def __init__(self, path, target, slot, chip, sha, run_kind, fake_net, read, cfg, agent=None, marker=None):
        """agent: (cổng, IP máy IoT, IP worker) nếu lượt bật forwarder trong máy (để bỏ gói của nó khỏi cửa sổ pcap).
        marker: file worker ghi giờ Ubuntu lúc gửi lệnh strace (data/<sha>/strace_started)."""
        self.marker = marker
        os.makedirs(os.path.dirname(path), exist_ok=True)
        self.f = open(path, "a")
        self.path = path
        self.sock = _Socket(target) if target else None
        start = time.time()
        self.base = {"v": V, "chip": chip, "slot": slot,
                     "run_id": f"{slot}-{time.strftime('%Y%m%d%H%M%S', time.gmtime(start))}-{sha[:8]}"}
        self.head = {"sha256": sha, "run_kind": run_kind, "fake_net": bool(fake_net), "read": read, "cfg": cfg}
        self.seq = {"strace": 0, "sar": 0, "pcap_window": 0}
        self.started = False
        self.offset = None
        self.t_exec = None
        self.first = {}           # nguồn → giờ Ubuntu lúc bản ghi đầu tiên tới (summary: tới sau mốc 0 bao lâu)
        self.first_pkt = None     # giờ bắt gói đầu (tshark trên tap0, đồng hồ Ubuntu)
        self.target = target or None
        self.last_beat = 0.0
        skip = pcap_windows.agent_skip(tuple(agent[0]), (agent[1], agent[2])) if agent else None
        self.win = pcap_windows.Windower(skip)
        self._last_pkt = None
        self.buf = []

    def _ev(self, typ, t_host, **kw):
        self.buf.append(json.dumps(dict(self.base, type=typ, t_host=round(t_host, 6), **kw), ensure_ascii=False,
                                   allow_nan=False, default=str) + "\n")

    def marker_time(self):
        try:
            return float(open(self.marker).read()) if self.marker else None
        except (OSError, ValueError):
            return None

    def start(self, t_exec_host=None, t_host=None, guest_time=None):
        """run_start: gọi khi thấy data/<sha>/strace_started (t_exec_host), hoặc lúc dòng strace đầu tới (dự phòng:
        đọc lại file mốc trước, vì dòng strace đầu có thể tới trước vòng đọc kế tiếp thấy file)."""
        if self.started:
            return
        if t_exec_host is None:
            t_exec_host = self.marker_time()
        self.started = True
        self.t_exec = t_exec_host
        self._ev("run_start", t_exec_host if t_exec_host is not None else t_host,
                 t_exec_host=None if t_exec_host is None else round(t_exec_host, 6), t_guest_exec=guest_time,
                 **self.head)

    def strace(self, line, t_host, guest_time):
        if guest_time:
            off = t_host - _guest_epoch(guest_time, t_host)
            self.offset = off if self.offset is None else min(self.offset, off)
        self.start(t_host=t_host, guest_time=guest_time)
        self.first.setdefault("strace", t_host)
        self.seq["strace"] += 1
        self._ev("strace", t_host, seq=self.seq["strace"], line=line, t_guest=guest_time)

    def sar(self, rec, t_host):
        row = sar_table.flatten(rec)
        self.first.setdefault("sar", t_host)
        self.seq["sar"] += 1
        self._ev("sar", t_host, seq=self.seq["sar"], t_guest=row.get("timestamp"),
                 row={k: v for k, v in row.items() if k != "timestamp"})

    def _windows(self, rows, t_host):
        for r in rows:
            self.seq["pcap_window"] += 1
            self.first.setdefault("pcap_window", t_host)
            r = {k: (None if isinstance(v, float) and (v != v or v in (float("inf"), float("-inf"))) else v)
                 for k, v in r.items()}
            # Rate = inf (cửa sổ 1 gói) / Std = NaN như dataset: JSON không có inf/NaN → null + cờ
            self._ev("pcap_window", t_host, seq=self.seq["pcap_window"], row=r, t_pkt_last=self._last_pkt)

    def packet(self, sec, usec, buf, t_host):
        self._last_pkt = sec + usec / 1e6
        if self.first_pkt is None:
            self.first_pkt = self._last_pkt
        self._windows(self.win.feed(sec, usec, buf), t_host)

    def tick(self, t_host):
        if t_host - self.last_beat >= 1.0:
            self.last_beat = t_host
            self._ev("heartbeat", t_host, strace_lines=self.seq["strace"], sar_records=self.seq["sar"],
                     pcap_windows=self.seq["pcap_window"], dropped=self.sock.dropped if self.sock else 0)
        self.flush()

    def flush(self):
        if not self.buf:
            return
        self.f.writelines(self.buf)
        self.f.flush()
        if self.sock:
            self.sock.send(self.buf)
        self.buf = []

    def end(self, t_host, reason, verified):
        self._windows(self.win.finish(), t_host)
        self._ev("run_end", t_host, reason=reason, verified=verified, strace_lines=self.seq["strace"],
                 sar_records=self.seq["sar"], pcap_windows=self.seq["pcap_window"],
                 t_guest_offset_s=None if self.offset is None else round(self.offset, 3),
                 dropped=self.sock.dropped if self.sock else 0)
        self.flush()
        self.f.close()
        if self.sock:
            self.sock.close()
        t0 = self.t_exec

        def after(t):
            return None if t is None or t0 is None else round(t - t0, 3)
        # path: tên file trong thư mục live/ của lượt (thư mục được chuyển sang runs/<chip>/<sha>/live/ khi xong).
        # target null = RT_EDGE trống: chỉ ghi file, chưa gửi tới máy biên
        return {"path": os.path.basename(self.path), "run_id": self.base["run_id"], "target": self.target,
                "sent": self.sock.sent if self.sock else 0, "dropped": self.sock.dropped if self.sock else 0,
                "error": self.sock.error if self.sock else None,
                "records": dict(self.seq), "t_exec_host": t0,
                # cho pipeline sống (Tâm mục 14 câu 4, 11): mỗi nguồn tới máy biên sau mốc 0 bao lâu (giờ Ubuntu);
                # first_packet: gói đầu trên tap0 sau mốc 0 (dataset đếm giờ pcap từ gói đầu nên thiếu đoạn này)
                "after_exec_s": {k: after(self.first.get(k)) for k in ("strace", "sar", "pcap_window")},
                "first_packet_after_exec_s": after(self.first_pkt),
                "t_guest_offset_s": None if self.offset is None else round(self.offset, 3)}
