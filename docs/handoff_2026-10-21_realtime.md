# Handoff 2026-10-21: nhánh `feature/realtime` (Quang)

Nhánh tách từ `claude/nifty-babbage-cjs2wu` (commit `7359bc4`). Phần mạng đổi ở commit `aaaa741`; lệnh `sandbox`,
script cài, `lab`, tài liệu đổi theo ở lần 2 cùng ngày (mục 4, mục 7). **Chưa chạy worker + QEMU thật qua đường mạng
mới**: trước khi merge, chạy trên VMware Ubuntu `sandbox check` rồi `sandbox selftest arm arm-2 arm-3 --inetsim` và
`sandbox selftest` (mục 7.3).

## 1. Mục tiêu

1. **Mạng giả (INetSim)** để máy IoT có phản hồi DNS/HTTP/IRC/... thay vì chỉ có gói hỏi đi. Không dùng Internet
   thật vì không có phòng lab và người chịu trách nhiệm. Chỉ bật **lúc chạy mẫu** (`sandbox run --inetsim`), không bật
   sẵn khi dựng mạng hay sửa cấu hình. Mặc định tắt.
2. **Nhiều máy IoT mỗi chip** cho giống dataset: CIC nhân bản `sandbox-worker-N` trong `docker-compose.yml`, chạy
   theo đợt từng chip, trung vị 3 máy cùng chip chạy chồng nhau (ARM 2), hai lần bắt đầu cách nhau 24–27 s (ARM 60 s)
   — số liệu trong `docs/research_notes/Phát hiện mã độc IoT bằng C/cic_sandbox_doi_chieu.md`.
3. **Thử đọc strace/sar theo thời gian thực** (mục 5).

## 2. Đã đổi (trong commit này)

| File | Đổi gì |
|---|---|
| `emu/sandbox/setup/lib.sh` | Khái niệm **máy (slot)**: máy 1 mang tên chip (`arm`), máy k là `<chip>-k` (`arm-2`). Subnet `192.168.<SBX_NET + 4(k-1)>` (máy 1 giữ 60–63; arm-2 = 64, arm-3 = 68...). Hàm `sbx_slot_chip`, `sbx_slot_idx`, `sbx_is_slot`, `sbx_slots`, `sbx_subnet`, `sbx_gns`. `SLOTS_PER_CHIP` mặc định 3, kiểm 1–10 |
| `emu/sandbox/setup/sandbox.conf.example` | Thêm `SLOTS_PER_CHIP="3"` |
| `emu/sandbox/net/sandbox_net.sh` | Viết lại theo máy. Mỗi máy 2 netns: `sbx-<máy>` (br0 = worker .2, tap0, eth0) và **`sbxg-<máy>`** (gw0 = gateway .1). Ubuntu **không còn card nào** trong các subnet này (bản cũ để .1 trên Ubuntu, chặn bằng `SBX-ISO`; giờ `up`/`down` tự gỡ chuỗi đó). Lệnh mới `sim-up` / `sim-down [--save DIR]`. `verify` kiểm thêm `SBX-BR`, `SBX-GWO`, trạng thái cổng gateway |
| `emu/sandbox/cli/sandbox_worker.sh` | Nhận tên máy (`arm-2`), `/tmp`, thư mục làm việc, `APP_NAME` theo máy; thêm biến `SBX_SLOT` |
| `emu/sandbox/experiments/realtime_read/rt_probe.py` | Script thí nghiệm mục 5 |

### Luật mạng mới (mỗi máy)

- `sbx-<máy>`: `SBX-VM` như cũ (gói vào br0 chỉ tới TCP 8011). Thêm `SBX-BR` ở FORWARD: gói đi **qua** bridge chỉ được
  ra `eth0` (tới gateway) và gói trả lời từ `eth0` về. Cần vì kernel có `br_netfilter` thì gói bridge đi qua
  iptables; luật `physdev` làm kernel nạp `br_netfilter`.
- `sbxg-<máy>`: `SBX-GW` ở INPUT. Cô lập = DROP hết (giống `ALLOW_VM_INTERNET=false`: ARP được .1, có gói hỏi, không có
  trả lời). `SBX-GWO` ở OUTPUT: gateway chỉ được trả lời, không tự mở kết nối tới worker hay máy IoT. Không forward.
- Khi `sim-up`: dnsmasq trả .1 cho **mọi** tên miền; INetSim nghe trên .1; nat REDIRECT mọi gói từ máy IoT vào dịch vụ
  giả (cổng có sẵn giữ nguyên, TCP/UDP khác vào dummy cổng 1, ICMP DNAT về .1). `up` chạy giữa chừng không đóng cổng.
- Log mạng giả ở `/var/log/inetsim/iot-sandbox/<máy>/` (dịch vụ INetSim chạy bằng user `inetsim`, không vào được `~`
  vì Ubuntu 24.04 để thư mục nhà quyền 750). `sim-down --save DIR` chép `service.log`, `dns.log`, `main.log` về `DIR`.

### Vì sao DNS dùng dnsmasq, không dùng DNS của INetSim

INetSim 1.3.2 (gói Ubuntu 24.04) gọi `Net::DNS::Nameserver->main_loop` trong tiến trình con; Net::DNS 1.44 chặn việc
đó ("Attempt to start ... in a subprocess"), nên cổng 53 không bao giờ mở. dnsmasq (`dnsmasq-base`, không kèm service
tự chạy) lo DNS, INetSim lo các dịch vụ còn lại.

## 3. Đã kiểm (container Ubuntu 24.04, có `br_netfilter`)

