# Responder (k): giả "Internet trả lời" trong gateway netns — lượt thử K 27/10

Chốt (grilling 27/10, Q1–Q8): mạng im lặng + responder chỉ bằng iptables trong netns gateway (vẫn cô lập,
`ip_forward=0`), hiệu chỉnh theo dataset; thử trên đúng 20 hash của A/B rồi mới tính số máy.

## Cách làm

- `sandbox_net.sh` (opt-in, chỉ khi `$SBX_VAR/responder.conf` có `RESP_ON=1` và chạy `--silent`): chọn đích **cố định
  theo 10 bit thấp IP đích** (u32) → phần `synack` (chỉ cổng quét, REDIRECT về listener giữ socket 20 s), `rst`,
  `unreach` (REJECT icmp-host-unreachable), còn lại im lặng; DNS bỏ theo xác suất mỗi gói; TTL đặt theo kết nối
  (CONNMARK). Lần thử đầu dùng `statistic` mỗi gói → SYN gửi lại bị chọn lại (34/40 RST thay vì ~50 %) → đổi sang u32.
- `calib.py` → `calib.md` (bộ đếm sar + pcap của dataset, mọi hash mã độc) → `responder.conf` ban đầu.
- `run_resp.sh`: K1 = R1 (ARM 2 máy / 60 s + MIPS 3 máy / 25 s), K3 = R3 (MIPS 1 máy), QEMU 6.2 + tshark 3.6, cùng
  `hashes10.txt`. 30/30 lượt đạt (12:28–13:37).
- So: `dist_k.md` (KS-D / W/σ, nền dataset cố định), `report_k.md` (compare.py), `direction.py` (hướng lệch, bảng dưới).

## Kết quả

KS-D TB (strace / sar / pcap), A = QEMU 6.2 im lặng không responder:

| Chip / máy | A | K |
|---|---|---|
| ARM 2 máy | 0,024 / 0,144 / 0,315 | 0,047 / 0,194 / 0,310 |
| MIPS 3 máy | 0,046 / 0,299 / 0,264 | 0,116 / 0,346 / 0,300 |
| MIPS 1 máy | 0,026 / 0,236 / 0,284 | 0,113 / 0,342 / 0,297 |

**Responder như hiện tại làm xấu đi**, cả strace (đang khớp dưới nền thì bật ra ⚠️ / ❌). Hướng lệch (`direction.py`,
tổng mỗi hash; cờ = phần cửa sổ pcap):

| | ARM A | ARM K | ARM dataset | MIPS A 1 máy | MIPS K 1 máy | MIPS dataset |
|---|---|---|---|---|---|---|
| `recvfrom` | 98 | 2.294 | 635 | 86 | 2.170 | 256 |
| `sendto` | 18.607 | 3.793 | 21.110 | 22.706 | 8.564 | 23.004 |
| `socket` | 132 | 882 | 231 | 1.180 | 802 | 1.312 |
| cửa sổ strace | 5.472 | 3.387 | 5.253 | 3.999 | 2.254 | 4.021 |
| pcap RST / ACK | 0 / 0 | 0,24 / 0,48 | 0,05 / 0,08 | 0 / 0 | 0,28 / 0,29 | 0,09 / 0,09 |
| sar card WAN rx / tx (gói/s) | 0,04 / 8,5 | 2,5 / 3,6 | 3,7 / 9,6 | 0,45 / 14,2 | 2,4 / 5,6 | 22,2 / 21,5 |

- **Trả lời quá nhiều**: scanner Mirai đọc mọi gói TCP về bằng raw socket (`recvfrom`) → K nhận gấp 3,6× (ARM) /
  8,5× (MIPS) dataset; máy quét bận xử lý trả lời nên **gửi ít đi** (`sendto` còn 20–40 %, card WAN tx giảm một nửa).
  ARM nhận SYN-ACK nên mở kết nối thật nhiều (`socket` 882 vs 231).
