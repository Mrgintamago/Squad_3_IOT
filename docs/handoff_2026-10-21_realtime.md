# Handoff 2026-10-21: nhánh `feature/realtime` (Quang)

Nhánh tách từ `claude/nifty-babbage-cjs2wu` (commit `7359bc4`). **Đang làm dở**: phần mạng đã đổi và đã chạy thử,
còn lệnh `sandbox`, script cài và tài liệu chưa đổi theo. Đừng merge vào nhánh chính khi chưa làm xong mục 4.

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

## 4. Việc còn lại (chưa làm)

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