- `up arm arm-2` → `verify` đạt hết; `probe` (cô lập) đạt cho cả 2 máy, kèm đối chứng ARP.
- `sim-up arm`, máy thử gắn vào br0 ở vị trí máy IoT (.3): DNS bất kỳ → .1; HTTP tới IP bất kỳ → `Server: INetSim HTTP
  Server`; IRC 6667 có banner INetSim; telnet 23 vào dummy; ping 8.8.8.8 có trả lời.
- Khi `arm` bật mạng giả: worker của `arm-2` (192.168.64.2:8011) **không** tới được (rơi vào dummy); gateway tự kết nối
  tới worker .2 và máy IoT .3 đều hết giờ (bị chặn); `arm-2` vẫn đạt probe cô lập.
- `sim-down --save`: log được chép; sau đó HTTP tới 1.2.3.4 hết giờ (cổng đóng lại); `down` xoá sạch netns, không còn
  luật `SBX` nào trên Ubuntu.
- `bash -n` và `shellcheck` sạch cho 3 file `.sh` đã đổi.
- **Chưa** chạy trên VMware Ubuntu thật, **chưa** chạy QEMU + worker CIC thật qua đường mạng mới.

## 4. Việc còn lại sau lần 1 (đã làm ở lần 2, xem mục 7)

| # | File | Việc |
|---|---|---|
| 1 | `cli/sandbox.py` | Đổi toàn bộ theo máy: `procs_in_ns`, `lock_held`, `current`, `submit` (`192.168.{subnet}.2`), `collect`. Hàng đợi vẫn theo chip (`samples/queue/<chip>`), kết quả `runs/<chip>/<sha>/` |
| 2 | `cli/sandbox.py` | `dispatch` chạy **theo đợt từng chip** như CIC: hết chip này mới sang chip khác, mỗi máy rảnh nhận mẫu kế tiếp, tổng ≤ `min(SLOTS_PER_CHIP, MAX_PARALLEL)`. `run.json` ghi `slot`, `concurrent_at_start` theo máy |
| 3 | `cli/sandbox.py` | Cờ `run --inetsim` (và `selftest --inetsim`): `sim-up <máy>` trước khi gửi mẫu, `sim-down <máy> --save runs/<chip>/<sha>/inetsim` sau khi lấy log. `run.json` thêm `fake_net` (null hoặc `{tool: inetsim+dnsmasq, version, services}`) |
| 4 | `cli/sandbox.py` | `start`/`stop` bật worker cho mọi máy cần; `status`/`watch` mỗi dòng 1 máy; `console <chip>` theo máy đang chạy của chip; `console <máy>` |
| 5 | `setup/sandbox_env.sh` | `APT_PKGS` thêm `inetsim dnsmasq-base`; mục kiểm: `inetsim.service` phải tắt (`systemctl disable --now inetsim`), gói Debian tự bật nó; `chk_workers`/`chk_units`/`fix_units` theo máy (chỉ máy 1 bật lúc khởi động, máy khác `sandbox run` bật khi cần, đỡ RAM); `chk_probe` theo máy |
| 6 | `setup/boottest.py` | Không cần đổi nếu chỉ thử máy 1 (subnet 60–63 giữ nguyên). Nhãn "Ubuntu qua gateway" nên đổi thành "gateway .1" |
| 7 | `host/lab.sh`, `host/lab.ps1` | `run` truyền thêm cờ (`--inetsim`); `console` nhận tên máy |
| 8 | `emu/sandbox/README.md` mục 1, 4, 6, 9; `worker/CHANGES.md` | Sơ đồ mạng mới; dòng "Internet" ở mục 4: nhóm dùng mạng giả (khác CIC: Internet thật; khác bản cũ: không trả lời); bảng "Chạy khác CIC" thêm netns gateway, `SBX-BR`, INetSim |
| 9 | `docs/WORKLOG.md`, `docs/JOURNAL.md` | Ghi buổi này |

## 5. Đọc strace/sar theo thời gian thực: kết quả thử

Cách thử: boot image ARM của CIC (lệnh QEMU của `ARCH_CONFIGS`, chỉ đổi `-netdev tap` thành `user,restrict=on` vì
container không có tap0), chạy `sar -o sar.out 1` và `strace -f -tt -T -y -yy -s 2048 -o /strace.log` trên vòng lặp
lành tính, rồi **từ phía Ubuntu** đọc `root.ext4` mỗi 2 s bằng `debugfs` (A: đọc thẳng; B: chép ra + `e2fsck -E
journal_only` rồi đọc). Script: `emu/sandbox/experiments/realtime_read/rt_probe.py`. Mỗi lần thử 120 s.

| Biến thể | Độ trễ strace (trung vị / tối đa) | `sar.out` hiện ra | Ảnh hưởng số đo |
|---|---|---|---|
| Giữ nguyên cấu hình máy IoT (`dirty_expire` 30 s, `dirty_writeback` 5 s) | 26 s / 53 s | từng đợt ~30 s | Không thêm lệnh, tiến trình, gói tin, thiết bị nào |
| Trước khi bật sar/strace, chạy `echo 100 > /proc/sys/vm/dirty_expire_centisecs; echo 100 > /proc/sys/vm/dirty_writeback_centisecs` | 1,3 s / 2,4 s | ~2 s một lần | Thêm 1 lệnh vào chuỗi lệnh (trái README mục 4); máy IoT ghi đĩa dày hơn → lệch nhóm `sar_disk_*` (33 đặc trưng, có `avgqu-sz` trong top SHAP), mức lệch **chưa đo** |

Ghi nhận thêm:
- Lần thử tải nặng (vòng lặp bận vì image không có `usleep`): trong máy có 7,4 MB strace nhưng Ubuntu mới thấy 2 MB
  → ghi càng nhiều càng trễ khi giữ cấu hình gốc.
