# Sandbox IoT: các script hoạt động thế nào, từng bước và vì sao

> Cho người sửa / gỡ lỗi script (người chỉ dùng thì đọc [`02_install.md`](02_install.md)). Kiến trúc và mạng:
> [`01_architecture.md`](01_architecture.md). Viết theo code 27/10 (nhánh `feature/realtime`); sửa script thì sửa mục tương
> ứng ở đây. Người dùng chỉ chạy `lab.ps1` / `lab.sh` không tham số rồi chọn menu; tên lệnh con dưới đây là để tra code.

## 0. Ai chạy ở đâu

| Thành phần | Chạy ở | Vai trò |
|---|---|---|
| `emu/sandbox/lab.ps1` (Windows) / `lab.sh` (Linux, và trong Ubuntu) | Laptop | Điều khiển duy nhất: cài, kiểm, sửa, bật / tắt máy ảo, đồng bộ code, chạy, kéo kết quả. Mọi lệnh trong Ubuntu đi qua SSH |
| `emu/sandbox/dashboard/app.py` + `index.html` | Laptop (hoặc trong Ubuntu `--local`) | Trang web 127.0.0.1:8765: giám sát, nút Bắt đầu / Dừng |
| `sandbox` (`cli/sandbox.py`) | Ubuntu | Hàng đợi, chạy mẫu, kiểm cô lập, convert, trạng thái |
| `setup/sandbox_env.sh` | Ubuntu | Cài và `sandbox check` (kiểm + sửa từng mục) |
| `net/sandbox_net.sh` | Ubuntu (root) | Dựng / kiểm mạng riêng cho từng máy IoT; lúc chạy mẫu bật / tắt mạng giả (dnsmasq, INetSim, responder) |
| `worker/` (`server.py`, `service/analysis.py`) | Ubuntu, 1 tiến trình / máy IoT | Code CIC (commit 0ce8796): bật QEMU, chạy mẫu trong máy IoT, gom log |
| `cli/realtime.py`, `cli/edge_ndjson.py` | Ubuntu | (Phần II) đọc log trong RAM QEMU, gửi luồng NDJSON |
| `src/realtime/live.py` | Laptop | (Phần II) nhận luồng, mô hình E9 chấm |

## 1. Menu 1 Chuẩn bị (`doctor`) — kiểm và sửa môi trường (chạy lại thoải mái)

| Bước | Làm gì | Vì sao |
|---|---|---|
| CPU, RAM, ổ đĩa của laptop | Đếm nhân / luồng, RAM; tìm máy ảo; **đề xuất cấu hình máy ảo** (`VmSizePick`: vCPU 4 / 8 không quá nửa số luồng laptop, RAM giữ / +4 / +8 GB chừa phần laptop **đang dùng** + 2 GB, mỗi lựa chọn kèm số máy IoT chạy được); đo qua SSH MemTotal / nproc thật; tính **số máy IoT cho phép** theo từng chip (`IotFit`) và ghi `MAX_PARALLEL` vào `lab.conf` | Máy IoT là giả lập phần mềm (QEMU TCG), ăn gần trọn 1 nhân; quá tải thì máy IoT chậm → số syscall / sar trong 120 s lệch dataset. Số liệu tính từ máy thật lúc chạy + số đo mỗi máy IoT trong `setup/ram_profile.conf` |
| Thư mục mẫu trên laptop | Kiểm `SAMPLES_DIR` nằm ngoài repo | Không bao giờ để file mẫu bị `git add` |
| Ảo hoá phần cứng và Hyper-V | VT-x / AMD-V; Hyper-V / VBS chỉ báo, **không tự tắt** khi có Windows Hello | VBS giữ khoá Windows Hello: tắt là mất đăng nhập |
| Phần mềm ảo hoá | Tìm VMware (`vmrun`) / VirtualBox | Có `vmrun` thì lab tự bật / tắt máy, cắm / rút card NAT |
| Mạng Host-only | Có VMnet1 không; thiếu thì tạo với **dải chưa trùng** mạng nào của laptop (`FreeSubnet`); laptop có IP cùng mạng Ubuntu không (`FindIp` tự dò lại IP Ubuntu) | Laptop chỉ nói chuyện với Ubuntu qua Host-only; card NAT chỉ để cài gói |
| SSH | Có OpenSSH; tạo khoá, chép lên Ubuntu (mật khẩu 1 lần) | Mọi lệnh sau chạy không cần mật khẩu |
| Kiểm trong Ubuntu | Cắm NAT tạm → `sandbox check` → rút NAT | Mục 3 |

