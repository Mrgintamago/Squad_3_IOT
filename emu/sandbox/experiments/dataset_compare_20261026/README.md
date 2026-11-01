# So mọi lượt mẫu thật của sandbox với dataset gốc, theo đợt (26/10)

- `export_runs.py`: chạy trên Ubuntu (`ssh … 'python3 - ~/sandbox_var [sample benign]' < export_runs.py > index.jsonl`; mặc định chỉ `sample`, thêm `benign` để lấy cả lượt lành tính), liệt kê lượt mẫu thật.
- Kéo `runs/<chip>/<lượt>/features/` của các lượt đó về laptop (tar qua ssh, ~150 MB), rồi
  `python -I -X utf8 compare.py <thư mục> dataset > report.md`. Không cần bật máy ảo.
- `compare.py` có van RAM: đọc dataset từng row group (cột Hash trước, bỏ row group không có hash cần), số cột mỗi lần
  theo RAM trống lúc chạy; RAM trống < 15 % thì chờ, quá 2 phút thì dừng (`CMP_RAM_SHARE`, `CMP_RAM_FLOOR`).
  Lần đầu đọc cả row group strace (~1 GB giải nén, ×3 khi lọc) làm laptop hết RAM. Bản có van: 752 lượt, 2 phút,
  RAM trống thấp nhất 12,3 GB (máy ảo tắt).
- Kết quả đầy đủ: `report.md` (752 lượt, 12 đợt; đợt = tập convert + phiên cách nhau > 30 phút; mỗi đợt × chip chỉ so
  hash có trong dataset; các đợt KHÁC bộ hash nên so giữa đợt chỉ là xu hướng).

## Kết luận

**Định dạng:** chuẩn (cột, thứ tự, cửa sổ; đã kiểm ở so 45 hash ARM). Lệch là ở nội dung:

| Chỉ số | Cô lập (rt+hw4x3, 25/10 05–08h) | INetSim (mọi đợt) | Dataset |
|---|---|---|---|
| cosine syscall p10 | 0,97–0,99 | 0,53–0,94 (bỏ đợt 5 hash) | 1 |
| pcap SYN / RST / ACK % (ARM) | 98 / 0 / 0 | ~50 / ~21 / ~48 | 89 / 2 / 6 (cùng hash) |
| pcap Telnet % (ARM) | 97 | 11–92 | 94 |
| DNS % (MIPS / MIPSEL / x86) | 3 / 4 / 7 | 2–41 | 0–3 |
| syscall lệch | gần như không | dataset nhiều `sendto` (+5–15 điểm), sandbox nhiều `fcntl` / `socket` / `connect` | |

1. **Mạng cô lập gần dataset hơn INetSim** ở phân bố syscall và cờ / giao thức pcap. INetSim nhận mọi kết nối (dummy)
   rồi đóng → nhiều RST / ACK, mẫu lặp `socket` / `connect` thay vì `sendto` quét. Khớp suy luận handoff: "Internet
   thật" của CIC phần lớn là quét không ai trả lời. → Hướng `--silent` (cô lập + chỉ DNS / HTTP trả lời) đúng; cần đo.
2. **Lệch không do mạng** (có cả ở đợt cô lập):
   - pcap chỉ 12–57 % số cửa sổ của dataset (trung vị theo hash) ở mọi đợt, mọi chip; cô lập 19–32 %.
   - strace: ARM trung vị 1,0 (khớp); MIPS / MIPSEL / x86 chỉ 0,3–0,66, kể cả đợt không realtime 8 vCPU. Phân bố
     syscall vẫn đúng (cosine ~0,98) → máy IoT chạy ít syscall hơn trong 120 s, nghi tốc độ giả lập (vd CIC chạy
     x86 có KVM, mình TCG lồng trong VMware) — chưa kiểm.
   - sar: dataset MIPS / MIPSEL chỉ 86–89 dòng, sandbox 119 (ARM / x86 cả hai 119–120). ldavg-1 sandbox cao gấp
     1,5–2 lần; usr ARM cao hơn (6–13 vs 4–5 %), MIPS / MIPSEL / x86 tương đương.