- Đọc thẳng (A) và replay journal (B) cho kết quả trùng nhau ở cấu hình gốc; ở biến thể hạ thời gian ghi thì đôi khi
  lệch nhẹ → bộ đọc phải tự bỏ dòng cuối bị cụt. Mỗi lần đọc thẳng tốn ~0,02 s; replay journal 0,4–1,3 s (chép 256 MB).
- `sar.out` của ARM do sysstat 11.6.0 ghi; `sadf` 12.6.1 của Ubuntu không đọc thẳng được, phải `sadf -c` chuyển định
  dạng trước. MIPS/MIPSEL/x86 (12.7.5) chưa thử.
- Shell của máy IoT đứng ở `/` nên `sar.out` nằm ở `/sar.out` (cả ARM, dù ARM không `cd /`).
- Mới thử ARM. Cần đo lại MIPS, MIPSEL, x86 và đo mức lệch `sar_disk_*` trước khi chọn biến thể.

## 6. Còn mở, cần nhóm quyết

1. Pipeline thời gian thực chọn biến thể nào ở mục 5 (độ trễ vs giữ số đo giống dataset).
2. `SLOTS_PER_CHIP` = 3 cho mọi chip, hay ARM = 2 cho giống trung vị dataset (hiện chỉ có 1 số chung; muốn ARM 2 thì
   `sandbox run arm --max-parallel 2`).
3. Mạng giả làm pcap khác cả CIC (Internet thật) lẫn bản cũ (không trả lời): mẫu chạy có/không `--inetsim` phải tách
   tập, không trộn.
4. Tải mẫu từ link Drive (sẽ cung cấp sau): tải thẳng vào Ubuntu trong VMware, không qua laptop; thư mục nhận mẫu không
   dùng shared folder (nếu buộc phải dùng thì mount `noexec`); chỉ giải nén trong Ubuntu (`sandbox queue` đã làm bằng 7z).

## 7. Lần 2 (2026-10-21): làm mục 4

### 7.1 Đã đổi

| # | File | Đổi gì |
|---|---|---|
| 1 | `cli/sandbox.py` | Theo máy: `procs_in_ns`, `lock_held`, `current` (`run/<máy>.json`), `submit` (`192.168.<subnet>.2`), `collect`. Hàm `slot_*`, `subnet`, `is_slot` cùng quy ước `lib.sh`. Hàng đợi vẫn `samples/queue/<chip>`, kết quả `runs/<chip>/<sha>/` |
| 2 | `cli/sandbox.py` | `dispatch` theo đợt từng chip (mặc định của `run`): chỉ chip đầu tiên còn mẫu được chạy, máy rảnh nhận mẫu kế tiếp, tổng ≤ `min(SLOTS_PER_CHIP, MAX_PARALLEL)`. `--chips-parallel`: các chip song song (selftest luôn dùng). `--gap S`: tối thiểu S giây giữa hai lần bắt đầu (mặc định 0, CIC 24–27 s, ARM 60 s). Cùng SHA-256 không chạy chồng (dùng chung `data/<sha>/`). Worker máy 2.. bật khi tới đợt chip đó, tắt khi xong đợt. `run.json` thêm `slot`, `concurrent_at_start` (theo máy), `dispatch`, `fake_net`, `fake_net_logs`; `provenance.conf` thêm `SLOTS_PER_CHIP` |
| 3 | `cli/sandbox.py`, `net/sandbox_net.sh` | `run --inetsim`, `selftest --inetsim`: `sim-up <máy>` trước khi gửi mẫu, `sim-down <máy> --save runs/<chip>/<sha>/inetsim` khi lấy log (cả lúc huỷ, Ctrl-C, lỗi giữa chừng). Trước khi kiểm thật cô lập, `run` tắt mạng giả còn sót. Lệnh mới `sandbox_net.sh sim-info` (JSON: phiên bản INetSim/dnsmasq, dịch vụ, cổng REDIRECT) → `fake_net` |
| 4 | `cli/sandbox.py` | `start [máy...] [--all]` (mặc định máy 1 của 4 chip), `stop [máy...]` (mặc định mọi máy; `--force` tắt cả mạng giả). `status`/`watch` mỗi dòng 1 máy, thêm cột Mạng (cô lập/giả), cột Chờ chỉ ở dòng máy 1. `console <chip>` xem máy đang chạy của chip (báo máy khác cùng chip đang chạy), `console <máy>` đúng máy (`arm-1` = máy 1). `ensure_net` gọi thẳng `sandbox_net.sh up <máy...>` thay vì restart `iot-sandbox-net.service` (restart = `down --force` mọi máy + dừng mọi worker qua BindsTo) |
| 5 | `setup/sandbox_env.sh` | `APT_PKGS` + `inetsim dnsmasq-base`; mục mới "INetSim không tự chạy trên Ubuntu" (`systemctl disable --now inetsim`; không systemd thì kill tiến trình inetsim ở netns gốc); `chk_workers` theo máy (máy 1 phải chạy, đếm máy khác); `chk_units` chỉ bật lúc khởi động máy 1; `chk_net` ghi số máy; `net-up/net-down/probe` nhận tên máy; `--boot-test` chỉ nhận chip |
| 6 | `setup/boottest.py` | Nhãn "Ubuntu qua gateway" → "gateway .1" |
| 7 | `host/lab.sh`, `host/lab.ps1` | `lab run [--inetsim] [chip...]` (sh chuyển cờ cho `sandbox run`, kiểm ký tự); ps1 `run [chip] -Inetsim`, menu thêm `run --inetsim` / `run-inetsim`; `console` nhận `<chip>[-k]` |
| 8 | `emu/sandbox/README.md` (mục 1, 2, 3, 4, 6, 7, 8, 9, 10.8, 10.10, 10.12, 10.13), `worker/CHANGES.md` | Sơ đồ máy + gateway netns; dòng Internet mục 4; bảng "Chạy khác CIC": netns mỗi máy, gateway netns, `SBX-BR`, INetSim |
| 9 | `docs/WORKLOG.md`, `docs/JOURNAL.md` | Ghi buổi này |