- **sar rx của dataset không phải trả lời TCP.** MIPS dataset nhận 22 gói/s ≈ gửi, nhưng `recvfrom` chỉ 256 / lượt →
  phần lớn gói nhận không tới máy quét (khác TCP / không phải trả lời cho nó). `calib.py` dùng rx/tx của sar nên đặt
  tỉ lệ trả lời quá cao. Phải hiệu chỉnh theo `recvfrom` (strace) + RST / ACK (pcap), không theo sar rx.
- Tốt lên: TTL TB về đúng dataset (63,5 → 66–68 vs 67), ARM card WAN rx 0,04 → 2,5 (dataset 3,7), pcap Std / UDP /
  Telnet gần hơn.
- Ước lượng lại theo `recvfrom` (nhận thêm do responder: dataset − A so với K − A): MIPS ≈ 8 % mức K → tổng đích trả
  lời ≈ 0,045 (thay 0,57); ARM ≈ 24 % → ≈ 0,22 (thay 0,95). Đối chiếu pcap RST / ACK cũng chỉ ra cỡ 1/3–1/5.

## K′ (13:57–15:03): hạ rst / synack (MIPS × 0,08, ARM × 0,24), giữ dns_drop / unreach / TTL

30/30 đạt. Chạy bằng `analyze.sh` → `dist_kp.md`, `report_kp.md`, `direction_kp.md`.

| Chip / máy | KS-D strace / sar / pcap: A | K | K′ |
|---|---|---|---|
| ARM 2 máy | 0,024 / 0,144 / 0,315 | 0,047 / 0,194 / 0,310 | 0,048 / 0,182 / **0,247** |
| MIPS 3 máy | 0,046 / 0,299 / 0,264 | 0,116 / 0,346 / 0,300 | 0,101 / 0,373 / **0,232** |
| MIPS 1 máy | 0,026 / 0,236 / 0,284 | 0,113 / 0,342 / 0,297 | 0,091 / 0,337 / **0,230** |

| | ARM K′ | ARM dataset | MIPS K′ 1 máy | MIPS A 1 máy | MIPS dataset |
|---|---|---|---|---|---|
| `recvfrom` | 1.905 | 635 | **320** | 86 | **256** |
| `sendto` | 5.798 | 21.110 | 11.644 | 22.706 | 23.004 |
| `socket` | 709 | 231 | 911 | 1.180 | 1.312 |
| pcap RST / ACK | 0,10 / 0,35 | 0,05 / 0,08 | 0,03 / 0,03 | 0 / 0 | 0,09 / 0,09 |
| TTL TB | 66,0 | 67,0 | 63,6 | 63,5 | 66,7 |

- **MIPS:** `recvfrom` đã khớp dataset (320 vs 256), pcap tốt nhất từ trước tới giờ (❌ 10 → 6). Nhưng `sendto` vẫn chỉ
  50–70 % dataset ở **mọi** hash (A ≈ dataset), strace KS-D 0,09–0,10 vs A 0,03–0,05. Trả lời TCP giờ rất ít nên nghi
  phạm chính là `dns_drop=0.72` (A: DNS luôn được INetSim trả lời): mã độc chờ DNS hết hạn → ít thời gian quét. RST / ACK
  hơi thiếu (0,03 vs 0,09) nhưng `recvfrom` đúng → giữ.
- **ARM:** RST gần dataset (0,10 vs 0,05) nhưng ACK 0,35 vs 0,08 và `socket` 709 vs 231 → SYN-ACK vẫn quá nhiều: máy
  quét mở kết nối Telnet thật tới mọi đích trả SYN-ACK, bận dò mật khẩu nên `sendto` còn 27 %. Cần hạ riêng `synack`.
- TTL MIPS về 63 vì đích trả lời quá ít (TTL chỉ đặt trên gói trả lời) — dataset 66,7 gợi ý CIC còn nhận gói khác
  (câu hỏi mở bên dưới).
- Đề xuất K″ (mỗi chip đổi 1 thứ): ARM `synack` 0,11 → 0,02 (giữ rst 0,11); MIPS `dns_drop` 0,72 → 0 (giữ TCP).