3. **Bỏ:** 2 đợt `inetsim+agent` 24/10 (phân tích 30 s, sar 28 dòng); đợt đo tốc độ 26/10 09:13 (40 lượt, không có
   features). Đợt `hw8x5` và `hw8x4` 17:21 bị quá tải: sar rơi còn 87–117 dòng.
   **Đã làm 27/10:** 200 lượt này chuyển sang `~/sandbox_var/runs_bo/` (danh sách: `set_section3.txt`), dựng lại
   `features/`: còn 552 lượt mẫu thật.

## Chuẩn bị chạy thử (27/10, chốt: mỗi lượt thử ~10 mẫu, không chạy hết)

- **Bộ hash:** `experiments/net_silent_20261026/hashes10.txt`: 10 ARM + 10 MIPS, đều có lượt gốc trong đợt Phần I
  26/10 (`inetsim+hw8x4`), mỗi chip 3 họ khác Mirai + 7 Mirai.
- **(f) đã làm:** `SLOTS_<CHIP>` / `RUN_GAP_<CHIP>` trong `sandbox.conf` (thiếu thì dùng `SLOTS_PER_CHIP` / `RUN_GAP`);
  Ubuntu đặt ARM 2 máy / 60 s, MIPS / MIPSEL / x86 3 máy / 25 s. Sửa kèm: `load_conf` trước bỏ qua khoá có chữ số
  (`SLOTS_X86`).
- **(i) đã làm:** `run.json` có `host_during` (% CPU máy chủ bận, % steal = Windows chiếm CPU của máy ảo trong lượt);
  `host_at_start.cpu`. Laptop lúc chuẩn bị: cắm sạc, Legion Performance Mode; còn GenshinImpact chạy (5,2 GB) → tắt trước
  khi chạy thử.
- **(j) đã làm:** convert ghi `convert.quality`: `sar_thieu_dong:<n>` (ARM / x86 < 119 dòng), `steal:<%>` (> 5 %).
  Chỉ đánh dấu, không bỏ lượt. Test `test_quality`.
- **(a) bỏ:** IP máy IoT đặt tĩnh bằng `analysis.py` của CIC; bên CIC máy IoT nối bridge Docker, Docker không có máy chủ
  DHCP → DHCP của CIC cũng không ai trả lời. Khác tỉ lệ DHCP không do thiếu máy chủ DHCP.
- **(b) kết quả (pcap đợt Phần I 26/10):** bắt gói đủ ~118 s (115–133), không bị cắt. Mẫu **gửi ít gói hơn**: ARM 64
  gói / lượt (dataset cùng hash ~300), MIPS 1.182 (~3.320); đích chính Telnet 23 / 2323. Nghi: INetSim nhận kết nối nên
  mẫu sa vào bắt tay / đăng nhập thay vì quét tiếp; khi cô lập thì DNS không trả lời nên mẫu chờ phân giải. Mạng im lặng
  (DNS trả lời, cổng quét không ai trả lời) là đúng phép thử cho giả thuyết này → R1.

**Các lượt thử (đã chạy 27/10, kết quả mục dưới):**

| Lượt | Mẫu | Cấu hình | So với |
|---|---|---|---|
| R1 | ARM 10 + MIPS 10 | f + `--silent`, không realtime | lượt gốc (INetSim, 4 máy / 25 s) cùng hash |
| R2 | ARM 10 | f + cô lập | R1 |
| R3 | MIPS 10 | như R1 nhưng `--max-parallel 1` | R1 |

## Kết quả R1–R3 (27/10 01:22–02:36, 40/40 lượt đạt)

Số đầy đủ: `report_r123.md` (cùng `compare.py`, chỉ 20 hash của `hashes10.txt`). Tỉ lệ = sandbox / dataset cùng hash.