Sửa thêm: cảnh báo "emu/sandbox có sửa chưa commit" cắt mất chữ đầu tên file đầu tiên (`mu/sandbox/...`).

### 7.2 Đã kiểm (container Ubuntu 24.04, chạy bằng root)

- `bash -n`, `shellcheck -x` sạch: `sandbox_env.sh`, `sandbox_net.sh`, `sandbox_worker.sh`, `lab.sh`. `pyflakes`
  `sandbox.py`: chỉ còn 2 cảnh báo có từ trước (`signal`, `rich` import để thử).
- `sandbox_net.sh up arm arm-2 mips` → `verify` 48 mục đạt; `status` đủ 8 máy (SLOTS_PER_CHIP=2); `sim-info` ra JSON.
- `sandbox selftest arm arm-2 mips --inetsim`: `ensure_net` + kiểm thật cô lập 3 máy **đạt**; dừng ở bước bật worker
  vì thư mục dữ liệu thử nằm dưới `/tmp` (worker bind `/tmp` riêng nên mất đường dẫn; lỗi của cách thử, không phải
  code). Sau đó môi trường không cho chạy tiếp lệnh root nên **chưa chạy được worker + QEMU thật**.
- Logic `dispatch` bằng bài thử giả lập worker (đồng hồ giả, không root, không QEMU), đạt hết: arm 5 mẫu + mips 2
  mẫu, 3 máy/chip → arm bắt đầu 3 máy cùng lúc, không quá 3 máy, mips chỉ bắt đầu sau khi arm xong hết, worker
  arm-2/arm-3 bật rồi tắt; `--gap 25` → các lần bắt đầu cách ≥ 25 s; `--inetsim` → `sim-up` trước, `sim-down --save
  runs/<chip>/<sha>/inetsim` sau, `fake_net`/`fake_net_logs` trong `run.json`, không còn máy nào bật mạng giả;
  `selftest arm arm-2` (cùng busybox) chạy lần lượt đúng máy ghim; `is_slot`, `subnet` khớp `lib.sh`.

### 7.3 Chưa kiểm, cần chạy trên VMware Ubuntu

1. `sandbox check` (cài `inetsim`, tắt `inetsim.service`, dựng netns cho `SLOTS_PER_CHIP` máy, probe mọi máy).
2. `sandbox selftest` (4 chip, máy 1) và `sandbox selftest arm arm-2 arm-3 --inetsim`: đủ 4 log; có `inetsim/`
   trong `runs/arm/<sha>/`; pcap của lượt `--inetsim` có gói trả lời từ `.1`, lượt cô lập không có.
3. systemd: `iot-sandbox-worker@arm-2` chạy được (template unit nhận tên máy), `sandbox run` tự bật/tắt nó.
4. `lab run --inetsim` (Linux) và `.\lab.ps1 run -Inetsim` (Windows).
5. Mục 6 vẫn mở; thêm: có dùng `--gap` cho giống dataset không.

## 8. Lần 3 (2026-10-21): 1 lệnh mỗi OS, forwarder realtime → Wazuh / Splunk

### 8.1 Quyết định (theo yêu cầu)

- **Một lệnh mỗi hệ điều hành:** `emu/sandbox/lab.sh` (Linux: cả laptop lẫn trong Ubuntu sandbox) và
  `emu/sandbox/lab.ps1` (Windows). Chuyển từ `host/` lên `emu/sandbox/` (`host/lab.conf` cũ tự chuyển sang). `lab.sh`
  tự biết đang ở trong Ubuntu (có `/etc/iot-sandbox.conf` trỏ đúng repo) thì làm tại chỗ, không thì gửi qua SSH; ép
  bằng `--here` / `--laptop`. Thêm `lab install`, `check`, `net`, `selftest`, `queue`, `realtime`, `siem`, `tmux`.
  Menu và `help` theo nhóm, canh lề đúng với chữ có dấu. Cài xong có lệnh `lab` trong Ubuntu.
- **Realtime kiểu forwarder phía Ubuntu, không cài agent vào máy IoT** (README mục 7.1: image OpenWrt 32-bit không có
  agent; agent làm lệch sar/strace, thêm gói vào pcap, phải mở đường mạng). Wazuh hoặc Splunk đặt trên **1 VM riêng
  headless** cùng mạng Host-only; Ubuntu gửi qua syslog (Wazuh) hoặc HEC (Splunk). `probe` thử thêm IP của VM đó (cổng
  514, 8088): máy IoT phải không tới được.
- Hai cách chọn sau, mặc định giữ nguyên như CIC: `RT_DIRTY_CENTISECS` trống (mặc định) hoặc `"100"`.

### 8.2 Đã đổi