## K″ (15:29–15:55, chỉ K1: ARM 2 máy + MIPS 3 máy, ~26 phút): ARM synack 0,11 → 0,02; MIPS dns_drop 0,72 → 0

20/20 đạt. `dist_k2.md`, `report_k2.md`, `direction_k2.md`, `index_k2.jsonl`. Log ghi cấu hình + sha256 code (mục Tái lập).

| Chip / máy | KS-D strace / sar / pcap: A | K′ | **K″** |
|---|---|---|---|
| ARM 2 máy | 0,024 / 0,144 / 0,315 | 0,048 / 0,182 / 0,247 | **0,031 / 0,114 / 0,189** |
| MIPS 3 máy | 0,046 / 0,299 / 0,264 | 0,101 / 0,373 / 0,232 | **0,018 / 0,244 / 0,248** |

| / hash | ARM K″ | ARM dataset | MIPS K″ (3 máy) | MIPS dataset |
|---|---|---|---|---|
| `sendto` | 15.989 | 21.110 | **23.680** | 23.004 |
| `socket` | 668 | 231 | 1.385 | 1.312 |
| `recvfrom` | 3.092 | 635 | 1.006 | 256 |
| cửa sổ strace | 4.757 | 5.253 | 4.311 | 4.021 |
| pcap RST / ACK | 0,085 / 0,23 | 0,05 / 0,08 | 0,03 / 0,03 | 0,09 / 0,09 |

- **MIPS:** bỏ DNS chính là thứ kìm máy quét — trả DNS đủ thì `sendto`, `socket`, số cửa sổ strace về đúng dataset;
  strace KS-D 0,018 (tốt nhất từ trước, 15/15 đặc trưng ✅), sar 0,244 (tốt nhất). `recvfrom` lại cao (1.006 vs 256) vì
  quét nhiều hơn → nhiều RST hơn; pcap RST / ACK vẫn thiếu (0,03 vs 0,09) → hai số đo kéo ngược nhau, giữ nguyên.
- **ARM:** sar 0,114 và pcap 0,189 tốt nhất từ trước, strace gần A. Còn `recvfrom` / `socket` / ACK cao: phần RST 0,11
  (mỗi RST về máy quét đọc 1 lần, C2 trúng đích RST thì kết nối lại liên tục).
- Đề xuất: **giữ K″ làm cấu hình responder** (MIPS đạt; ARM đã tốt hơn A ở sar / pcap). Có thể thử thêm ARM rst
  0,11 → 0,05 (1 thay đổi) hoặc sang bước số máy (`run_slots.sh`) — làm cả hai ở K‴ (mỗi chip đổi 1 thứ).
- Lưu ý: các `dist_*.md` đã tạo lại 27/10 16:10 sau khi sửa `dist.py` (bộ nền đổi theo tiến trình, xem Tái lập) — số
  KS-D cột sandbox không đổi, cột nền / số ✅ có thể khác bản cũ chút ít.

## K‴ (16:35–17:06): ARM rst 0,11 → 0,05 (2 máy); MIPS giữ K″, 3 máy → 2 máy — mỗi chip đổi 1 thứ

20/20 đạt, lượt đầu tiên có `provenance.code_sync`. `dist_k3.md`, `report_k3.md`, `direction_k3.md`, `index_k3.jsonl`,
`per_hash_mips.md` (so lại khi bỏ hash `ed6baf48`, `per_hash.py`).

| Chip | KS-D strace / sar / pcap K″ | K‴ |
|---|---|---|
| ARM (rst 0,11 → 0,05) | 0,031 / 0,114 / 0,189 | 0,030 / 0,119 / 0,186 |
| MIPS (3 → 2 máy) | 0,018 / 0,244 / 0,248 | 0,028 / 0,250 / 0,239 |

- **ARM:** pcap RST 0,049 = dataset 0,052; `recvfrom` 3.092 → 1.996 (dataset 635), `socket` 668 → 589 (231), ACK
  0,23 → 0,19 (0,08). KS-D tổng gần như không đổi. → **giữ rst 0,05** (khớp RST, gần `recvfrom` hơn). Còn `socket` / ACK
  cao: kết nối Telnet thật tới đích SYN-ACK (synack 0,02) — bước sau nếu cần.