| Lượt | Chip | strace cửa sổ (trung vị) | trong 0,8–1,25 | < ½ | cosine syscall trung vị / p10 | sar dòng sb / ds | pcap cửa sổ | SYN / RST / ACK % sb (ds) |
|---|---|---|---|---|---|---|---|---|
| gốc INetSim 4 máy / 25 s | ARM | 0,91 | 60 % | 30 % | 0,99 / 0,64 | 119 / 119 | 0,36 | 48 / 20 / 52 (72 / 5 / 8) |
| R1 im lặng 2 máy / 60 s | ARM | 1,00 | 90 % | 0 % | 1,00 / 0,99 | 119 / 119 | 0,28 | 95 / 0 / 0 |
| R2 cô lập 2 máy / 60 s | ARM | 1,00 | 90 % | 0 % | 1,00 / 0,99 | 119 / 119 | 0,28 | 96 / 0 / 0 |
| gốc INetSim 4 máy / 25 s | MIPS | 0,30 | 30 % | 70 % | 0,97 / 0,91 | 119 / 88 | 0,22 | 48 / 21 / 39 (71 / 9 / 9) |
| R1 im lặng 3 máy / 25 s | MIPS | 0,83 | 40 % | 20 % | 1,00 / 0,99 | 119 / 88 | 0,31 | 87 / 0 / 0 |
| R3 im lặng 1 máy | MIPS | 1,00 | 80 % | 0 % | 1,00 / 0,99 | 119 / 88 | 0,39 | 91 / 0 / 0 |

- Lượt mới: `host_during.steal_pct` = 0 cả 40 lượt, `convert.quality` không cờ nào (gốc ARM có 1 lượt thiếu dòng sar).
  CPU máy chủ bận trung vị: ARM 15–17 %, MIPS 3 máy 33 %, MIPS 1 máy 13 %.
- **Bỏ INetSim là cái lợi lớn nhất:** hết RST / ACK giả (20 / 52 % → 0), hết thiếu `sendto` (dataset hơn 11 điểm % →
  1–2), cosine p10 ARM 0,64 → 0,99. Im lặng và cô lập cho kết quả gần như trùng trên 10 hash ARM này (mẫu nối thẳng IP,
  ít hỏi DNS).
- **MIPS ít syscall là do tải:** cùng mạng im lặng, 3 máy → 0,83, 1 máy → 1,00 (80 % hash trong 0,8–1,25). Giả thuyết
  (c) "mẫu ít việc" sai. Giá: 1 máy chạy 10 mẫu mất 24 phút (3 máy 8 phút).
- R1 đổi cùng lúc mạng và số máy / nhịp, nên phần ARM cải thiện chưa tách được cho từng thứ (R2 chỉ cho biết im lặng ≈
  cô lập).
- **Còn lệch:** pcap vẫn chỉ 28–39 % số cửa sổ của dataset; SYN cao hơn (87–96 vs 71–72 %), RST / ACK 0 vs 5–9 %
  (dataset có ít gói trả lời; nguồn chưa rõ), UDP / DHCP / ICMP thấp hơn. sar MIPS sandbox 119 dòng vs dataset 88 — CIC
  rớt dòng sar MIPS nhưng số syscall lại bằng lượt 1 máy của mình, chưa giải thích được. ARM `usr` 5–7 % vs 4,9.

## Dịch ngược mạng của CIC từ dataset (27/10)

sar của dataset có bộ đếm mạng **trong kernel máy IoT** (`net-ip`, `net-tcp`, `net-eicmp`, `net-dev`). So tổng 120 s,
trung vị theo hash, 10 hash / chip của `hashes10.txt`:

| | ARM ds | ARM im lặng | MIPS ds | MIPS im lặng 1 máy | MIPS INetSim |
|---|---|---|---|---|---|
| gói gửi (`txpck`) | 90 | 85 | 2.052 | 1.727 | 638 |
| gói nhận (`rxpck`) | 255 | 4 | 1.544 | 53 | 414 |
| IP nhận / giao cho socket (`irec` / `idel`) | – | – | 1.405 / ~45 | 45 / 45 | 412 |
| ICMP unreachable / time exceeded nhận | – | – | 8 / ~3 | 0 / 0 | 0 |
| UDP nhận / gửi (`idgm` / `odgm`) | – | – | 12 / 54 | 45 / 45 | 46 / 47 |