| File | Đổi gì |
|---|---|
| `cli/realtime.py` (mới) | Forwarder: đọc strace/sar từ `data/<sha>/image/root.ext4` (`RT_READ="replay"` mặc định: chép thưa ra `/dev/shm` + `e2fsck -E journal_only` trên bản chép; `"direct"`: debugfs thẳng), pcap từng gói; sự kiện JSONL (`live/events.jsonl`, `live/<máy>/<sha>/`); `SyslogSink` (RFC 5424, TCP/UDP), `HecSink` (Splunk HEC); gửi tối đa 5000 sự kiện / lượt, đích lỗi thì đếm không dừng; cuối lượt đối chiếu với `strace.log` thật (`verified`); `test` gửi sự kiện thử |
| `cli/sandbox.py` | `sandbox realtime [máy|chip] [--follow] [--test]`, `run/selftest --realtime` (1 forwarder mỗi mẫu → `runs/<chip>/<sha>/live/`, `run.json.realtime`), `sandbox net ...`; `run.json` thêm `rt_dirty_cs` (giá trị worker thật sự dùng), cảnh báo nếu khác `sandbox.conf` |
| `worker/service/analysis.py` | Móc tuỳ chọn trước dòng bật `sar`: `SBX_RT_DIRTY_CS` là số thì gửi thêm lệnh hạ `dirty_expire`/`dirty_writeback`. Mặc định tắt = chuỗi lệnh CIC. Ghi trong `worker/CHANGES.md` |
| `cli/sandbox_worker.sh`, `setup/lib.sh`, `setup/sandbox.conf.example` | `RT_DIRTY_CENTISECS`, `RT_READ`, `RT_SYSLOG`, `RT_HEC_URL`, `RT_HEC_TOKEN`; worker ghi `worker/<máy>/rt_dirty_cs` |
| `net/sandbox_net.sh` | `probe` thử thêm IP máy nhận realtime |
| `setup/sandbox_env.sh` | Cài thêm lệnh `/usr/local/bin/lab` |
| `lab.sh`, `lab.ps1`, `lab.conf.example` | Như 8.1; `SIEM_VMX_PATH` / `SIEM_VBOX_NAME` / `SIEM_IP`; `lab start` bật VM SIEM trước; `lab siem start|stop|status` |
| `experiments/realtime_read/rt_measure.py`, `ket_qua_2026-10-21.md` | Đo 4 chip × 2 cách × 2 kiểu đọc, mức lệch sar so với dataset |

### 8.3 Kết quả đo (`experiments/realtime_read/ket_qua_2026-10-21.md`, mỗi ô 1 lượt 120 s, chương trình lành tính)

| Chip | Giữ nguyên (`keep`), đọc replay: trễ trung vị / tối đa | Hạ ghi đĩa (`dirty`), replay | Đọc thẳng (`direct`) |
|---|---|---|---|
| ARM | 14,6 / 30,6 s | 0,7 / 2,3 s | như replay |
| MIPS | 12,4 / 30,4 s | 2,3 / 5,5 s | gần như không thấy gì mới (54 / 108 s) |
| MIPSEL | 9,1 / 24,0 s | 2,9 / 5,7 s | như MIPS |
| x86 | 16,1 / 37,0 s | 2,8 / 5,6 s | không thấy dòng nào |

- **Phát hiện mới:** trên MIPS/MIPSEL/x86, đọc thẳng image không đủ: cỡ file mới chỉ có trong journal ext4 (lần thử
  trước chỉ có ARM nên không thấy). Replay trên bản chép thưa trong RAM chỉ tốn 0,06–0,09 s/lượt (lần trước 0,4–1,3 s
  vì chép đầy đủ ra đĩa) nên để mặc định.
- Ước lượng trễ của forwarder (giả định đồng hồ máy IoT = giờ host) lệch trễ thật ≤ 2,6 s.
- **Mức lệch khi `dirty`** (dirty − keep, chia độ lệch chuẩn của cột trong dataset): `disk.tps` +2,3 (ARM),
  +0,4…+0,8 (3 chip kia); `memory.dirty` −0,4…−0,9 (cả 4 chip, **nhóm memory cũng lệch**, không chỉ `sar_disk_*`);
  `wkB`, `areq-sz`, `await`, `aqu-sz` < 0,3. Trung vị của các cột disk trong dataset là 0 (đa số giây không ghi đĩa).
  Chưa đo ảnh hưởng tới điểm của mô hình (`src/`): cần chạy lại mô hình trên log `keep` và `dirty` của cùng mẫu.

### 8.4 Đã kiểm

- Bài thử đầu-cuối `realtime.py follow` trên máy IoT thật (ARM `arm`, MIPS `mips-2`, 60 s): giả lập 1 lượt worker
  (khoá, `run/<máy>.json`, pcap ghi dở từng nửa block), máy nhận giả syslog TCP + HEC → strace gửi đủ 4007 / 4339 dòng
  = file thật, **khớp từng byte** (`verified`), pcap 60 gói không đọc block dở, syslog và HEC nhận đúng 4071 / 4405 sự
  kiện = số dòng JSONL, có sự kiện sar + `sar.out`.
- Bài thử đích gửi: RFC 5424 có JSON, HEC đúng token/sourcetype, UDP, đích chết chỉ đếm lỗi, cắt 5000/lượt; parse strace
  (unfinished/resumed/signal/exit), `LineTail` bỏ dòng cụt và byte 0, `PcapTail`.
- `lab.sh help/menu`, chế độ `--here` (status, push bị chặn đúng), kiểm tham số console; `lab.ps1` parse sạch,
  `help`/`menu`/kiểm tham số bằng PowerShell 7.4.6 trên Linux. `shellcheck -x` sạch cả 5 script; bài thử dispatch
  vẫn đạt.

### 8.5 Chưa kiểm

- Wazuh manager / Splunk **thật** (mới thử bằng máy nhận giả): decoder JSON của Wazuh cho thông điệp syslog, rule,
  dashboard; Splunk index/sourcetype.
- `run --realtime` qua worker + `analysis.py` thật (bài thử 8.4 giả lập worker; worker thật chưa chạy được ở container
  này, mục 7.2). Móc `SBX_RT_DIRTY_CS` trong `analysis.py` mới kiểm cú pháp; lệnh nó gửi là đúng lệnh đã đo ở 8.3.
- `lab.ps1` trên Windows PowerShell 5.1 thật; `lab siem` với `vmrun` thật.
- Mẫu mã độc thật (ghi đĩa dày hơn nhiều → trễ `keep` có thể khác).

### 8.6 Còn mở, cần nhóm quyết