- **MIPS 2 máy kém 3 máy** (`sendto` 19.375 vs 23.680; bỏ `ed6baf48`: 17.274 vs 21.792, dataset 20.439) — đều ở cả 6 hash
  còn hoạt động (3 máy cao hơn 6–39 %), dù máy chủ lúc 2 máy nhẹ hơn (bận 16–26 % vs 23–38 %, steal 0). Ngược với lượt A
  (1 máy > 3 máy). → **nhiễu giữa 2 lần chạy cùng cấu hình** (Mirai quét IP ngẫu nhiên, trúng đích có trả lời khác nhau)
  lấn tác động của số máy; 10 hash × 1 lượt không đủ để kết luận số máy.
- `ed6baf48` không đổi kết luận nào (bảng `per_hash_mips.md`).
- Đề xuất: đo **nhiễu lặp lại** (chạy lại đúng 1 cấu hình 2–3 lần) trước khi so số máy; so số máy trên bộ 300 (nhiều hash
  hơn → trung bình ổn hơn).

## Câu hỏi mở

- Gói nhận "không phải trả lời TCP" của CIC là gì (MIPS 22 gói/s)? ICMP (pcap 7 %, ta 0,1 %), gói rác Internet vào IP
  công cộng, hay broadcast trong LAN của CIC? Ảnh hưởng sar `proc` / `cswch` / `paging.fault`?
- 1 lượt A3 (`ed6baf48…_20261027112413`) không có `sar.parquet` (không ảnh hưởng bảng trên).

## Trạng thái

QEMU 6.2 + tshark 3.6 đang BẬT; `responder.conf` trên Ubuntu = bản K′, `RESP_ON=1` (chỉ có tác dụng khi `--silent`).
Bước sau: xem K″ / K‴; `run_slots.sh` (MIPS 2 máy, ARM 4 máy / 25 s) đã chép sẵn sang Ubuntu.

## Tái lập

| Thứ | Ở đâu |
|---|---|
| Thông số responder của từng lượt | `run.json` → `fake_net.redirect.responder` (ghi lúc chạy, theo chip); lịch sử K / K′ / K″ trong chú thích `responder.conf` |
| Bộ lượt đã phân tích | `index_k.jsonl` (K), `index_kp.jsonl` (K′) → `INDEX=index_kp.jsonl bash analyze.sh <tmp>` cho lại đúng `dist_kp.md` (dist.py seed cố định theo chip + bộ hash) |
| Bản code đã chạy | Từ K″: log `~/sandbox_var/tmp/resp_*.log` mục "cấu hình" (sha256 `sandbox.py`, `sandbox_net.sh`, sandbox.conf, QEMU / tshark). Từ lần đồng bộ sau 27/10 15:40: `run.json` → `provenance.code_sync` (commit `refs/sync/*` trên laptop = đúng cây code đã gửi) + `provenance.code_sha256` (cli / net / convert) |
| QEMU 6.2 / tshark 3.6 | `setup/jammy_qemu.sh` + `setup/jammy_packages.txt` + `setup/jammy_qemu_sha256.txt` |
| Bộ hash | `../net_silent_20261026/hashes10.txt`; bộ 300: `../set300_20261027/hashes300.txt` |

Giới hạn: `provenance.repo_commit` của mọi lượt trước đó ghi `94c0d66` (repo git cũ trên Ubuntu; lab đồng bộ bằng
`git archive`, không đẩy `.git`) → **không** dùng để biết bản code. K / K′ chạy trên cây code chưa commit của 27/10 (chỉ
có `fake_net` trong `run.json` + mô tả ở đây). Hành vi mã độc (quét IP ngẫu nhiên, giờ) không lặp lại từng gói — lặp lại
ở mức phân phối (KS-D), nên so bằng nhiễu nền chứ không so từng giá trị.