## 2. Menu 2 Bật sandbox (`start`)

1. **Bật máy ảo** (`vmrun start … nogui`) nếu đang tắt; chờ SSH tối đa 3 phút. Cổng 22 mở mà SSH chưa nhận đăng nhập thì
   **chờ tiếp** (sshd vừa khởi động); chỉ dừng khi SSH trả lời rõ "Permission denied" (khoá thật sự bị từ chối).
2. **Rút card NAT** (`vmrun disconnectNamedDevice`). *Vì sao:* máy chủ chạy mã độc không được có đường ra Internet.
3. **Đồng bộ code** laptop → Ubuntu (file git theo dõi, chuyển đúng xuống dòng LF). *Vì sao:* Ubuntu luôn chạy đúng code
   đang sửa; `scp` tay từ thư mục làm việc Windows mang CRLF làm hỏng script bash.
4. **`sandbox start`**: bật worker máy 1 của mỗi chip (máy 2.. bật khi tới đợt).

Đổi cấu hình máy ảo: `lab.ps1 vm` → chọn → tắt mềm máy ảo, sửa `.vmx` (giữ `.vmx.bak`), bật lại, **rút NAT ngay**.
Không cho đổi khi đang có lượt chạy (tmux `sbxrun`).

## 3. `sandbox check` (trong Ubuntu) — mỗi mục: kiểm → hỏng thì in cách sửa → hỏi y/N

| Mục | Vì sao |
|---|---|
| gói apt, QEMU, tshark, SSH server, `/dev/net/tun` | Thành phần của quy trình CIC |
| QEMU / tshark như CIC (6.2 / 3.6) | Bản của worker CIC (`ubuntu:22.04`); dựng ở `/opt/jammy` bằng `setup/jammy_qemu.sh` (ghim gói, kiểm sha256), `/opt/jammy-qemu/switch.sh on|off` bật / tắt |
| image CIC | SHA-256 phải trùng file CIC (image quyết định cột dataset) |
| `~/sandbox_var`, `/etc/iot-sandbox.conf`, lệnh `lab` / `sandbox` | Dữ liệu chạy nằm ngoài repo |
| venv Python | Gói ghim phiên bản (worker + rich / numpy / pyarrow / dpkt) |
| sadf ghim bản | Giải mã sar bằng sysstat 12.7.9 cho ra đúng tập cột dataset (D8) |
| IP cố định Host-only, NetworkManager | Laptop luôn tìm thấy Ubuntu |
| cấu hình mạng riêng, tự dựng lại sau khởi động | Mỗi máy IoT 1 netns + gateway ngõ cụt (mục 4) |
| **KIỂM THẬT cô lập** | Đặt máy dò vào đúng vị trí máy IoT: chỉ tới được cổng worker; gateway, Ubuntu, máy khác, Internet đều bị chặn. Không đạt thì không chạy mẫu |
| INetSim không tự chạy | INetSim chỉ được bật trong gateway của máy đang chạy mẫu |
| quyền đọc RAM máy IoT | (Phần II) bộ đọc realtime cần `sudo -n` hẹp |
| số máy IoT chạy cùng lúc | Tính theo từng chip từ số đo: máy chủ không quá tải |
| guestinfo, tmux khi đăng nhập | Lab trên laptop đọc user / IP không cần mật khẩu |

## 4. Mạng cho từng máy IoT (`net/sandbox_net.sh`)

Sơ đồ card mạng, thuật ngữ (netns, tap, bridge, veth, iptables = tường lửa của Linux) và cách xử lý từng loại gói:
[`01_architecture.md`](01_architecture.md) mục 3. Ở đây chỉ ghi script làm gì:

| Lệnh / hàm | Làm gì |
|---|---|
| `sandbox_net.sh up` (`up_chip`, `up_gw`) | Tạo 2 netns mỗi máy, `tap0` + `br0` + cặp veth `eth0` ↔ `gw0`, IP, luật tường lửa cô lập; chạy lúc khởi động (systemd `iot-sandbox-net`) |
| `sim-up <máy> [--silent \| --inetsim]` (`sim_up_chip`) | Lúc bắt đầu mỗi mẫu: bật dnsmasq + INetSim trong `sbxg-<máy>`, luật REDIRECT; `--silent` thêm responder (`gw_responder`, đọc `net/responder.conf`, hoặc `$SBX_VAR/responder.conf` nếu có) và DROP phần còn lại |
| `sim-down <máy>` | Lấy log xong: tắt dịch vụ, xoá luật, về cô lập |
| `verify`, `probe` | Kiểm luật đúng; kiểm thật bằng máy dò đặt ở vị trí máy IoT |
| `sim-info --silent` | In thông số mạng (gồm responder, hàng xóm từng chip) → `run.json` `fake_net` |
| `nb-up <máy...>` / `nb-down` | Bật / tắt máy hàng xóm (`net/neighbors.py`, 1 tiến trình root cho mọi máy của lượt) khi `NB_ON=1`; `sandbox run --silent` tự gọi (`01_architecture.md` mục 3.4, D17) |

## 5. `sandbox run` — chạy mẫu thật (Phần I)

| # | Bước | Vì sao |
|---|---|---|
| 1 | Kiểm `SAMPLE_RUN_APPROVED=yes` (`--benign`: bỏ qua bước 1–3, lấy chương trình lành tính tự build trong `benign/build/manifest.tsv` đúng sha256, lọc `--only`) | Chỉ chạy mã độc khi GVHD cho phép; lành tính có nguồn trong git |
| 2 | `sandbox queue`: zip trong inbox → giải nén **trong Ubuntu** (7z, mật khẩu) → nhận chip bằng `file` → `samples/queue/<chip>/<sha256>`; bỏ họ Unknown (D12) | Không giải nén mẫu trên laptop; xếp theo chip như CIC |
| 3 | Lấy việc: mẫu ngoài Mirai trước (họ hiếm), `--only <file>` chỉ lấy đúng các hash trong file (đưa mẫu đã chạy lại hàng đợi), `--limit N` mỗi chip | `--only`: so 2 cấu hình phải cùng mẫu |
| 4 | Kiểm mạng riêng + **kiểm thật cô lập** trên mọi máy sẽ dùng | Không đạt → từ chối chạy |
| 5 | **Theo đợt từng chip**: hết chip này mới sang chip khác; số máy `SLOTS_<CHIP>` (ARM 2, chip khác 3; ≤ `SLOTS_PER_CHIP`, `--max-parallel` hạ thêm), 2 lần bắt đầu cách nhau ≥ `RUN_GAP_<CHIP>` (ARM 60 s, chip khác 25 s); bật worker máy 2.. khi tới đợt | Giống CIC (ARM 2 máy cách 60 s; chip khác 3 máy cách 24–27 s) |
| 6 | Mỗi mẫu: dựng mạng của máy đó (`--silent` + responder / `--inetsim` / cô lập) → đưa mẫu cho worker của máy đó → (nếu `--realtime`) bật bộ đọc | Worker CIC tự làm phần trong máy IoT (mục 6) |
| 7 | Chờ worker xong (có hạn `ANALYSIS_DURATION` + 600 s); quá hạn thì yêu cầu dừng | Không kẹt cả đợt vì 1 mẫu |
| 8 | Gom kết quả → `runs/<chip>/<sha256>/` (`strace.log`, `sar.out`, `network.pcap`, `qemu.log`, `run.json`), tắt INetSim, chuyển mẫu sang `samples/done/` | `run.json` ghi đủ để tái lập / audit (mục 8) |

Từ laptop, lượt chạy luôn nằm trong **tmux `sbxrun`** (`SbRun`): rớt SSH không giết lượt chạy, lab gắn lại để xem; nút Dừng
/ Ctrl+C → `sandbox` báo worker dừng, chờ dọn tối đa 120 s.

## 6. Trong máy IoT (worker CIC, `analysis.py`, chuỗi lệnh CIC giữ nguyên)

1. Giải nén image mới cho **mỗi** mẫu, bật QEMU đúng lệnh CIC (RAM, không `-smp`, card mạng) → không mẫu nào thấy dấu
   vết mẫu trước.
2. Chip có trong `NTP_OFF="<chip> ..."` (`responder.conf`, D20: x86): ngay khi vào shell, trước mọi lệnh CIC, chạy
   `uci set system.ntp.enabled=0; uci commit system; /etc/init.d/sysntpd stop`. *Vì sao:* lệnh CIC ghi
   `nameserver 8.8.8.8` vào `resolv.conf`, làm ntpd hỏi DNS ra mạng trong cửa sổ đo, còn dataset mã độc thì im
   (`emu/sandbox/experiments/ntp_x86_20261030/`). Chuỗi lệnh CIC phía sau giữ nguyên.