1. Dùng `keep` (giống dataset, trễ ~10–37 s) hay `dirty` (trễ ~1–6 s, lệch `disk.tps` và `memory.dirty`).
2. Wazuh hay Splunk; VM SIEM cấp bao nhiêu RAM (Wazuh ≥ 4 GB) trên laptop nào.
3. Có gửi hết strace lên SIEM không (mẫu thật có thể vài MB strace mỗi lượt) hay chỉ gửi pcap + điểm của mô hình.

## 9. Lần 4 (2026-10-21): chọn trong script thay cho cờ; chỉ gọi Wazuh / Splunk; thử với Wazuh, Splunk thật

Thay cho phần giao diện ở mục 8 (`lab siem`, khoá `SIEM_*`, cờ `--inetsim` / `--realtime` cho người dùng: bỏ).

### 9.1 Đổi

| File | Đổi gì |
|---|---|
| `lab.sh`, `lab.ps1` | Menu chọn bằng số. "Chạy mẫu" / "Chạy thử" hỏi: chip, mạng (cô lập / mạng giả), realtime (không / có / đổi cài đặt trước), in tóm tắt rồi hỏi "Bắt đầu?". "Cài đặt realtime" (`lab realtime-setup`): gửi tới (không / Wazuh / Splunk), IP, cổng, TCP/UDP hoặc http/https + token, tốc độ (chuẩn / nhanh), file .vmx máy Wazuh/Splunk; lưu; đổi tốc độ thì hỏi khởi động lại worker; in việc cần làm bên Wazuh/Splunk; gửi thử. "Xem console" chọn máy từ danh sách. `lab start` bật máy Wazuh/Splunk nếu đã khai, `lab stop` hỏi có tắt. Cờ vẫn nhận (cho script tự động) nhưng không hiện trong menu / help. Trong Ubuntu không tạo `lab.conf` |
| `cli/sandbox.py` | `sandbox conf get|set` (chỉ các khoá `RT_*` được sửa, giá trị kiểm theo mẫu vì `sandbox.conf` được bash `source`) |
| `cli/realtime.py` | Gửi Wazuh: 1 dòng **JSON trần** mỗi sự kiện (bản trước có header syslog → Wazuh không giải mã, xem 9.2); sự kiện thử có `sandbox.*` để khớp luật |
| `realtime/wazuh_local_rules.xml` (mới) | Luật Wazuh `100200`–`100203` (level 3; máy IoT mở kết nối TCP ra ngoài: level 5) |
| `lab.conf.example` | `WAZUH_SPLUNK_VMX_PATH`, `WAZUH_SPLUNK_VBOX_NAME` (thay `SIEM_*`) |

### 9.2 Đã kiểm (container)

- **Wazuh 4.14.9 thật** (`wazuh-manager` từ packages.wazuh.com): `wazuh-logtest` với dòng do forwarder tạo từ sự kiện
  thật (bài thử ARM 8.4): có header syslog (`<134>Oct 21 ... iot-sandbox: {json}`) thì **không decoder nào khớp**; JSON
  trần thì decoder `json` tách đủ trường, luật khớp đúng (strace → `100201`, pcap → `100200`, status → `100203`, SYN ra
  1.2.3.4:23 → `100202` level 5). Toàn tuyến qua `remoted` (khối `<remote>` syslog TCP như menu in ra): gửi 200 sự kiện
  → **200 cảnh báo** trong `alerts.json`, `data.sandbox.slot`, `data.syscall` đúng.
- **Splunk Enterprise 9.3.1 thật**: HEC http cổng 8088, token mới; gửi 300 sự kiện → search `source=iot-sandbox | stats
  count by sourcetype` ra đúng strace 267 / pcap 32 / status 1, trường `sandbox.slot`, `syscall`, `lag_s` tách đúng.
- Menu "Cài đặt realtime" của `lab.sh` (chế độ trong Ubuntu, bàn phím giả qua `script`): chọn Wazuh → lưu `sandbox.conf`
  đúng, in khối `<remote>`, "gửi thử" → 1 cảnh báo mới trong Wazuh thật. "Chạy thử" hỏi đủ 3 câu, tóm tắt đúng.
- `lab.ps1` (PowerShell 7.4.6, SSH thay bằng gọi `sandbox.py` tại chỗ): "Cài đặt realtime" chọn Splunk → `sandbox.conf`
  đúng, đổi tốc độ → hỏi khởi động lại worker; "Chạy mẫu" MIPS + mạng giả + realtime → `sandbox run --max-parallel 4
  mips --inetsim --realtime`; "Xem console" máy khác → `arm-3`.
- `sandbox conf set` chặn giá trị lạ (`RT_HEC_TOKEN=a$(id)` → từ chối), không cho đọc khoá ngoài danh sách.

### 9.3 Chưa kiểm

- `lab.ps1` qua SSH thật và trên Windows PowerShell 5.1; `lab.sh` trên laptop qua SSH thật (chỉ thử chế độ trong Ubuntu).
- Dashboard Wazuh (indexer + dashboard; mới có manager) và giao diện web Splunk; https + CA của Splunk.

## 10. Lần 5 (2026-10-21): menu cây tuần tự, tự tìm Wazuh / Splunk đã cài sẵn

- **Menu `lab.sh` / `lab.ps1` gộp theo cây, đi từ trên xuống:** 1 Chuẩn bị (Kiểm & sửa môi trường; Cài đặt realtime)
  → 2 Bật sandbox → 3 Gửi mẫu → 4 Chạy (mẫu trong hàng đợi / chạy thử lành tính, rồi hỏi chip → mạng → realtime) →
  5 Theo dõi (bảng trạng thái; console; realtime) → 6 Lấy kết quả → 7 Tắt. "Gửi thử 1 sự kiện" nằm cuối bước Cài đặt
  realtime. Các câu hỏi đánh số "Bước i/n".