(ARM: kernel không cho bộ đếm `net-tcp` / `net-ip` ở cả dataset lẫn sandbox, chỉ có `net-dev`.)

- **Phía gửi đã khớp** (ARM 85 / 90, MIPS 1 máy 1.727 / 2.052). **Thiếu là phía nhận**: phần gói pcap còn thiếu (ARM
  ~300 vs 64, MIPS ~3.300 vs ~1.200) gần bằng đúng số gói nhận còn thiếu.
- MIPS của CIC nhận 400–5.200 gói IP nhưng chỉ ~45 gói được giao cho socket, không chuyển tiếp, không lỗi → bị tường lửa
  của image (OpenWrt) bỏ. Hợp với: Mirai quét SYN bằng raw socket, **máy thật trên Internet trả SYN-ACK / RST**, kernel
  không biết kết nối đó nên tường lửa bỏ.
- Có ICMP **time exceeded** (chỉ router thật giữa đường mới gửi), TTL trong pcap 56–63 (đi qua nhiều chặng), UDP chỉ ~20 %
  có trả lời (DNS / C2 thật, nhiều cái chết).
- → **Máy IoT của CIC ra được Internet thật** (ít nhất NAT chiều đi). Mình cô lập nên không bao giờ có phần nhận này;
  đổi INetSim / im lặng / cô lập không bù được.

## Đề xuất (27/10)

1. **Đo gateway im lặng cùng hash.** `--silent` đã có (chỉ DNS + dịch vụ INetSim trả lời, gói khác DROP, không RST).
   Kết quả cô lập hiện có chưa so công bằng: khác bộ hash với Phần I (chung 8/45 ARM, 14/45 MIPS, 0 MIPSEL / x86),
   chạy có realtime 4 vCPU, và cô lập thì HTTP luôn 0 trong khi dataset có HTTP. Chạy 45 hash ARM của bộ Phần I
   (`experiments/net_silent_20261026/hashes.txt`) 2 lần: `--silent` và cô lập (~40 phút / lần, 4 máy, không realtime),
   so 3 cột cùng hash im lặng / cô lập / INetSim. Cái nào gần hơn làm chuẩn Phần I cho cả 4 chip.
2. **Khác (theo lợi / công):**
   - (a) DHCP trả lời trong gateway (dnsmasq DHCP trong netns sbxg): dataset DHCP 7–34 %, sandbox 2–23 %; CIC có
     router cấp IP. Ít rủi ro, vẫn cô lập.
   - (b) Tìm vì sao pcap chỉ 12–57 % số cửa sổ kể cả cô lập: 1 mẫu, so gói / giây và thời lượng bắt gói với dataset.
   - (c) MIPS / MIPSEL / x86 ít syscall: sar dataset MIPS lấy mẫu 1 s trong 120 s nhưng chỉ còn trung vị 95 dòng →
     máy MIPS của CIC quá tải (mẫu bận); máy mình đủ 119 dòng → mẫu "nhàn". Thử 10 hash MIPS với 1 máy vs 4 máy: số
     syscall không tăng thì không phải do tải mà do mẫu ít việc (thiếu mạng).
   - (d) ICMP (dataset 2–10 %, sandbox 0): có thể là unreachable từ router thật; giả ra là bịa lưu lượng → không làm,
     ghi vào báo cáo.
   - (e) Chốt tối đa 4 máy / chip (5 máy làm sar rớt dòng).