3. Trong máy: `cd /` (trừ ARM), `ifconfig`, tải mẫu từ worker, `chmod`, `tshark -i tap0` (ở Ubuntu), `sar -o sar.out 1`,
   `strace -f -tt -T -y -yy -s 2048 -o /strace.log ./exec`; chạy `ANALYSIS_DURATION` = 120 s (dataset: sar ~120 dòng).
4. Hết giờ: dừng tshark, `kill -9` strace rồi sar, `sync` và **chờ dấu `SBX_SYNCED`** (tối đa 60 s), chờ
   `POST_ANALYSIS_WAIT` = 5 s, tắt QEMU. *Vì sao:* tắt khi `sync` chưa xong làm mất đuôi file (từng 6/180 lượt).
5. **Lấy log từ ổ đĩa ảo** (`EXFILTRATE=disk`: `e2fsck -E journal_only` + `debugfs` đọc `strace.log`, `sar.out`) thay
   vì boot lại pha 2 như CIC. *Vì sao:* mẫu phá máy IoT thì pha 2 không gửi được; đọc đĩa vẫn lấy được cùng file.

## 7. `sandbox convert` — log thô → bảng giống dataset

| Nguồn | Cách làm | Vì sao |
|---|---|---|
| strace | Tách tên syscall từng dòng → cửa sổ trượt 20, bước 1, đếm theo cột `Call_*` của chip | Đúng cách dataset chia |
| sar | `sadf -j … -- -A` sysstat 12.7.9 (ARM nâng định dạng bằng `sadf -c` trước) → làm phẳng tên cột | Đúng tập / thứ tự cột dataset (D8) |
| pcap | Cửa sổ 10 gói, 39 đặc trưng CICIoT2023 | Như bài báo CIC |
| Tên tập | `_[model-<tên>+]<silent|inetsim>[+resp-<mã>][+nb-<mã>][+dns6][+ntpoff|+ntplate][+q62][+agent|+rt|+selftest]+hw<vCPU>x<số máy>[+sealed]`, nghĩa từng phần: `03_data_for_tam.md` mục 2 | D7: không trộn điều kiện / phần cứng |
| Nhiều hash một lần | `sandbox convert <sha> <sha> …` gộp bảng 1 lần (20 hash: 67 s thay 10,5 phút) | Gộp bảng là phần chậm |
| Trùng | Mỗi (chip, hash, tập) giữ lượt **mới nhất** | Chạy lại thì lấy bản mới. Lượt mới chạy lúc máy chủ bận cũng thay lượt cũ, nên kiểm boot trước khi xuất (D21) |
| sar hỏng | Vẫn ghi strace / pcap, `convert.sar.error` | Như hash `in_sar = 0` của dataset |

Ra: `features/_<tập>/<chip>/{strace,sar,pcap}.parquet` — cùng bố cục `dataset/<chip>/` mà `src/config.py` đọc.

## 8. `run.json` mỗi lượt

`provenance` (`code_sync`: commit lab đã gửi — `refs/sync/*` trên laptop — và `code_sha256` của `cli` / `net` /
`convert`; `repo_commit` là repo git cũ trên Ubuntu, **không** dùng để biết bản code; image / worker hash, QEMU, tshark,
vCPU, RAM, pip freeze), `fake_net` (mạng; `redirect.responder` = thông số responder theo chip), `dispatch` (chế độ,
số máy, gap, `rt_interval`), `concurrent_at_start`, `host_at_start` (load, RAM trống lúc bắt đầu), `host_during` (% bận,
% steal của máy chủ trong lúc chạy), `realtime`, chất lượng
(`missing`, `strace_nul_tail_bytes`, `guest_damaged`, `recovered_from_disk`), `convert`.

## 9. Menu 6 Lấy kết quả (`pull`), dashboard, `live`