- **Tự tìm:** `sandbox realtime --discover` (Ubuntu quét /24 của card Host-only, 7 cổng, chỉ mở kết nối TCP rồi đóng,
  ~4 s). Wazuh (OVA) nhận bằng 1514/1515/55000, có 514 = syslog đã bật; Splunk (Enterprise) bằng 8000/8089, có 8088 thì
  hỏi `/services/collector/health` qua http. Cài đặt realtime → "Tự tìm" liệt kê máy thấy được, chọn là điền sẵn IP,
  cổng, http/https.
- Lời hướng dẫn theo **Wazuh OVA** (đăng nhập `wazuh-user` / `wazuh`, dashboard https://IP) và **Splunk Enterprise** (bật
  HEC + tạo token TRƯỚC khi hỏi token); không thấy máy nào thì nhắc card mạng phải là Host-only (OVA import thường để
  NAT). Wazuh/Splunk chạy ngay trên laptop: mở tường lửa laptop (Windows: `New-NetFirewallRule`, hỏi trước, quyền admin;
  Linux: ufw / firewalld).
- **Đã kiểm:** dò trên 2 IP giả (Wazuh 4.14.9 + Splunk 9.3.1 thật): nhận đúng cả hai; menu `lab.sh` (bàn phím giả):
  Tự tìm → Splunk → token thật → gửi thử → Splunk thật nhận 1 sự kiện; `lab.ps1` (PowerShell 7, SSH thay bằng gọi tại
  chỗ): Tự tìm → Wazuh → lưu đúng `RT_SYSLOG`.
- **Chưa làm (chờ nhóm chọn):** script tự tạo index + bật HEC + token trên Splunk qua API 8089 (cần mật khẩu admin, xác
  nhận vân tay chứng chỉ tự ký); đo độ trễ Splunk so với Wazuh trên máy thật; ảnh chụp giao diện.

## 11. Lần 6 (2026-10-21): ảnh giao diện, đo độ trễ Wazuh / Splunk, script tự cài Splunk

1. **Ảnh giao diện** (gửi trong phiên làm việc, không đưa lên repo): menu chính `lab.sh`, "Chạy" 4 bước, "Cài đặt
   realtime" (gửi thử vào Splunk thật ĐẠT), bảng trạng thái, menu `lab.ps1`.
2. **Độ trễ sau khi gửi** (`experiments/realtime_read/do_tre_wazuh_splunk.py`, kết quả `ket_qua_wazuh_splunk_2026-10-21.md`):
   Wazuh tới `alerts.json` 0,1–0,5 s, Splunk search ra 0,5–1 s; dồn 2000 sự kiện Wazuh 0,3–0,6 s, Splunk 1,2 s, không mất
   sự kiện. Đoạn Wazuh alerts → dashboard (OVA: Filebeat → indexer) chưa đo.