3. **Hạ tầng giống CIC (27/10).** Số liệu: dataset ARM 97 % hash đủ ≥ 119 dòng sar, **0 hash 100–118 dòng**; sandbox
   ARM (552 lượt giữ): 28/160 lượt 100–118 dòng — Phần I không realtime 8 vCPU 4 máy vẫn 5/45 (11 %), có realtime
   4 vCPU 22/60 (37 %); 4 lượt sadf không đọc được sar đều ở đợt có realtime. → máy IoT ARM của CIC luôn dư CPU,
   của mình thì không. Thiếu sar hẳn: dataset ARM 2 %, sandbox 4/160 (2,5 %) — tương đương.
   - (f) **Song song + nhịp bắt đầu theo từng chip như CIC** (`cic_sandbox_doi_chieu.md` mục 3): ARM trung vị 2 máy,
     cách nhau 60 s; MIPS / MIPSEL / x86 3 máy, 24–27 s. Mình đang 4 máy, 25 s cho mọi chip. Cần `SLOTS_PER_CHIP` /
     `RUN_GAP` theo chip. Kỳ vọng: ARM hết rớt dòng sar; MIPS / MIPSEL rớt nhiều hơn, tiến về dataset (95 / 98 dòng).
   - (g) **Phần mềm máy chủ như CIC:** CIC Ubuntu 22.04 (QEMU 6.2, tshark 3.6, sysstat 12.5.2); mình Ubuntu 24.04
     (QEMU 8.2.2, tshark 4.2.2, sysstat 12.6.1). QEMU khác bản đổi tốc độ TCG (số syscall / 120 s), tshark khác bản có
     thể đổi pcap. Cách rẻ: rootfs Ubuntu 22.04 (đúng gói Dockerfile worker CIC) chỉ để chạy `qemu-system-*` + `tshark`,
     gọi trong netns sẵn có → giữ nguyên lớp cô lập. Đo lại 45 hash ARM + 45 MIPS trước khi đổi hẳn.
     Đánh giá 27/10: sysstat máy chủ không ảnh hưởng (sar chạy trong máy IoT, image trùng CIC; mình chỉ giải mã bằng
     sadf 12.7.9 ghim); tshark ảnh hưởng ít (chỉ ghi gói, đặc trưng do code mình tính; còn rơi gói / dấu thời gian);
     QEMU có thể đổi tốc độ giả lập nhưng chưa đo, và số liệu chỉ vào tải / mạng hơn (ARM cùng QEMU 8.2 khớp số syscall;
     MIPS của CIC quá tải = mẫu bận hơn). → Hạ ưu tiên: đo trước 10 hash / chip bằng QEMU 6.2 vs 8.2, lệch < ~10 % thì
     giữ Ubuntu 24.04.
   - (h) **Kết thúc lượt như CIC:** CIC `kill -9` strace / sar, chờ `POST_ANALYSIS_WAIT` 30 s rồi mới tắt QEMU; mình 5 s
     + chờ `SBX_SYNCED`. Kiểm lại có làm đuôi sar / strace khác dataset không (sar hỏng trang cuối).
   - (i) **Máy chủ ổn định khi chạy:** laptop cắm sạc, chế độ hiệu năng cao, không chạy game / app nặng (26/10 có
     game giữ 11 GB RAM); ghi trạng thái nguồn / tải Windows vào `run.json`. TCG ăn theo xung CPU nên đổi chế độ nguồn
     là đổi số syscall.
   - (j) **Kiểm định lượt trước khi nhận vào tập:** lượt sar < 119 dòng (ARM / x86) hoặc tải máy chủ lúc chạy > ngưỡng
     → đánh dấu chạy lại thay vì trộn vào tập (dataset ARM / x86 không có lượt 100–118 dòng).

## Câu hỏi mở

- Vì sao pcap ít cửa sổ hơn cả khi cô lập: tốc độ quét của mẫu (CPU giả lập) hay CIC bắt gói ở chỗ khác / lâu hơn?
- Tốc độ giả lập MIPS / MIPSEL / x86 so với CIC: đo số syscall / giây của cùng 1 mẫu lành (busybox) giữa các chip.
- sar MIPS dataset 86–89 dòng: CIC chạy sar với khoảng lấy mẫu khác cho MIPS, hay sar trong máy MIPS chậm?