- **pull**: `sandbox convert --all` trong Ubuntu → nén `features runs logs` → `scp` về → giải nén bằng `tar` của Windows
  (tar của Git Bash hiểu `D:\` sai). Ra `emu/sandbox/sandbox_pull/<giờ>/` (git bỏ qua).
- **live** (Phần II): đặt `RT_EDGE=127.0.0.1:9900` trong `sandbox.conf`; đường hầm `ssh -R 9900` chạy trong **vòng lặp tự
  nối lại**; chạy `src/realtime/live.py` (E9 của Tâm). Menu Theo dõi → 4 hỏi mô hình, mặc định luật không sar D19
  (`--task mirai --model-dir outputs/models/shortcut/bo100_nosar`, đúng lượt sống 3/11); chọn 2 = họ mã độc E9 3 nguồn
  (không có lớp lành tính, chương trình lành tính cũng bị gán 1 họ → chỉ dùng với mẫu mã độc). Không mở cổng trên laptop (laptop có Tailscale / VPN). Chạy theo lượt:
  `run_resp.sh RT=ram TAM_CONF="RT_EDGE=127.0.0.1:9900"` (tập `+rt` riêng); ví dụ đủ: `experiments/live_nosar_20261103/run_round.sh`.
- **dashboard**: `app.py` hỏi Ubuntu 1 lệnh SSH / 5 s (trạng thái máy, hàng đợi, CPU / RAM, route, đường hầm, log, tiến độ
  Phần I), đọc `live_status.json` trên laptop 1,5 s / lần; nút chạy / dừng là POST có token + kiểm Origin / Host, lệnh
  soạn từ danh sách trắng, chặn khi Ubuntu có route ra Internet / kiểm cô lập chưa đạt / đang có lượt.
  3 tab: **Tổng quan** (máy, hàng đợi, tiến độ Phần I); **Chạy mẫu** (Phần I / II, mạng — mặc định im lặng + responder,
  INetSim / cô lập để đối chiếu —, loại lượt, chip, N mẫu hoặc bộ hash cố định `experiments/*/hashes*.txt`; tóm tắt số máy
  / khoảng cách theo chip); **Sửa lỗi** (kết quả `sandbox check` gần nhất, nút Kiểm lại / Sửa mục hỏng = `sandbox check
  -y` trong tmux `sbxfix`, khoá khi đang chạy; phía laptop vẫn sửa bằng `lab doctor`). Mẫu thật xác nhận 2 lần; lượt chạy
  trong tmux `sbxrun`, nút Dừng gửi Ctrl+C. Terminal (`lab`) lo cài / kiểm / gửi mẫu / bật worker, menu Chạy của terminal
  có cùng lựa chọn cho lúc không dùng dashboard.
  Khung **Tổng kết đợt** (mục Cảnh báo & realtime, từ 15/11): theo luật `any`, tính trên mọi lượt từ lúc mở bộ nhận (không
  giới hạn 40 lượt): Mirai phát hiện / bỏ lọt, trung vị và p90 giây tới báo động, bắt ≤ 10 s, theo chip; lành tính báo nhầm
  theo chip. Số do `live.py` ghi vào `summary` của `live_status.json`; mở lại bộ nhận = đợt mới. Ubuntu bận (vừa bật,
  `unattended-upgrades`) làm 1 lần hỏi SSH quá hạn thì dashboard giữ số liệu cũ, chỉ báo "Chưa SSH được" sau 3 lần trượt liền.
  `lab` mở dashboard ở cửa sổ ẩn, lỗi ghi ra `emu/sandbox/dashboard.log` (git bỏ qua).

## 9b. Đồng bộ code và tái lập

- Code sang Ubuntu **chỉ qua lab** (`start` / `live` / `status`): `git archive` của commit `git stash create` (gồm cả phần
  sửa chưa commit, không gồm file chưa `git add`) → `tar` trong Ubuntu. Không `scp` từ thư mục làm việc.
- Repo có `.gitattributes` (văn bản LF, chỉ `.ps1/.bat/.cmd` CRLF) → checkout trên Windows không ra CRLF; script Python
  chạy trên laptop ghi file thì ghi LF.
- Mỗi lần đồng bộ, lab giữ commit đã gửi ở `refs/sync/<giờ>` (laptop) và ghi `.sync_rev` bên Ubuntu → `run.json`
  `provenance.code_sync`; `git checkout <sync>` ra đúng code của lượt đó; `code_sha256` để kiểm.
- Đổi cấu hình (`responder.conf`, `sandbox.conf`) hay đồng bộ code thì đợi lượt đang chạy xong: worker đọc lại cấu hình
  mạng mỗi mẫu, đổi giữa chừng là một lượt có 2 cấu hình.