3. **Script tự cài Splunk:** `sandbox splunk-setup --host IP --fingerprint` / `--pin VÂN_TAY [--https] [--hec-port N]`
   (mật khẩu stdin): tạo index `iot_sandbox` (có rồi thì để nguyên), bật HEC (http: tắt SSL), tạo / cập nhật token
   `iot-sandbox` gắn index đó, ghi `RT_HEC_URL`, `RT_HEC_TOKEN`, kiểm HEC health. Gắn vào menu cả 2 OS (Splunk → "Tự
   động"; không được thì quay về làm tay, hướng dẫn tay cũng đổi sang index `iot_sandbox`).
   - Đã kiểm với Splunk 9.3.1 thật: vân tay trùng `openssl x509 -fingerprint -sha256` của `server.pem`; sai vân tay →
     dừng, không gửi mật khẩu; sai mật khẩu → báo; chạy lần 2 không lỗi; sự kiện thử vào đúng `iot_sandbox`.
     `lab.sh` (bàn phím giả) và `lab.ps1` (lái bằng pexpect như người gõ, `ssh` giả chạy lệnh tại chỗ để đi đúng
     đường stdin của ssh): đều ĐẠT, mật khẩu không xuất hiện trong output.
   - `HecSink` https với `RT_HEC_CA`: tin theo đúng CA đó, bỏ kiểm tên máy và chế độ kiểm chặt X.509 của Python 3.13
     (chứng chỉ mặc định của Splunk không qua 2 kiểm này). Ubuntu 24.04 dùng Python 3.12 nên trước đây chưa lộ.
   - `ssh_ok` của `lab.sh` thêm `-n` để không nuốt stdin (mật khẩu đi qua ống).
4. **Sự cố trong lúc thử:** lệnh dựng cảnh chụp (IP giả 192.168.56.20/30 trên `lo`, luật iptables, sửa `ossec.conf` của
   Wazuh thử) bị người dùng từ chối nhưng vẫn chạy; phát hiện khi chụp ảnh (cổng 514 mở bất thường) và đã gỡ hết. Chỉ
   trong container thử, không đụng repo. Ảnh dùng lại đã chụp lại sau khi gỡ.
- **Chưa kiểm:** trên Wazuh OVA / Splunk Enterprise thật qua mạng Host-only của VMware; `lab.ps1` trên Windows
  PowerShell 5.1 (`Read-Host -AsSecureString` + ống tới `ssh.exe`).

## 12. Lần 7 (2026-10-21): đọc realtime từ RAM máy IoT (thí nghiệm)

Yêu cầu: realtime nhanh hơn 10–40 s mà **không đổi số đo so với dataset**. Đọc đĩa phải chờ kernel máy IoT ghi xuống
(30 s); hạ thời gian ghi (`RT_DIRTY_CENTISECS`) thì thêm lệnh, lệch `sar_disk_*`, `memory.dirty`. Cài chương trình đọc
vào máy IoT cũng lệch (thêm tiến trình, CPU, gói tin hoặc ngắt serial).

Cách mới: đọc page cache trong RAM máy IoT qua `/proc/<pid QEMU>/mem` từ phía Ubuntu
(`experiments/realtime_read/rt_ram.py`, kết quả `ket_qua_ram_2026-10-21.md`): 4 chip, trễ < 1 s, thấy ~95–96% dòng
strace ngay, 0 dòng sai (khi bỏ ghép dòng vắt trang), mỗi lần quét 0,12 s (128 MB) / 0,37 s (512 MB); mọi trang của
`sar.out` có trong RAM. Không đổi gì trong máy IoT.

**Chưa làm (cần quyết):**
1. Đưa vào forwarder: `RT_READ="ram"` (dòng trong RAM ngay, phần còn lại từ đĩa / strace.log thật như hiện nay). Cần
   quyền đọc bộ nhớ QEMU: forwarder chạy bằng root (sudo, như `sandbox_net.sh`) — không hạ `kernel.yama.ptrace_scope`.
2. sar từ RAM: xếp trang `sar.out` theo bố cục file + bộ đọc sysstat 11.6.0 / 12.7.5.
3. Thiết bị thật không có QEMU để đọc RAM từ ngoài: cách này chỉ dùng trong sandbox (thu dữ liệu, thử mô hình). Trên
   thiết bị thật: realtime dựa vào pcap ở máy biên (đã ~1–2 s), hoặc agent trên thiết bị (eBPF / strace) và chấp nhận số
   đo lệch dataset (báo cáo tổng hợp, kiến trúc B1/B2).


## 13. Lần 8 (2026-10-22): đọc RAM thành chế độ realtime CHÍNH THỨC (thay hẳn cách cũ)

Quyết định của người dùng: "cả hai, thay thế chế độ realtime cũ qua cái này" (strace **và** sar từ RAM; bỏ cách cũ).
Mọi thứ nằm trong script, cài đặt ghim phiên bản, chạy lại ra y hệt.

**Đã làm:**
- `cli/ram_read.py`: tìm tiến trình QEMU của mẫu (cmdline chứa đường dẫn `root.ext4`), chọn vùng RAM máy IoT (vùng ẩn
  danh rw nhỏ nhất ≥ `-m`), đọc `/proc/<pid>/mem`, quét dòng strace trọn trong 1 trang (bỏ ghép dòng vắt trang).
- `cli/sarfile.py`: bố cục file `sar` của sysstat 11.6.0 (0x2173) và 12.7.5 (0x2175) — đủ để tách bản ghi.
- `cli/sar_ram.py`: dựng lại `sar.out` từ RAM (ghim trang file bằng header bản ghi; layout + cỡ bản ghi lấy từ file đĩa,
  luôn đúng), giải mã bằng `sadf` ghim bản. mips/mipsel/x86 realtime đầy đủ; ARM (bản ghi > 4 KB, có trang nối không
  header) phần đuôi chưa ghi đĩa theo trễ đĩa. **Giá trị trùng khít `sadf` chạy trong máy IoT** (test offline + live).
- `cli/realtime.py` `follow()`: strace từ RAM (chính) + đĩa (bù dòng vắt trang) + upload (đối chiếu cuối); sar từ RAM;
  pcap như cũ. Forwarder tự xin root bằng `sudo -n` (luật sudoers hẹp) để đọc RAM; không có thì lùi về đọc đĩa
  (`rt_read="disk"`). File kết quả được `chown` về chủ sandbox để `sandbox run` (user) gom được.
- `setup/build_sadf.sh`: build `sadf` 11.6.0 + 12.7.5 từ commit ghim (`94388af…`, `2d7682f…`) vào
  `~/sandbox_var/tools/sadf-<ver>/` (kèm `sysstat.ioconf` để tên thiết bị đĩa khớp). `setup/sandbox_env.sh`: thêm mục
  "sadf ghim bản", "quyền đọc RAM máy IoT" (luật `/etc/sudoers.d/iot-sandbox-realtime` hẹp, chỉ đúng lệnh forwarder,
  `visudo -cf` kiểm trước), gói `build-essential git`, `numpy==2.1.3` vào venv.
- **Gỡ hẳn** `RT_DIRTY_CENTISECS`, `RT_READ`, móc `SBX_RT_DIRTY_CS` trong `analysis.py`, bước "Tốc độ realtime" trong
  `lab.sh`/`lab.ps1` (còn 2 bước: gửi tới đâu → nối Wazuh/Splunk). Chuỗi lệnh máy IoT trở lại **đúng y CIC**.

**Kết quả kiểm (production modules):**
- Offline (ảnh chụp RAM 4 chip): sar dựng từ RAM giải mã `sadf` trùng khít từng giá trị với `sadf` của máy IoT
  (mips 42/42, mipsel 43/43, x86 43/43; ARM các bản ghi 1 trang).
- Live (QEMU thật, không qua worker): strace RAM 86–92% dòng của file thật trong lúc chạy, **0 dòng thừa**, trễ trung
  vị 1,4–2,9 s (dòng còn lại bù từ đĩa/upload cuối lượt → đủ 100%); sar phát 18–35 giây realtime.

**Chưa kiểm:** chạy qua `sandbox run` thật đủ (worker trong netns + sudoers) trên máy đã `sandbox_env.sh` cài đủ (môi
trường phát triển này không tạo được user/netns do hạn chế quyền); ARM realtime sar phần đuôi (đi theo trễ đĩa — đã rõ
nguyên nhân: trang nối không có header để ghim).

**Thiết bị thật:** vẫn như mục 12.3 — cách đọc RAM chỉ dùng trong sandbox (dựa vào QEMU). Thiết bị thật: pcap ở máy
biên, hoặc agent trên thiết bị (eBPF/strace) và chấp nhận số đo lệch, ghi chú "có agent".
