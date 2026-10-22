# Kiến trúc pipeline thời gian thực (T7): nghiên cứu, đề xuất và kế hoạch đo

Ngày: 2026-10-21. Người yêu cầu: Tâm. Bản 2: cập nhật theo quyết định của Tâm là **cả 3 nguồn (strace, sar, pcap)
đều phải sống**, Quang làm bộ chuyển tiếp (forwarder), và theo mục tiêu đo của T7 (mục 2).

Phạm vi: phần của nhóm Tâm, tức là **nhận dữ liệu Quang gửi ra từ sandbox → tách (parse) → dựng cửa sổ và đặc trưng →
mô hình chấm điểm → quyết định và phản ứng → đo thời gian phát hiện**. Phần thu dữ liệu (sandbox, QEMU, tshark,
strace, sar, forwarder) là của Quang; ở đây coi là **giao diện** (mục 9) mà hai bên cùng chốt.

Ký hiệu nguồn: **[đọc từ file]** (đọc trong repo), **[đo]** (đã chạy script trong `src/realtime/`, kết quả ở
`outputs/results/realtime/`), **[ước lượng]** (suy ra, chưa đo), **[tài liệu]** (nguồn ngoài, mục 16).

## 0. Trạng thái (2026-10-22)

**Đã xong**
- Bản 1: đọc sandbox của Quang, đo tải dữ liệu và tốc độ từng khối (`bench_realtime.py`, mục 5–6). Tốc độ dữ liệu tính
  lại theo thời lượng từng lần chạy (review của Quang).
- Bản 2: cả 3 nguồn sống, không cần đa luồng (8.2), reset giữa các mẫu (4.2), giao diện NDJSON (9), kế hoạch đo TTD (10),
  chống lối tắt (11), thay đổi offline (12), câu hỏi cho Quang (14).
- Đo forwarder trong máy MIPS thật: đủ 19 lần chạy (4 cách + cổng nối tiếp, 2 tải), lệch giờ máy ảo, độ lệch đặc trưng sar
  do forwarder (7.2), dư âm khi không reset (7.4).
- Code đặc trưng cộng dồn dùng chung (`src/realtime/stream_features.py`): khớp **từng giá trị** với bảng tiền tố offline
  trên **toàn bộ 2.724 lần chạy validation** (strace, sar khớp tuyệt đối; pcap lệch tối đa 6e-8 do float32); dựng lại
  dòng strace từ dãy syscall khớp 1.288.681/1.288.681 dòng (`outputs/results/realtime/stream_parity.json`).
- So sánh công cụ forwarder có kiểm chứng chéo (7.3): Wazuh, Splunk, Fluent Bit, Vector, Filebeat đều không hợp; dùng
  busybox có sẵn.
- Xem xét độc lập code mới: 17 lỗi xác nhận (chủ yếu ở cách đối chiếu và báo cáo, không đổi đặc trưng), đã sửa hết; thêm
  biến thể `nonet` (sar bỏ cột mạng và ngắt, 7.5).
- E9 `src/offline/exp_stream.py` chạy trên validation (mô hình theo tầm, ngưỡng theo lần chạy, hợp nhất, kiểm soát lối
  tắt). Phản biện kết quả lần 1 (41 điểm): đã sửa đồng hồ pcap (dùng `Number × IAT`), hiệu chỉnh bỏ-một-ra, khoảng tin
  cậy, kiểm tra chia đôi, nhóm theo họ / chip / dấu strace, đầu dò không nhìn trước tương lai, trễ forwarder, bộ phát lại
  gửi theo khối và đo CPU đúng. Kết quả: mục 10.5.
- Bộ phát lại `src/realtime/replay.py` chạy lại với mô hình mới (mục 10.5.8).
- Phản biện kết quả lần 2 (24 điểm, không điểm nào đổi số chính): đã sửa hết (kiểm tra chia đôi, đo đỉnh CPU, chọn lần
  chạy nặng, cách viết).
- **Mở test 1 lần** (Tâm đồng ý, 2026-10-22, 02:23–02:35 UTC): kết quả mục 10.5.11: các số gộp và theo chip khớp validation (chênh ≤ ~3 điểm); họ nhỏ và lành tính ARM có chạy thật
  dao động nhiều hơn (ít mẫu).

**Tiếp theo**: gửi Quang câu hỏi ở mục 14 → chạy trên dữ liệu của Quang (RT4–RT8, holdout thật).

## 1. Tóm tắt

- **Mục tiêu đo** (Tâm, 2026-10-21): chạy một mẫu mã độc, thu đặc trưng của dataset **trong lúc nó chạy**, và đo mô
  hình phát hiện ra **sau bao nhiêu giây**. Kết quả chính: thời gian tới khi phát hiện (TTD, giây) ở một mức báo
  động giả cố định trên các lần chạy lành tính, và đường "tỉ lệ mẫu đã bị bắt theo từng giây".
- **Không cần đa luồng.** Bộ phát lại đã đo (mục 10.5.8): 12 lần chạy nặng nhất cùng lúc ở nhịp thật tốn trung bình
  **~3% một nhân CPU**, giây đầu tiên (cả 12 cùng khởi động) **17–27%**; từ lúc dữ liệu tới tới lúc có điểm trung vị
  1–3 ms, p99 ≤ 11 ms. Phần tách gói pcap, giải mã sar và giải mã NDJSON chưa có trong bộ phát lại, ước lượng thêm
  6–13%: tổng ~0,1–0,2 nhân. Một vòng lặp sự kiện (event loop) đọc được cả 12 luồng dữ liệu (3 nguồn × 4 máy) và chạy mô
  hình. Chỉ phần giải thích SHAP (mất vài giây) cần một tiến trình phụ riêng. Đa luồng là một lựa chọn, không phải yêu
  cầu (mục 8.2).
- **Mỗi máy IoT chạy 1 mẫu một lúc, và được reset sau mỗi mẫu** (đĩa mới, boot mới, RAM trống) ở cả CIC lẫn sandbox
  của Quang. Mẫu trước không để lại gì trong máy cho mẫu sau. Cái có thể làm lệch số đo là **các máy khác chạy cùng lúc
  trên cùng máy chủ** (chung CPU) và chính forwarder (mục 4.2).
- **Forwarder** (đo trong máy IoT MIPS thật bằng image CIC, mục 7): dùng `tail` + `nc` có sẵn trong máy IoT, không cài
  gì thêm, dòng strace tới máy chủ sau **~0,65 s (p50), ~1,1 s (p99)**, chương trình **không chậm đi** (0%, trong
  nhiễu). Cho strace ghi thẳng vào ống thì nhanh hơn (~0,1 s) nhưng chương trình bị chậm **~55%**: không dùng. Máy chủ đọc thẳng ổ đĩa
  ảo thì **không thấy gì trong 60 s** (nhật ký ext4): không dùng. Các công cụ lớn (Wazuh, Splunk...) xem mục 7.3.
- **Pipeline offline phải đổi** (mục 12): mô hình hiện học từ cả lần chạy 2 phút, nên chấm khi mới chạy vài giây sẽ báo
  động giả gần như 100% (đã đo offline: FPR = 1,00 với strace và sar ở tầm ngắn). Cần **mô hình theo tầm** (học trên
  những gì biết được sau N syscall / T giây / N cửa sổ pcap), **ngưỡng chọn theo cả lần chạy** (một lần chạy lành tính
  báo động bất kỳ lúc nào là 1 báo động giả), và **một code tính đặc trưng dùng chung** cho train và chạy sống.
- **Lối tắt** (mục 11): Mirai/lành tính bị "phát hiện" ngay ở syscall thứ 2 vì dấu vân tay khởi động, và vẫn tách được
  khi bỏ 100 syscall đầu. Nên kết quả chính báo cáo trên **bài toán họ mã độc** (không có lành tính), còn Mirai/lành
  tính chỉ tin khi chạy trên dữ liệu của Quang (lành tính và Mirai chạy **cùng điều kiện**).
- **Làm ngay được, không cần Quang**: bộ **phát lại** (replay) các lần chạy trong dataset theo đúng nhịp thời gian, qua
  đúng pipeline sống, để đo TTD trên tập validation (mục 10.1). Đã làm: cho đúng từng báo động như E9 (cùng bảng π)
  trên cả 2.723 lần chạy validation (1.232 cho malfam, 2.670 cho mirai; 1.179 lần chạy Mirai có ở cả hai) (mục 10.5.8).
- **Kết quả E9 (mục 10.5; số dưới đây là validation, test ở cuối mục này).** Đoán họ mã độc: luật "nguồn nào trước" bắt đúng họ 83% lần chạy
  trong 10 s đầu (trung vị 2,5 s nếu syscall rải đều; 0,5 s nếu dồn đầu), báo sai họ 0,6%. Đó là giờ của dữ liệu, chưa
  cộng trễ forwarder; cộng trễ đã đo thì ~78% trong 10 s, trung vị ~3,1 s. Nhưng gần như đó là **nhận ra Mirai** (96%
  mẫu); trung bình đều 4 họ chỉ 29%, Generic không lần nào đúng. Mirai/lành tính: sar "bắt" 99,8% ở giây 1, là lối tắt
  (C5), không phải hành vi. Luật "nguồn nào trước": FPR gộp 0,94%, ARM 3,5%; trên các lần chạy lành tính ARM có chạy
  thật (28 lần) 21–46% tùy luật. Trên lần chạy mới, báo giả xoay quanh 1% (trung bình 0,7–1,0%), không chắc dưới 1%.
  **Test (mở 1 lần, mục 10.5.11)** cho cùng bức tranh (cùng giả định giờ U của strace, chưa cộng trễ forwarder): nguồn
  nào trước bắt đúng họ 84% trong 10 s (cộng trễ đã đo: ~78%), trung vị 2,5 s (0,56 s nếu dồn đầu), báo sai họ 0,8%;
  Mirai 87%, trung bình đều 4 họ 36%. Mirai/lành tính: báo giả gộp 0,64–1,07% tùy luật (pcap vượt 1% một chút), ARM
  2,1–3,3%, lành tính ARM có chạy thật (25 lần) 24–36% (strace, sar, nguồn nào trước, 2 trong 3; pcap 12%).

## 2. Mục tiêu đo và các từ dùng trong tài liệu

**Câu hỏi của T7:** một mẫu bắt đầu chạy lúc t = 0 trên máy IoT. Đặc trưng được thu và xử lý ngay khi có. Mô hình báo
động đúng lần đầu lúc nào? Và trên các lần chạy lành tính, nó có báo động nhầm không?

| Từ | Nghĩa trong tài liệu này |
|---|---|
| **Dòng** (row) | Một **vector đặc trưng** đưa vào mô hình. Offline: 1 dòng = 1 Hash (tổng hợp cả lần chạy). Sống: 1 dòng có thể là 1 cửa sổ 10 gói của 1 máy, 1 cửa sổ 20 syscall, 1 giây sar, hoặc trạng thái tổng hợp của 1 lần chạy tới thời điểm t |
| **Gom lô** (batching) | Đưa **nhiều dòng đã sẵn sàng cùng lúc** vào mô hình trong **một lần gọi**. Mỗi dòng vẫn có câu trả lời riêng. Không phải "đoán nhiều mã độc làm một": các dòng có thể đến từ 4 máy khác nhau, mỗi dòng được trả kết quả riêng cho đúng máy, đúng mẫu của nó. Số đo: 1 dòng gọi qua DataFrame tốn 1,2–1,5 ms; trong lô 128 dòng, mỗi dòng chỉ tốn 1–2,6 µs (mục 6.1) |
| **Lần chạy** (run) | Một mẫu (Hash) chạy một lần trên một máy IoT, từ lúc `strace ./exec` bắt đầu tới khi dừng ghi. Mỗi lần chạy có một mã `run_id` |
| **Tầm** (horizon) | Lượng dữ liệu đã biết của một lần chạy: N syscall đầu, T giây sar đầu, N cửa sổ pcap đầu. Mô hình theo tầm học đúng trên lượng dữ liệu đó |
| **TTD** | Thời gian tới khi phát hiện: lúc báo động đúng lần đầu − lúc mẫu bắt đầu chạy. Đo bằng giây; khi dữ liệu không có giờ thì đo bằng số syscall / số cửa sổ |
| **FPR theo lần chạy** | Tỉ lệ lần chạy lành tính có **ít nhất một** báo động trong cả lần chạy. Khác FPR theo cửa sổ: chấm 120 lần mỗi lần chạy thì FPR theo lần chạy lớn hơn nhiều |

## 3. "Thời gian thực" nghĩa là gì

| Nghĩa | Ý | Có áp dụng không |
|---|---|---|
| Hard real-time (hệ nhúng, RTOS) | Trễ hạn là hỏng | Không |
| Tốc độ đường truyền (DPDK, kernel bypass) | Bắt hàng triệu gói/giây | Không. GVHD đã loại; tải ở đây chỉ vài nghìn sự kiện/giây |
| **Soft real-time / streaming** | Xử lý từng phần dữ liệu **ngay khi nó tới**; trễ có giới hạn, đo được; không tụt lại khi tải cao | **Có.** Đây là nghĩa dùng cho T7 |

T7 cần 3 nhóm số: (1) **kịp tải** (sức xử lý > tải xấu nhất, còn dư), (2) **trễ của pipeline** p50/p95/p99 tách chờ
và xử lý, (3) **TTD và FPR theo lần chạy**. Nhóm (3) là kết quả chính; (1) và (2) chứng minh (3) không bị pipeline
làm chậm.

## 4. Sandbox của Quang: dữ liệu tới lúc nào, mỗi máy chạy bao nhiêu mẫu

**[đọc từ file]** `emu/sandbox/README.md`, `emu/sandbox/worker/service/analysis.py`, `emu/sandbox/worker/CHANGES.md`,
`emu/sandbox/setup/sandbox.conf.example` (nhánh `main`); `docs/research_notes/Phát hiện mã độc IoT bằng C/cic_sandbox_doi_chieu.md`.

### 4.1 Một lần chạy

```
giải nén image MỚI (image.zip) → boot QEMU → đặt mạng → tải mẫu về ./exec
t0      tshark -i tap0 -w network.pcap (phía Ubuntu)
t0+ε    sar -o sar.out 1 &            (trong máy IoT)
t0+ε    strace ... -o /strace.log ./exec &   ← mốc 0 của TTD
        ... ANALYSIS_DURATION (CIC lúc ghi dataset ~110–115 s; Quang hiện để 30 s, chưa hiệu chỉnh) ...
        dừng tshark, kill -9 strace, kill -9 sar, chờ 30 s, tắt QEMU (SIGINT): RAM mất hết
pha 2:  boot lại đúng ổ đĩa đó, curl gửi strace.log, sar.out lên worker, tắt QEMU
```

Tổng mỗi mẫu khoảng **3–3,5 phút** khi đã hiệu chỉnh (khoảng 2 phút ghi, 30 s chờ, ~30–60 s boot lại và gửi log).

### 4.2 Mỗi máy chạy bao nhiêu mẫu, có reset không

- **1 mẫu một lúc** trên mỗi máy IoT (file khoá của worker CIC; Quang giữ nguyên, mỗi chip 1 network namespace).
- **Reset sau mỗi mẫu**: mỗi mẫu giải nén image mới từ `image.zip` (`_run_analysis_locked`), boot mới, và QEMU bị tắt sau
  pha 1 nên RAM mất. Pha 2 dùng lại ổ đĩa đó chỉ để gửi log, rồi bỏ. Vậy **tiến trình, file, kết nối, tải CPU/RAM của
  mẫu trước không sang được mẫu sau**. Điều 1 và 9 trong mục 4 README sandbox bắt buộc điều này.
- **Tổng số mẫu**: dataset CIC có khoảng 4.300–5.600 mẫu mỗi chip. Quang dự định khoảng 1.000 mẫu Mirai cho cả 4 chip.
  Nếu chia theo tỉ lệ các hash Mirai tìm được trên mạng (`outputs/results/mb_lookup.csv`: ARM 1.434, MIPS 585, MIPSEL
  594, x86 683) thì khoảng 430 ARM, 180 MIPS, 180 MIPSEL, 210 x86 **[ước lượng]**. Với ~3,5 phút/mẫu, chip ARM là cổ
  chai: ~25 giờ máy nếu chạy liên tục.
- **Cái có thể làm lệch số đo dù đã reset**:
  - **Các máy khác chạy cùng lúc trên cùng máy chủ.** QEMU giả lập CPU bằng phần mềm, nên khi máy chủ bận thì máy IoT
    chạy chậm lại: ít syscall hơn trong 2 phút, khoảng cách gói (`IAT`) dài hơn, `Rate` thấp hơn. CIC thường chạy ~3
    máy cùng chip một lúc (tối đa 10). Quang để `MAX_PARALLEL` = 4.
  - **Forwarder và máy biên** chạy cùng máy chủ hoặc trong máy IoT (mục 7, 8.4).
  - Khác biệt giữa 2 đợt thu của CIC (mã độc 2025, lành tính 01/2026) đã ghi trong ghi chú đối chiếu sandbox.

### 4.3 Nếu KHÔNG reset thì sao

Nếu một máy chạy liên tục và nhận mẫu thứ hai mà không reset, mẫu trước có thể vẫn chạy (Mirai tự chạy nền; `kill -9
strace` không giết chương trình đang bị theo dõi). Khi đó:

| Nguồn | Dư âm hiện ra thế nào |
|---|---|
| sar | Đo **cả máy**: CPU, RAM, số tiến trình, socket đã cao ngay giây đầu của mẫu sau |
| strace | Chỉ theo dõi mẫu mới (`strace ./exec`), nên gần như sạch; nhưng mẫu mới chạy chậm hơn vì chia CPU |
| pcap | Bắt mọi gói trên `tap0`: gói của mẫu cũ trộn vào |

Đo bằng chương trình vô hại thay cho mã độc: `src/realtime/exp_carryover_qemu.py`, kết quả ở mục 7.4.
Mô hình train trên các lần chạy sạch, mỗi lần 1 mẫu, nên pipeline sống **phải giữ reset giữa các mẫu** và tách dữ
liệu theo `run_id` (mục 8.3).

### 4.4 Quyết định mới: cả 3 nguồn đều sống

Trong quy trình CIC, `strace.log` và `sar.out` nằm trong ổ đĩa máy IoT và chỉ ra ngoài ở pha 2. Tâm đã yêu cầu Quang
làm **forwarder** để gửi strace và sar ra **trong lúc** mẫu đang chạy (Wazuh / Splunk / công cụ có sẵn, hoặc tự viết).
pcap vẫn đọc được trực tiếp trên `tap0` ở phía Ubuntu mà không đụng gì trong máy IoT. Mục 7 đo và so sánh các cách
làm forwarder.

## 5. Tải dữ liệu

**[đo từ dataset]** (`bench_realtime.py --rates-only` → `bench.json`, sửa theo review của Quang 2026-10-21). Dataset
không có giờ cho strace/pcap, nên tốc độ của 1 lần chạy = số dòng / **thời lượng của chính lần chạy đó** (giờ sar đầu →
cuối + 1 s), tức là giả định chia đều trong lần chạy. Thời lượng là ~120 s ở mọi chip (trung vị 119–121 s). Số **dòng**
sar ít hơn (MIPS trung vị 95) vì sar hay hụt bản ghi (khoảng trống 32–33 s), nên không lấy số dòng sar làm thời lượng.

| Chip | strace: dòng/lần chạy trung vị · p99 · max | strace dòng/s: p50 · p99 · max | pcap: dòng/lần chạy trung vị · p99 · max | pcap dòng/s: p99 · max | Thời gian đầy 1 cửa sổ pcap (trung vị) |
|---|---|---|---|---|---|
| ARM | 18 · 72.216 · 106.660 | 0,1 · 605 · 889 | 27 · 572 · 41.171 | 5 · 75 | ~4,4 s |
| MIPS | 1.593 · 122.387 · 184.253 | 15 · 1.014 · 2.118 | 37 · 1.032 · 15.175 | 8 · 16 | ~3,2 s |
| MIPSEL | 1.603 · 119.836 · 178.125 | 14 · 997 · 1.381 | 53 · 1.359 · 15.430 | 9 · 39 | ~2,3 s |
| x86 | 1.152 · 121.466 · 175.532 | 10 · 990 · 1.463 | 35 · 623 · 2.192 | 5 · 13 | ~3,4 s |

Cột "dòng/s" chỉ tính các lần chạy có sar dài ≥ 60 s. 0,4–1% lần chạy có sar ngắn hơn (sar hỏng giữa chừng), thời lượng
thật của chúng không biết; nếu coi chúng chạy đủ 120 s thì pcap lớn nhất là ~340 dòng/s (ARM, ~3.400 gói/s). Cửa sổ
strace là 20 syscall, bước 1 (số dòng ≈ số syscall). Cửa sổ pcap là 10 gói. sar: 1 bản ghi/giây; file `sar.out` nhị
phân tăng khoảng **3,4 KB/giây** **[đo trong máy MIPS]**.

**Tải xấu nhất** (4 chip cùng chạy mẫu nặng nhất): ~**5.900 syscall/giây**, ~**1.400 gói/giây** (tới ~6.200 nếu tính cả
lần chạy có sar hỏng), 4 bản ghi sar/giây. Với 3 khe mỗi chip (12 máy) cùng chạy mẫu ở mức p99: ~**10.800
syscall/giây**. Trung vị: dưới 15 syscall/giây và dưới 1 dòng pcap/giây mỗi máy. Vì syscall thật thường dồn lúc khởi
động, tốc độ tức thời có thể cao hơn trung bình vài lần trong vài giây đầu; bộ phát lại đo được sức xử lý (RT1) để so.
**Thời gian chờ dữ liệu vẫn lớn hơn thời gian xử lý rất nhiều.**

## 6. Số đo các khối của pipeline

**[đo]** `src/realtime/bench_realtime.py` → `outputs/results/realtime/bench.json`. Máy trạm x86_64 4 nhân Xeon 2,8 GHz,
Python 3.13, LightGBM 4.7, **không phải thiết bị IoT**. Mô hình đo: LightGBM 50 cây, 31 lá, train trên cửa sổ MIPS
Mirai/Benign (pcap 39 đặc trưng, strace 127 đặc trưng), ~175 KB.

### 6.1 Cách gọi mô hình

| Cách gọi | pcap (µs/dòng) | strace (µs/dòng) | Ghi chú |
|---|---|---|---|
| `predict_proba(DataFrame 1 dòng)` (cách offline đang đo) | 1.156 | 1.459 | p50; chủ yếu là chi phí kiểm tra DataFrame |
| `booster.predict(numpy 1 dòng)` | 32 | 35 | Bỏ pandas: nhanh hơn ~35–40 lần |
| Lô 8 dòng | 4,6 | 6,3 | |
| Lô 32 dòng | 1,7 | 3,3 | |
| Lô 128 dòng | **1,0** | **2,6** | Gần chạm đáy |
| Lô 512 / 2048 dòng | 1,0 | 2,4–2,5 | Không nhanh thêm |
| Python thuần, duyệt cây (cho OpenWrt không có numpy) | 27 | 170 | Khớp LightGBM (sai khác 3e-15) |

Số "6,8 ms mỗi dự đoán" trong `benchmark/cost.csv` offline gần như toàn là chi phí DataFrame. Ở 5.900 dòng strace/giây,
cách gọi đó cần ~8 giây CPU mỗi giây dữ liệu (không kịp); gọi theo lô 128 chỉ cần ~14 ms.

### 6.2 Luồng hay tiến trình (khi cần chấm thật nhiều)

| Dòng/giây (lô 256) | 1 | 2 | 4 |
|---|---|---|---|
| Luồng, pcap | 620 nghìn | 898 nghìn | 1,26 triệu |
| Tiến trình, pcap | 346 nghìn | 579 nghìn | 659 nghìn |
| Luồng, strace | 350 nghìn | 617 nghìn | 999 nghìn |
| Tiến trình, strace | 274 nghìn | 394 nghìn | 418 nghìn |

LightGBM nhả GIL khi chấm nên luồng chạy song song thật. Nhưng tải thật chỉ vài nghìn dòng/giây, nhỏ hơn sức 1 luồng
hàng trăm lần, nên **ở bài này không cần** song song để kịp tải.

### 6.3 Đọc, tách, cửa sổ, hàng đợi

| Khối | Chi phí | Ở tải xấu nhất |
|---|---|---|
| Tách 1 dòng strace bằng regex (dòng giả lập theo định dạng `-f -tt -T -y -yy`) | 0,5 µs | ~3 ms/s |
| Cập nhật cửa sổ 20 syscall kiểu cộng/trừ | 0,6 µs | ~3 ms/s |
| Đọc 1 gói pcap bằng **dpkt** | 10 µs | ~63 ms/s |
| Đọc 1 gói pcap bằng **scapy** | 188 µs | ~1,2 s/s: không kịp, đừng dùng scapy |
| Giải mã `sar.out` bằng `sadf -j` (1 lần gọi, 15 bản ghi) | 3,7 ms | 4 lần/giây → ~15 ms/s |
| `queue.Queue` giữa 2 luồng | 1,7 µs/phần tử | |
| `multiprocessing.Queue` | 33 µs/phần tử; 1 µs/dòng nếu gửi lô 64 | |

Tổng ở tải xấu nhất, cả 3 nguồn: ~63 ms (pcap) + ~6 ms (strace) + ~15 ms (sar) + ~15 ms (chấm) ≈ **0,1 nhân CPU**
**[ước lượng từ số đo]**. Ubuntu VMware chậm hơn máy trạm và còn chia CPU với 4 QEMU: đo lại tại chỗ (RT1).

Bộ phát lại đo phần strace + cửa sổ + chấm + luật trên đường sống thật (mục 10.5.8): 12 lần chạy nặng nhất cùng lúc
(~13.500 dòng/giây) tốn trung bình 3,1–3,4% một nhân, giây khởi động 17–27%; sức xử lý ~51–70 nghìn dòng có tính đặc
trưng mỗi giây CPU. Phần lớn chi phí 63 ms của pcap ở trên là đọc gói bằng dpkt, chưa có trong bộ phát lại (O7).

### 6.4 Thiết bị biên OpenWrt (hướng demo cũ)

Máy ảo OpenWrt ARM có 1 vCPU và Python 3.6 chỉ thư viện chuẩn. Mô hình pcap bằng Python thuần kịp tải (~1/3 CPU ở mẫu
ARM nặng nhất); mô hình strace thì không kịp ở ~1.500 cửa sổ/giây **[ước lượng]**. Hướng chính bây giờ là máy biên
trong Ubuntu (đủ thư viện, nhiều nhân).

## 7. Forwarder: đo trong máy IoT thật và so sánh công cụ

### 7.1 Máy IoT có gì **[đo, đọc từ image CIC]**

| | ARM | MIPS / MIPSEL / x86 |
|---|---|---|
| Hệ điều hành | OpenWrt 18.06.1 (armvirt/32) | OpenWrt SNAPSHOT r30207 (kernel 6.6 trên MIPS, 6.12 trên x86) |
| CPU, RAM | 1 vCPU, 128 MB | 1 vCPU; MIPS 128 MB (~89 MB trống sau boot), MIPSEL/x86 512 MB |
| Có sẵn | busybox (`tail -F`, `nc`, `mkfifo`, `logger`), `curl`, `strace`, `sar`/`sadf` (sysstat 11.6.0), lua | busybox 1.37 (`tail -F`, `nc`), `curl`, `strace` 6.14, `sar`/`sadf` (sysstat 12.7.5) |
| Không có | Python, Go, Java, Node | như ARM |
| Ổ đĩa | ext4 thô trên máy chủ | ext4 thô, có journal |

Hệ quả: **mọi forwarder chạy trong máy IoT** phải hoặc dùng `busybox` có sẵn, hoặc **cài thêm vào image** (trái điều 1
mục 4 README sandbox). Không có Python trong máy IoT. `tail -f` của busybox mặc định **đọc lại mỗi 1 giây** (tuỳ chọn
`-s` chỉ nhận số nguyên).

### 7.2 Đo chi phí trong máy MIPS thật **[đo]**

`src/realtime/exp_forwarder_qemu.py` → `outputs/results/realtime/forwarder_qemu.json` (gộp mọi lần chạy). QEMU `-M malta` đúng lệnh CIC,
image MIPS của CIC (giải nén mới mỗi lần), đúng lệnh `strace -f -tt -T -y -yy -s 2048` và `sar -o sar.out 1`. Mạng là
user-mode của QEMU (máy IoT gọi `10.0.2.2` = máy chủ), **không phải** `tap0`/`br0` của sandbox: chỉ dùng để đo chi phí
bên trong máy IoT. 60 s mỗi lần, 2 tải: **nặng** (`dd bs=1`, ~1.000 syscall/s) và **nhẹ** (vòng lặp `cat` + `sleep 1`,
~75 syscall/s). Độ trễ = giờ máy chủ nhận dòng − giờ `-tt` của dòng. Giờ máy IoT đặt theo máy chủ lúc boot bằng
`date -s` (chỉ tới giây, qua console nối tiếp); đo lại sau khi đặt (`--clock-check`, 3 lần boot × 7 lần đo,
`forwarder_clock_check.json`): giờ máy IoT **chậm hơn máy chủ 0,06–0,16 s** (sai số đo ±0,1 s). Vậy độ trễ thật
**thấp hơn số trong bảng khoảng 0,1 s**; từ nay mỗi lần chạy tự đo và ghi thêm bản đã trừ lệch.

Mỗi ô là 2–3 lần chạy (`outputs/results/realtime/forwarder_qemu_runs.jsonl` + `forwarder_qemu_partial.jsonl`).
Lượt 2 trở đi (đánh dấu *) chạy lúc máy chủ đang bận việc khác (2 nhân), nên tải nhẹ chậm hơn ~6% ở **mọi** cách; so
cách nào thì so trong cùng lượt.

| Cách | Trong máy IoT thêm gì | Tải nặng: syscall/s | Tải nhẹ: syscall/s | Trễ tới máy chủ p50 / p99 | Đủ dòng |
|---|---|---|---|---|---|
| Gốc (quy trình CIC) | Không | 1.004; 952 (TB 978) | 74,8; 74,5; 70,1* | — | — |
| **`tail -F` + `nc` (qua mạng)** | 4 tiến trình busybox | 977; 981 (**0%**) | 74,5; 74,4; 71,7* (**0%**) | **0,62–0,72 s / 1,1–1,4 s** | 100% |
| `tail -F` vào **cổng nối tiếp phụ** (QEMU `-serial tcp:…`) | 2 tiến trình busybox, 2 cổng nối tiếp | 468* (**−52%**) | 70,3*; 64,6* (0 đến −8%) | 0,64–0,91 s / 1,2–1,3 s | 100% |
| strace ghi thẳng vào ống `-o '\|tee … \| nc …'` | Đổi lệnh strace + 2 tiến trình | 445; 444 (**−55%**) | 66,7; 66,2 (**−11%**) | 0,10–0,17 s / 0,12–1,2 s | 100% |
| Máy chủ đọc ổ đĩa ảo (`debugfs`, mỗi 2 s) | Không | như gốc | như gốc | **không thấy dòng nào trong 60 s** | 0% |
| Như trên + hạ thời gian ghi đĩa xuống 1 s (`dirty1s`, cách Quang thử trên ARM) | 1 lệnh `echo` vào `/proc/sys/vm` | — | 70,1*; 70,3* (0%) | **vẫn không thấy dòng nào trong 60 s** | 0% |

Đọc ổ đĩa ảo không được trên image MIPS kể cả khi hạ thời gian ghi đĩa: ổ là ext4 **có journal**, file mới và kích thước
của nó nằm trong journal, `debugfs` chỉ đọc phần chính của ổ đĩa nên không thấy. Quang đo trên ARM thấy log sau 26 s
(trung vị), và 1,3 s khi hạ thời gian ghi đĩa (nhánh `feature/realtime`); khác nhau có thể do image ARM khác (OpenWrt
18.06). Tức là cách này **phụ thuộc chip**, và khi chạy được thì vẫn đổi đặc trưng đĩa (xem dưới): không dùng.

**Forwarder có làm lệch đặc trưng sar không** (`src/realtime/exp_forwarder_shift.py` →
`outputs/results/realtime/forwarder_sar_shift_light.{csv,json}`). Lấy `sar.out` của từng lần chạy tải nhẹ, giải mã bằng
`sadf` 12.7.5, tính trung bình mỗi cột trong lần chạy, rồi chia độ lệch so với gốc cho độ lệch chuẩn giữa các Hash lành
tính MIPS của dataset (gọi là "mức lệch"; 1 = lệch bằng khác biệt thường gặp giữa 2 chương trình lành tính). Hàng "gốc"
là độ lệch giữa 2 lần chạy gốc (nhiễu tự nhiên).

| Cách | Số cột lệch > 0,2 (> 0,5) | Cột mạng lệch > 0,2, mức lệch lớn nhất | Lệch rõ nhất |
|---|---|---|---|
| Gốc so với gốc (nhiễu) | 22 (15) | 3, tối đa 4,5 | `ldavg`, `runq-sz`, `kstack` (tải hệ thống dao động) |
| **`tail -F` + `nc`** | 68 (43) | **32, tối đa 87** | Gói TCP gửi/nhận 0 → 14/s, `txkB` 0,08 → 13,6 kB/s; thêm `kernel.file-nr` +30, `memory.pgtbl`/`slab` tăng (4 tiến trình thêm) |
| Cổng nối tiếp phụ | 31 (14) | 4, tối đa 2,5 (như nhiễu) | Ngắt (`interrupts[0]` 53 → 364/s), CPU hệ thống 14% → 24% |
| Ghi thẳng vào ống | 57 (42) | 31, tối đa 520 | Như `tail -F` + `nc` nhưng gửi từng dòng nên nhiều gói hơn |
| `dirty1s` | 39 (17) | 8, tối đa 4,9 | Đĩa: `io-writes.wtps` lệch 27, `disk[0].tps`, `areq-sz` lệch 2,6–2,9 |

sar: gửi nguyên **byte** của `sar.out` (`tail -F -c +1 sar.out | nc`) nhận được **giống hệt từng byte** file trong máy
IoT. Qua cổng nối tiếp cũng giống hệt, sau khi bỏ 45 byte lời chào console mà OpenWrt in ra cổng đó và đổi ngược `\r\n`
→ `\n` (busybox không có `stty` để đặt chế độ raw). Máy chủ giải mã được bằng `sadf -j` **cùng phiên bản** (12.7.5 cho
MIPS big-endian: ra đủ 15 nhóm như dataset: cpu-load, interrupts, network, serial, disk, filesystems, memory, paging, io,
queue, kernel, hugepages, power-management, swap-pages, process-and-context-switch). `sadf` 12.6.1 của Ubuntu 24.04 đọc
**không ra bản ghi nào**. File đang ghi dở: `sadf` đọc được các bản ghi đủ, báo cuối file thiếu, không lỗi.

**Kết luận đo.** Không có cách nào vừa nhanh, vừa rẻ, vừa không để lại dấu:
- `tail -F` + `nc`: nhanh (~0,65 s), **không làm chậm** chương trình, nhưng **lưu lượng của chính forwarder hiện trong ~30
  cột mạng của sar** (và trong pcap nếu không lọc). Mô hình đọc các cột này, nên đây là lệch lớn nhất.
- Cổng nối tiếp: mạng sạch, nhưng mỗi byte gửi ra tốn CPU của máy IoT 1 vCPU: CPU hệ thống +10 điểm, ngắt tăng, và
  chương trình nhiều syscall **chạy chậm một nửa**.
- Ghi thẳng vào ống: chậm một nửa. Đọc ổ đĩa ảo: không thấy gì trên MIPS.
Cách xử lý đề xuất ở 7.5.

### 7.3 So sánh các công cụ forwarder **[nghiên cứu + kiểm chứng chéo]**

Mỗi công cụ có 1 bản nghiên cứu (tài liệu chính thức, mã nguồn, gói OpenWrt, vài phép đo nhỏ) và 1 bản kiểm chứng độc lập
cố tìm chỗ sai. Kết quả đầy đủ, kèm nguồn: `outputs/results/realtime/forwarder_tools.json`. 4 máy IoT là OpenWrt (musl),
1 vCPU giả lập (TCG), RAM 128 MB (ARM, MIPS) hoặc 512 MB (MIPSEL, x86), ổ đĩa còn ~80–86 MB trống.

| Công cụ | Có bản chạy được trong 4 máy IoT không | Cài thêm vào máy IoT | Chi phí trong máy IoT | Trễ | Kết luận |
|---|---|---|---|---|---|
| Wazuh agent | Không. Chưa bao giờ có bản MIPS; bản i386/armhf 4.14 cần glibc; bản musl (Alpine) dừng ở 4.8.2; 5.0 bỏ Linux 32-bit | Có, phải tự build C/C++ cho 4 chip | ~35 MB RAM (số của hãng); mỗi sự kiện 1 gói TCP mã hoá qua `tap0` | 1–2 s (đọc file theo chu kỳ 2 s); mặc định tối đa 500 sự kiện/s, mẫu nặng **mất dòng**; mặc định có thể **bỏ ~64 s đầu** của file mới | Không dùng |
| Splunk Universal Forwarder | Không. Chưa bao giờ có bản MIPS; ARM 32-bit bỏ từ 8.2; không có x86 32-bit; cần glibc; tối thiểu 512 MB RAM, 5 GB đĩa | Không cài được | (không áp dụng) | Bản Free không có xác thực (ai cũng là admin, cả cổng REST), là chỗ hở nếu mã độc với tới | Không dùng trên đường sống |
| Fluent Bit | Gói OpenWrt chỉ có từ 2024 (24.10: 3.1.3; mới nhất 5.0.8). Không có cho 18.06 (máy ARM). Gói cùng thời với image (GCC 14) gần như chắc **bị lỗi crash** với musl, sửa xong mới vào 7–8/2026 | Có, ~8 MiB + 7–9 thư viện (OpenSSL, libstdc++, libyaml…) | Hơn busybox; chưa ai đo trên TCG | ~0,1 s (dùng inotify), cần chỉnh nhiều tham số để không âm thầm mất dữ liệu | Không dùng |
| Vector | Bản chính thức chỉ có cho ARM; MIPS, MIPSEL, x86 32-bit phải tự build Rust (MIPS là Tier 3) | Có, file ~135 MB | Đo thử bằng qemu-arm: ~35–65% vCPU ở tải xấu nhất; 33–117 MB RAM; hãng khuyên tối thiểu 2 vCPU | vài ms | Không dùng |
| Filebeat | Không có bản chính thức cho máy nào. 9.5.5 build được cho 386, armv7 (~97–99 MB); MIPS cần vá 1 dòng | Có, ~97–99 MB (không vừa ổ của 3/4 image) | ~13 lần CPU so với chạy thật ở 1.500 dòng/s (qemu-arm) | 1,6–12 s mặc định, chỉnh còn ~0,1 s | Không dùng |
| **busybox `tail -F` + `nc`** (có sẵn trong image) | **Có**, cả 4 image | **Không** | **Đo ở 7.2**: không làm chậm chương trình; lưu lượng hiện trong ~30 cột mạng của sar | p50 0,62–0,72 s (thật ~0,5–0,6 s sau khi trừ lệch giờ), p99 1,1–1,4 s; sàn ~1 s vì `tail` của busybox chỉ ngủ theo giây nguyên | **Dùng** |

Điểm chung của mọi công cụ "có sẵn ngoài kia":
- Đều phải **chạy trong máy IoT** (đọc ổ đĩa ảo từ máy chủ không thấy gì trên MIPS, mục 7.2), tức là **cài thêm vào image
  và thêm lệnh** (trái điều 1, 5, 6 của README sandbox), và tốn CPU/RAM trên 1 vCPU giả lập.
- Đều **gửi qua cùng card mạng** `eth0 → tap0`, nên **không** tránh được lệch cột mạng của sar; còn gửi nhiều byte hơn
  mỗi dòng (Vector ~543 B, Filebeat ~967 B, so với ~300 B dòng thô) nên làm lệch nhiều hơn.
- Ưu điểm duy nhất là **trễ thấp hơn** (Fluent Bit, Vector: dưới 0,1 s so với ~0,6 s). So với thời gian phát hiện tính
  bằng giây (mục 10) thì không đáng đổi lấy hiệu ứng người quan sát.
- Phía máy chủ, Wazuh manager (≥ 2 GB, 2 nhân; cả bộ 8 GB) hay Splunk Enterprise (tham chiếu 12 nhân, 12 GB) chạy chung máy
  với 4 QEMU sẽ tranh CPU (mục 7.4: máy chủ bận làm chậm máy IoT ~6%). Chúng không thêm gì mà một bộ nhận Python ~50 dòng
  không làm được. Nếu cần dashboard Splunk cho báo cáo: chạy ở máy khác, trên file pha 2.

Những điều bản kiểm chứng phát hiện thêm (ảnh hưởng thiết kế, không riêng công cụ nào):
- **Mỗi máy IoT chỉ với tới IP worker của chính nó** (mỗi worker là 1 container riêng có `tap0` riêng, luật iptables chỉ
  cho tới IP đó). Vậy **bộ nhận phải chạy trong từng worker** (4 bản, hoặc 4 relay), không thể 1 bộ nhận chung trên máy
  chủ mà không nới luật cô lập (trái điều 4). Đây là suy ra từ `run.sh` của CIC, chưa thử trên sandbox của Quang.
- **Dữ liệu sống không đáng tin**: mã độc chạy trong máy IoT với tới được IP worker, nên có thể gửi dòng giả, gửi ồ ạt cho
  bộ nhận nghẽn, hoặc giết tiến trình `tail`/`nc`. Bộ nhận chỉ mở đúng 1 cổng, không mở cổng quản trị ra phía máy IoT, giới
  hạn kích thước dòng, và **file pha 2 vẫn là dữ liệu gốc** để kiểm.
- **sar gửi dạng byte thô** (`tail -F -c +1 sar.out | nc`), giải mã trên máy chủ bằng `sadf` **đúng phiên bản** của máy IoT:
  12.7.5 cho MIPS/MIPSEL/x86, 11.6.0 cho ARM (OpenWrt 18.06). `sadf` 12.6.1 của Ubuntu 24.04 không đọc được file MIPS (đã thử).
  Không chạy `sadf` trong máy IoT mỗi giây (thêm 1 tiến trình mỗi giây, hiện trong cột tiến trình/CPU của sar).
- **strace ghi từng dòng ngay** (`fflush` sau mỗi dòng, cả bản 4.22 lẫn bản mới), nên `tail` thấy dòng ngay. Nhưng CIC
  dùng `-T` (thời gian của syscall): dòng chỉ được ghi **khi syscall trả về**, nên syscall chặn lâu (`connect`, `recv`,
  `nanosleep`, rất hay gặp ở Mirai) tới muộn **dù forwarder nào**. Với `-f`, dòng bị tách thành `<unfinished ...>` và
  `<... resumed>`; bộ tách của ta tính syscall ở dòng bắt đầu, bỏ dòng `resumed` (giả định, cần Quang xác nhận cách CIC
  tách, mục 14).
- **Cổng nối tiếp có sẵn** (console mà CIC gõ lệnh) không thêm thiết bị, nhưng sar của MIPS, MIPSEL, x86 có cột
  `serial[N].rcvin/xmtin` nên gửi qua đó cũng làm lệch đặc trưng ở 3/4 chip; cổng phụ `ttyS1/ttyS2` thì phải thêm tùy
  chọn `-serial` vào lệnh QEMU (trái điều 2) và đã đo chậm 52% (7.2).
- Repo CIC đặt mặc định `ANALYSIS_DURATION=30` s trong khi dataset ghi ~110–120 s; trễ và lượng dữ liệu mỗi mẫu phụ thuộc
  số này (mục 14).

### 7.4 Dư âm khi không reset **[đo]**

`src/realtime/exp_carryover_qemu.py` → `outputs/results/realtime/carryover_qemu.json`. Máy MIPS thật (image CIC), 60 s
mỗi lần ghi, chỉ dùng chương trình vô hại. "Mẫu" A = vòng lặp bận CPU + 20 MB trong `/tmp` + 1 kết nối TCP mở. Kết thúc
ghi A đúng như CIC (kill -9 strace và sar, A vẫn chạy tiếp), rồi **không boot lại** mà ghi ngay "mẫu" B (vòng lặp
`cat` + `sleep 1`). So với B ghi trên máy vừa boot:

| Đặc trưng của B | Máy mới boot | Ngay sau A, không reset | Thay đổi |
|---|---|---|---|
| CPU người dùng (sar `%user` trung bình) | 13,2% | 95,6% | A còn chạy nền chiếm CPU |
| CPU rảnh (`%idle`) | 72,7% | 0% | |
| Bộ nhớ trống (`kbmemfree`) | 86,8 MB | 66,3 MB | −20 MB (file của A trong `/tmp`) |
| Bộ nhớ cache (`kbcached`) | 12,0 MB | 32,9 MB | +21 MB |
| Tải trung bình 1 phút (`ldavg-1`) | 0,77 | 1,37 | |
| Số socket TCP (`tcpsck`) | 3 | 4 | kết nối của A còn mở |
| syscall/s của B | 73,0 | 64,4 | −12% |
| Thời gian trung vị 1 syscall (`-T`) | 0,212 ms | 0,213 ms | không đổi |

Vậy nếu **không** reset, sar của mẫu sau bị lệch rất mạnh (CPU, bộ nhớ, socket) và strace chậm đi; Tâm lo đúng. Nhưng CIC
và sandbox của Quang **đều reset** (đĩa mới, boot mới) cho mỗi mẫu (mục 4.2), nên trong dataset và trong dữ liệu của
Quang không có dư âm này. Điều cần giữ: **không bỏ bước reset** khi làm forwarder hay khi chạy nhanh hơn.

Thêm một ảnh hưởng đo được: lượt 2 của phép đo forwarder chạy cùng lúc với một việc nặng khác trên máy chủ (2 nhân bận),
và tải nhẹ trong máy IoT chạy chậm hơn ~6% (70 so với 74,5 syscall/s ở lượt 1). Tức là **máy chủ bận cũng làm lệch số đo**
trong máy IoT, giống chuyện nhiều máy IoT chạy song song (mục 4.2).

### 7.5 Khuyến nghị forwarder

1. **Trong máy IoT: `tail -F /strace.log | nc <IP worker> <cổng>` và `tail -F -c +1 sar.out | nc <IP worker> <cổng>`**,
   chạy ngay trước lệnh `sar` và `strace` của CIC. Không cài gì, không đổi lệnh strace/sar, máy IoT chỉ nói chuyện với
   IP worker (luật cô lập hiện có đã cho phép, cần mở thêm cổng ngoài 8011).
2. **Phía Ubuntu: một relay nhỏ bằng Python** (trong netns của chip, cạnh `server.py`; mỗi worker 1 bản, mục 7.3) nhận 2
   kết nối đó, gắn thêm chip, Hash, `run_id`, số thứ tự, giờ nhận, rồi gửi sang máy biên theo định dạng ở mục 9. Đây là
   code Python, đúng yêu cầu GVHD. Coi dữ liệu nhận là **không đáng tin** (mã độc có thể gửi dòng giả): chỉ mở 1 cổng,
   giới hạn độ dài dòng, đối chiếu với file pha 2. sar giải mã bằng `sadf` đúng phiên bản của chip (12.7.5; ARM 11.6.0).
3. **Giữ nguyên pha 2 của CIC** (curl gửi log): dùng để **kiểm** forwarder không mất dòng nào (so số dòng, SHA-256) và
   làm **dự phòng** khi forwarder lỗi. File pha 2 cũng là bản giống dataset nhất, dùng cho train.
4. **Xử lý dấu vết của forwarder** (đo ở 7.2), vì mô hình đọc đúng những cột bị lệch:
   - **pcap**: lọc gói tới/từ cổng forwarder trước khi tính đặc trưng (chính xác, vì biết cổng).
   - **Đếm mạng của sar** (~30 cột: gói/byte của card mạng, IP, TCP, softnet, ngắt của card mạng): sar chỉ đếm tổng, không
     lọc theo cổng được. Hai cách: (a) **mô hình sar sống bỏ các cột mạng và ngắt** (đổi lại mất bao nhiêu độ chính xác
     thì đo trên validation, biến thể `nonet` của `exp_stream.py`); (b) **trừ lưu lượng forwarder**: máy biên đọc `tap0`
     nên đếm được chính xác số gói và byte của cổng forwarder trong từng giây, trừ khỏi các cột gói/byte tương ứng của
     sar (đúng cho gói/byte, chỉ gần đúng cho ngắt). Nên làm (a) trước vì chắc chắn, thử (b) bằng RT4.
   - **4 tiến trình thêm** (`kernel.file-nr` +30, `plist-sz` +2–4, `memory.pgtbl`/`slab` tăng): gần như hằng số, đo trên
     một tập lành tính có/không có forwarder (RT4) rồi trừ, hoặc ghi rõ là lệch đã biết.
   - Ghi thay đổi này vào `worker/CHANGES.md` và báo cáo.
5. **Không dùng cổng nối tiếp phụ** làm cách chính: mạng sạch thật, nhưng chương trình nhiều syscall chậm một nửa (−52%) và
   CPU hệ thống +10 điểm. Mirai quét mạng rất nhiều syscall, nên đây là lệch lớn hơn. Chỉ đáng thử nếu Quang muốn pcap/sar
   mạng hoàn toàn sạch cho mẫu nhẹ.

## 8. Kiến trúc đề xuất (bản 2: cả 3 nguồn sống)

### 8.1 Sơ đồ

```
Máy IoT (QEMU, 1 vCPU)                       Ubuntu (máy chủ của 4 QEMU)
  strace ... -o /strace.log ./exec             netns <chip>
  sar -o sar.out 1                               relay Python (của Quang): nhận 2 luồng nc,
  tail -F /strace.log | nc ── TCP ─────────────▶ gắn chip/Hash/run_id/seq/giờ ─┐
  tail -F -c +1 sar.out | nc ── TCP ──────────▶                                │ NDJSON qua TCP/Unix socket
                                                 tap0 ── gói tin ───────────┐   │
                                                                            ▼   ▼
                                          MÁY BIÊN (1 tiến trình Python, nice, 1 vòng lặp sự kiện)
                                            [Nguồn]  12 luồng: strace × 4, sar × 4 (từ relay), pcap × 4 (AF_PACKET trên tap0)
                                                     + sự kiện run_start / run_end / heartbeat
                                            [Tách]   dòng strace → tên syscall; byte sar → sadf -j (đúng phiên bản); gói → dpkt
                                            [Trạng thái theo run_id]  cửa sổ 20 syscall, cửa sổ 10 gói, bản ghi sar từng giây,
                                                     và tổng hợp tiền tố (mean/std/max cộng dồn) của cả lần chạy tới lúc này
                                            [Chấm]   mỗi lần có tầm mới (N syscall / T giây / N cửa sổ): mô hình theo tầm của
                                                     nguồn đó; gom lô nếu nhiều dòng sẵn sàng cùng lúc
                                            [Hợp nhất]  kết hợp xác suất của 3 nguồn (hợp nhất muộn) → điểm của lần chạy
                                            [Quyết định]  ngưỡng chọn theo cả lần chạy; log → cảnh báo → chặn (in luật) → cô lập
                                            [Ghi]    JSONL mọi mốc thời gian → tính TTD, trễ, FPR
                                            [Giải thích]  hàng đợi → TIẾN TRÌNH PHỤ (nice): SHAP cho mỗi cảnh báo
  Pha 2 (giữ nguyên CIC): strace.log, sar.out → so với dữ liệu đã nhận sống (mất dòng?) → kết luận cuối bằng mô hình đầy đủ
```

### 8.2 Có cần đa luồng không

**Không.** Lý do:

- Tải tổng ~0,1 nhân (mục 6.3). Một vòng lặp đủ sức. Đã đo bằng bộ phát lại (mục 10.5.8): tải nặng nhất trung bình
  ~3% một nhân, giây khởi động 17–27%; tồn đọng lớn nhất ~800 sự kiện, p99 điểm có sau ≤ 11 ms.
- Mọi nguồn đều là **socket** (TCP từ relay, AF_PACKET trên `tap0`), nên một vòng lặp `selectors`/`asyncio` chờ được cả
  12 luồng cùng lúc mà không cái nào chặn cái nào.
- Lần chấm lâu nhất (lô 128 dòng strace) ~0,3 ms; `sadf` ~4 ms. Trong lúc đó dữ liệu mới nằm chờ trong bộ đệm socket của
  hệ điều hành (ở 1.500 dòng/giây, 4 ms chỉ là ~6 dòng). Không mất gì, không cần luồng riêng.
- Chỉ **SHAP** (vài giây mỗi cảnh báo) là phải tách ra một tiến trình phụ, để cảnh báo không phải chờ giải thích.
- Ít tiến trình thì ít lấy CPU của QEMU (hiệu ứng người quan sát, mục 8.4).

Đa luồng hay đa tiến trình vẫn là một **phương án để so sánh** trong báo cáo (RT3): cùng một lần phát lại, đo vòng lặp
đơn, nhiều luồng, mỗi chip một tiến trình. Nếu đo tại chỗ thấy không kịp thì mới tách. Thiết kế theo tầng nên đổi được
mà không viết lại tầng nào.

### 8.3 Tách theo lần chạy (`run_id`)

- Mỗi bản ghi mang `run_id`. Relay phát `run_start` (chip, Hash, giờ bắt đầu) và `run_end`. Máy biên tạo **trạng thái
  mới** (cửa sổ, tổng tiền tố, bộ đếm k-trong-m) khi có `run_start`, đóng khi `run_end`.
- Dữ liệu không có `run_id` hợp lệ thì bỏ và đếm. Không bao giờ ghép dữ liệu của hai lần chạy.
- Giữ reset giữa các mẫu (mục 4.3). Nếu sau này muốn máy chạy liên tục không reset, phải có dữ liệu train kiểu đó: ngoài
  phạm vi hiện tại.

### 8.4 Hiệu ứng người quan sát

Có ở **hai chỗ**:

1. **Trong máy IoT**: forwarder dùng chung 1 vCPU giả lập và card mạng. Đã đo: `tail -F` + `nc` không làm chương trình
   chậm đi (0%, trong nhiễu, mục 7.2) nhưng lưu lượng của nó hiện trong cột mạng của sar; ghi thẳng vào ống làm chậm ~55%.
2. **Trên máy chủ**: máy biên, relay, tshark chạy chung CPU với 4 QEMU. Giữ máy biên nhẹ (`nice`, có thể `taskset` 1
   nhân riêng), không chạy Wazuh/Splunk server trên cùng máy.

Đo bằng RT4 (mục 10): cùng các mẫu lành tính, chạy có và không có forwarder + máy biên, so phân bố đặc trưng (PSI/KS).

### 8.5 Những thứ không khuyên dùng

| | Vì sao không |
|---|---|
| DPDK, kernel bypass | GVHD đã loại; tải nhỏ |
| Kafka, Flink, Spark Streaming | Cho hàng triệu sự kiện/giây trên nhiều máy; ở đây 1 máy, vài nghìn sự kiện/giây |
| Wazuh / Splunk server chạy chung máy với QEMU | Nặng (vài GB RAM), lấy CPU của QEMU; thêm một tầng trễ giữa dữ liệu và mô hình |
| strace ghi thẳng vào ống | Làm chương trình chậm ~55% (đã đo) |
| scapy / pyshark trên đường sống | Chậm hơn dpkt 18 lần |
| Viết lại bằng C | GVHD yêu cầu chỉ Python |

## 9. Forwarder nên gửi gì (giao diện với Quang)

Đề xuất **NDJSON** (mỗi dòng 1 JSON, UTF-8) qua TCP (hoặc Unix socket) từ relay tới máy biên. Forwarder **không tách,
không tính gì**: gửi nguyên văn, việc tách là của nhóm Tâm.

```json
{"v":1,"type":"run_start","chip":"mips","run_id":"mips-000123","sha256":"<hash>","t_host":1792578001.512,"t_guest_offset_s":0.08,"cfg":{"analysis_duration":112}}
{"v":1,"type":"strace","chip":"mips","run_id":"mips-000123","seq":1,"t_host":1792578001.630,"line":"1203 10:30:01.512345 execve(\"./exec\", ...) = 0 <0.000412>"}
{"v":1,"type":"sar","chip":"mips","run_id":"mips-000123","seq":7,"t_host":1792578002.101,"offset":20480,"b64":"<byte nguyên của sar.out>"}
{"v":1,"type":"heartbeat","chip":"mips","run_id":"mips-000123","t_host":1792578003.000,"strace_lines":812,"sar_bytes":24576,"dropped":0}
{"v":1,"type":"run_end","chip":"mips","run_id":"mips-000123","t_host":1792578114.020,"reason":"timeout","strace_lines":98123,"sar_bytes":409600}
```

| Trường | Vì sao cần |
|---|---|
| `run_id`, `chip`, `sha256` | Tách theo lần chạy (8.3); nối với nhãn |
| `seq` (tăng dần theo từng nguồn) | Biết có mất dòng không |
| `t_host` (giờ Ubuntu lúc relay nhận) | Tính trễ và TTD bằng một đồng hồ chung |
| `t_guest_offset_s` | Lệch giữa giờ máy IoT (`strace -tt`, giờ sar) và giờ Ubuntu, đo lúc boot. Máy IoT không có NTP (mạng cô lập) |
| `line` nguyên văn | Giữ đúng định dạng `-f -tt -T -y -yy` để tách giống dataset |
| `offset` + `b64` cho sar | sar là file nhị phân; gửi nguyên byte, máy biên giải mã bằng `sadf` đúng phiên bản (ARM 11.6.x, còn lại 12.7.5) |
| `heartbeat` mỗi 1 s | Phát hiện forwarder bị treo; đếm để so với pha 2 |
| `run_end` có tổng số dòng/byte | So với file pha 2 để kiểm mất mát |

pcap: máy biên tự đọc `tap0` (AF_PACKET) trong netns, không cần forwarder. Bỏ qua gói của forwarder theo cổng.

Yêu cầu chất lượng: relay không gom quá 200 ms; hàng đợi có giới hạn, bỏ thì phải đếm (`dropped`); nếu máy biên chưa
kết nối thì relay vẫn chạy, mẫu vẫn được ghi như CIC.

## 10. Kế hoạch đo

### 10.1 Làm ngay: phát lại dataset theo đúng nhịp (không cần Quang)

Lấy các lần chạy có sẵn trong dataset, **phát lại** qua đúng pipeline sống như thể đang chạy thật:

- **Nhịp thời gian**: sar có giờ thật (1 dòng/giây) → dùng đúng giờ đó. pcap có **đồng hồ riêng** trong dataset: mỗi
  dòng là 1 cửa sổ `Number` gói với `IAT` là khoảng cách trung bình giữa 2 gói, nên tổng cộng dồn `Number × IAT` cho giờ
  tới của từng dòng (tổng cả bản ghi / thời lượng sar có trung vị 0,992; cắt ở thời lượng sar). Đồng hồ này đếm từ gói
  đầu tiên bắt được, nên là **cận dưới** của giờ thật. strace **không có giờ** trong dataset → hai giả định: U (chia đều
  trên thời lượng sar của lần chạy) và F50 (một nửa số dòng trong 10 s đầu). Hai giả định này **không chặn hai phía**
  của giờ thật, nên TTD của strace báo cáo **chính bằng số syscall** và chỉ phụ bằng giây (ghi rõ giả định). Khi chạy
  sống thì strace có giờ thật (`-tt`), không cần giả định. Lưu ý: U, F50 và đồng hồ pcap đều bị cắt ở thời lượng sar D.
  ~13% lần chạy validation có đồng hồ pcap vượt D (2,5% vượt hơn 5%, thường vì sar dừng sớm), nên giờ của strace và
  pcap ở các lần chạy đó bị nén lại (lạc quan). Thử dùng max(D, độ dài pcap): kết quả chính đổi ≤ 0,2 điểm %.
- **Tập dữ liệu**: phát triển và chọn ngưỡng trên **validation** của split chính. **Test chỉ mở 1 lần** ở cuối, theo
  luật của đặc tả offline.
- **Tốc độ phát**: ×1 (đúng nhịp, đo trễ của pipeline), ×10, ×100 (đo sức chịu tải, RT1). TTD tính theo giờ sự kiện nên
  không đổi khi phát nhanh.
- Kết quả: đường "tỉ lệ đã bắt theo giây", TTD trung vị/p90, tỉ lệ bỏ lọt, FPR theo lần chạy, cho từng nguồn và cho hợp
  nhất; cho bài toán họ mã độc (malfam) và Mirai/lành tính (có kiểm soát lối tắt, mục 11).

### 10.2 Trên sandbox của Quang (khi có forwarder)

1. Chạy **cùng điều kiện** một tập mẫu lành tính (`emu/sandbox/benign/`) và các mẫu Mirai (khi lab cho phép), forwarder
   bật, máy biên chạy sống.
2. Mốc 0 = `run_start` (lúc `strace ./exec`), giờ báo động = `t_host` của sự kiện làm vượt ngưỡng + thời gian xử lý.
   TTD bằng **giây thật**.
3. So với phát lại trên cùng các lần chạy (dùng file pha 2): TTD sống phải gần TTD phát lại; nếu lệch là do pipeline
   hoặc forwarder.
4. Ngưỡng **giữ nguyên** như đã chọn trên validation của dataset (không chỉnh trên dữ liệu của Quang), rồi báo cáo luôn
   ngưỡng chọn lại trên một phần dữ liệu của Quang (ghi rõ hai cái khác nhau).

Không chạy mã độc thật trong container này; ở đây chỉ dùng chương trình vô hại.

### 10.3 Các số đo

| # | Đo gì | Cách | Đạt khi |
|---|---|---|---|
| RT1 | Sức xử lý so với tải xấu nhất | Phát lại ×1…×100 tới khi hàng đợi dài mãi hoặc bắt đầu bỏ | Tải thật ≤ 60–70% sức xử lý |
| RT2 | Trễ của pipeline | Từ log JSONL: p50/p95/p99, tách chờ và xử lý | p99 xử lý < 1 s |
| RT3 | So sánh cách làm | Cùng 1 lần phát lại: vòng lặp đơn; nhiều luồng; mỗi chip 1 tiến trình; chấm từng dòng DataFrame | Bảng sức xử lý, p99, CPU dùng |
| RT4 | Hiệu ứng người quan sát | Cùng mẫu lành tính, có/không forwarder + máy biên; PSI/KS trên syscall/s, `IAT`, `Rate`, CPU sar | PSI < 0,1 ở đặc trưng chính |
| **RT5** | **TTD** | Phát lại (10.1) và sống (10.2); đường tỉ lệ đã bắt theo giây, TTD trung vị/p90, bỏ lọt | Kết quả chính của T7 |
| RT6 | FPR theo lần chạy | Tỉ lệ lần chạy lành tính có ≥ 1 báo động; thời điểm báo động giả | ≤ 1% (chọn trên validation) |
| RT7 | Mất mát của forwarder | So dữ liệu sống với file pha 2 (số dòng, SHA-256) | 0 dòng mất, hoặc báo cáo tỉ lệ |
| RT8 | Dữ liệu chưa thấy | Dữ liệu của Quang làm holdout (G6 của phản biện offline) | Báo cáo riêng, không chỉnh ngưỡng trước |

### 10.4 Luật thống kê

- **Ngưỡng theo cả lần chạy.** Nếu chấm mỗi giây trong 120 s, một ngưỡng có FPR 1% mỗi lần chấm có thể cho FPR theo
  lần chạy gần 100%. E9 làm thế này: mỗi lần chấm cho một điểm π đã hiệu chỉnh (tỉ lệ lần chạy âm có điểm cao bằng
  hoặc hơn); báo động khi π ≤ α. Mỗi luật (từng nguồn, "nguồn nào trước", "2 trong 3") có một α chọn trên validation sao
  cho **tỉ lệ lần chạy âm có báo động ≤ 1%** (mirai: lành tính; malfam: báo động đầu tiên sai họ). Không dùng k-trong-m.
- **Hiệu chỉnh trung thực.** π của một lần chạy validation tính kiểu bỏ-một-ra (bỏ chính nó khỏi đuôi, giữ mẫu số để π
  có cùng lưới giá trị với lần chạy mới), rồi mới chọn α và báo cáo. Nếu không, lần chạy được chấm nằm trong đuôi của
  chính nó và tỉ lệ báo giả đo được thấp hơn thật: ở cùng α, Mirai/lành tính luật sar cho 0,47% "trong mẫu" so với
  0,87% bỏ-một-ra; luật "nguồn nào trước" cho 0% so với 0,94% (`alpha.json`). Kiểm tra thêm bằng chia đôi validation
  20 lần: hiệu chỉnh và chọn α trên nửa A, đo trên nửa B (mục 10.5.6).
- **Khoảng tin cậy**: Clopper–Pearson 95% (chính xác) cho các tỉ lệ (bắt được, báo giả, báo sai họ), bootstrap theo
  Hash cho TTD trung vị. Cả hai giữ cố định π và α; độ lệch do hiệu chỉnh xem ở kiểm tra chia đôi.
- **Mẫu số đúng**: TTD chỉ tính trên mẫu mã độc; mẫu không bị bắt ghi là "bỏ lọt" (không bỏ khỏi bảng); FPR chỉ tính trên
  lành tính.
- **Trễ báo cáo p50/p95/p99**, không dùng trung bình.

### 10.5 Kết quả E9 (validation; test mở 1 lần ở 10.5.11)

**[đo]** `src/offline/exp_stream.py` → `outputs/results/offline/stream/` (`ttd_val.csv`, `alpha.json`,
`confusion_val.csv`, `splithalf_val_summary.csv`), chạy 8,1 phút (chỉ validation; lần `--final` gồm cả test: 12 phút). Mỗi (bài toán, nguồn, tầm) một LightGBM 150 cây học
trên tiền tố của train. Mục 10.5.1–10.5.8: mọi tỉ lệ đo trên validation với π bỏ-một-ra (trừ các số "trong mẫu" của
bộ phát lại ở 10.5.8); trong ngoặc vuông là khoảng tin cậy 95%. Kết quả test ở 10.5.11 (và vài số test nhắc lại ở
10.5.9).

#### 10.5.1 Cách đọc

- **malfam** (kết quả chính, C1): 1.232 lần chạy mã độc (Mirai 1.179, DarkNexus 35, Gafgyt 10, Generic 8). "Bắt" = báo
  động đầu tiên đoán **đúng họ**. Mục tiêu chọn ngưỡng: ≤ 1% lần chạy có báo động đầu tiên **sai họ**, tính gộp. Mirai
  chiếm 96%, nên con số gộp gần như chỉ nói về Mirai: đọc bảng theo họ (10.5.3) trước.
- **mirai** (Mirai/lành tính, có lối tắt): 1.179 Mirai + 1.491 lành tính; FPR theo lần chạy ≤ 1% tính gộp 4 chip.
- **Giờ**: sar giờ thật; pcap đồng hồ `Number × IAT` (cận dưới); strace theo giả định U (F50 để so). Số giây của strace
  và của luật "nguồn nào trước" **phụ thuộc giả định này**; đơn vị chắc chắn của strace là số syscall.
- Bảng chính **chưa cộng** trễ forwarder và trễ xử lý (10.5.7, 10.5.8).
- Luật: từng nguồn; **nguồn nào trước** (`any`: báo khi nguồn bất kỳ vượt ngưỡng); **2 trong 3** (chỉ mirai).

#### 10.5.2 Họ mã độc (malfam), cả 1.232 lần chạy

| Luật | Báo sai họ | Bắt ≤ 2 s | Bắt ≤ 10 s | Bắt trong cả lần chạy | TTD trung vị |
|---|---|---|---|---|---|
| strace (U) | 0,97% [0,50–1,70] | 60,4% [57,6–63,1] | 68,0% [65,3–70,6] | 86,5% | 0,80 s [0,69–1,00] |
| strace (F50) | 0,97% | 68,3% | 77,4% | 86,5% | 0,13 s |
| sar | 0,73% [0,33–1,38] | 64,8% [62,0–67,4] | 80,8% [78,5–83,0] | 88,7% | 2,0 s |
| pcap | 0,65% [0,28–1,28] | 6,7% [5,4–8,3] | 21,6% [19,3–24,0] | 32,7% | không có (bỏ lọt > 50%) |
| **nguồn nào trước (U)** | 0,57% [0,23–1,17] | 45,9% [43,1–48,8] | **83,4% [81,2–85,4]** | 90,9% | **2,54 s [2,10–3,01]** |
| nguồn nào trước (F50) | 0,57% | 63,3% | 86,3% | 90,9% | 0,52 s |

- **strace tính bằng số syscall** (đơn vị chắc chắn, không cần giả định giờ): trung vị 20 syscall tới lúc bắt; bắt đúng
  họ ở syscall thứ 2: 36,9%, thứ 10: 38,1%, thứ 100: 84,7%, thứ 1.000: 86,5%.
- "Nguồn nào trước" phải dùng ngưỡng chặt hơn (α = 0,0008, so với 0,0016–0,0032 của từng nguồn) vì một lần chạy có
  nhiều lần chấm hơn. α này là **mức π nhỏ nhất có thể** (1/1.233): mỗi mô hình tầm luôn có một lần chạy sai họ "tự tin
  nhất" nhận đúng mức π đó. Ở cả validation thì vẫn đạt (7 lần báo sai họ, được phép 12), nhưng ở nửa cỡ thì 8/20 lần
  chia không có α nào đạt (10.5.6). Tức là ngưỡng của luật này **sát mép**: ít dữ liệu hiệu chỉnh hơn là mất luật. Vì vậy nó **bắt sớm (≤ 2 s) kém sar một mình**, nhưng bắt nhiều hơn ở 10 s và trong cả lần chạy.
  Báo động đầu tiên của luật này: 65% từ strace, 26% từ sar, 9% từ pcap.
- Theo chip (nguồn nào trước, U, bắt ≤ 10 s): ARM 73,9%, MIPS 91,1%, MIPSEL 92,3%, x86 83,8%. ARM kém vì strace ARM gần
  như rỗng (mục 13).
- pcap một mình gần như không giúp đoán họ: chất lượng theo dòng (macro-F1 0,24–0,26) ngang mức "đoán tất cả là Mirai"
  (~0,245 trên 4 họ).

#### 10.5.3 Theo họ: thực chất là nhận ra Mirai

| Họ (số lần chạy) | Nguồn nào trước (U): bắt ≤ 10 s · cả lần chạy · báo sai họ | strace (U): bắt ≤ 10 s · cả lần chạy · báo sai họ |
|---|---|---|
| Mirai (1.179) | 86,4% [84,3–88,3] · 93,1% · 0% | 69,3% [66,6–71,9] · 87,5% · 0,3% |
| DarkNexus (35) | 20,0% [8,4–36,9] · 51,4% · 2,9% | 45,7% [28,8–63,3] · 74,3% · 0% |
| Gafgyt (10) | 10,0% [0,3–44,5] · 40,0% · 20% | 50,0% [18,7–81,3] · 80,0% · 20% |
| Generic (8) | 0% [0–36,9] · 0% · 50% | 0% [0–36,9] · 0% · 75% |
| Các họ khác Mirai gộp (53) | 15,1% [6,8–27,6] · 41,5% · 13,2% | 39,6% [26,5–54,0] · 64,2% · 15,1% |
| Trung bình đều 4 họ | 29,1% · 46,1% · 18,2% | 41,3% · 60,5% · 23,8% |

- Ma trận nhầm lẫn (nguồn nào trước, U; `confusion_val.csv`): Generic **không lần nào** được đoán đúng (4 lần bị báo là
  Mirai, 4 lần không báo); Gafgyt 4 đúng, 2 thành Mirai, 4 không báo; DarkNexus 18 đúng, 1 thành Mirai, 16 không báo.
- Với các họ ít mẫu, strace một mình tốt hơn luật hợp nhất: ngưỡng hợp nhất chặt hơn, và sar/pcap gần như chỉ biết Mirai.
- **Không chọn được α cân bằng theo họ.** Muốn trung bình tỉ lệ báo sai họ của 4 họ ≤ 1% thì Generic (8 lần chạy) không
  được sai lần nào (1 lần = 12,5%, tức 3,1% trên trung bình). Ở mọi ngưỡng còn bắt được gì, đã có lần chạy họ nhỏ bị báo
  sai, nên α = 0. Cần thêm mẫu họ nhỏ, hoặc một lớp "Khác", trước khi báo cáo được theo họ.
- Vì vậy "83% bắt trong 10 s" phải nói là **phát hiện và nhận ra Mirai**. Với các họ khác, dataset quá ít mẫu (khoảng
  tin cậy rộng 30–60 điểm).

#### 10.5.4 Mirai/lành tính (có lối tắt, chỉ để tham khảo)

| Luật | FPR theo lần chạy | Bắt ≤ 1 s | Bắt ≤ 10 s | Bắt trong cả lần chạy | TTD trung vị |
|---|---|---|---|---|---|
| strace (U) | 0,94% [0,51–1,57] | 68,9% | 76,1% [73,5–78,5] | 100% | 0,07 s; 99,3% bị bắt ở syscall thứ 2 |
| sar | 0,87% [0,47–1,49] | 99,8% | 100% | 100% | 1,0 s |
| pcap | 0,94% [0,51–1,57] | 20,1% | 78,0% [75,5–80,3] | 91,9% | 2,04 s [2,00–2,10] |
| nguồn nào trước (U) | 0,94% [0,51–1,57] | 100% | 100% | 100% | 0,07 s |
| 2 trong 3 (U) | 0,94% [0,51–1,57] | 72,1% | 87,4% [85,3–89,2] | 100% | 1,0 s |

- **FPR 1% là con số gộp; ARM vượt xa.** Luật nguồn nào trước: ARM 3,5% [1,8–6,2] (11/311), MIPS/MIPSEL/x86 chỉ
  0,24–0,26%. Các luật khác trên ARM: strace 2,6%, sar 2,9%, pcap 3,2%, 2 trong 3 4,2% [2,2–7,0].
- **Phần lớn lành tính ARM gần như không chạy.** 283/311 lần chạy lành tính ARM trong validation có bản ghi strace cụt
  (16–18 syscall: chương trình in ra rồi thoát; chỉ 2 dấu strace, một dấu chung cho 260 lần chạy). Chỉ 28 lần chạy có
  bản ghi strace thật (78 tới 93.864 syscall). Trên 28 lần chạy **có chạy thật** này, FPR là: nguồn nào trước 21%
  [8–41], sar 25%, strace 29%, 2 trong 3 46% [28–66]; pcap 3,6%. Trên 283 lần chạy cụt: 0–1,8%. (Trong code, hai nhóm
  này tên là `ARM_sig_moi` / `ARM_sig_cu`: dấu strace trùng train hay không. Với lành tính ARM của validation, hai cách chia
  này trùng nhau hoàn toàn; trên test lệch 1 lần chạy, 10.5.11.) Train chỉ có 90 lần chạy lành tính ARM chạy thật. Tức là với chương trình lành tính ARM **có chạy**,
  báo nhầm có thể ở mức 20–45%, không phải 3,5%; n = 28 nên khoảng tin cậy rộng.
- Ngưỡng của "nguồn nào trước" cũng **sát mép**: đúng 14 lần chạy lành tính có π ở mức nhỏ nhất (1/1.492), và số được
  phép là 14 (1% của 1.491).
- **Chọn α để từng chip ≤ 1%**: với sar, pcap và nguồn nào trước thì không được. Ở mỗi tầm, lần chạy lành tính có điểm
  cao nhất luôn nhận π nhỏ nhất có thể; qua 8 tầm sar đã có hơn 3 lần chạy lành tính ARM chạm mức đó (1% của 311 là 3),
  nên ngưỡng phải nhỏ hơn mọi π và không bắt được gì. strace một mình làm được (FPR 0,27%, vẫn bắt 76,1% trong 10 s);
  2 trong 3 cũng được (FPR 0,07%, bắt 86,6% trong 10 s).
- **C5 đã kích hoạt.** sar bắt 99,8% Mirai ngay ở giây đầu tiên; mô hình sar ở T = 1 s đã có AUC 1,000. Một giây không
  đủ để thấy hành vi, nên nhiều khả năng sar đọc ra **đợt thu / môi trường** (CIC thu lành tính và Mirai cách nhau
  nhiều tháng). Bỏ cột mạng và ngắt (`nonet`) vẫn bắt 99,2% ở 1 s, nên lối tắt không nằm ở các cột đó. Không dùng số sar
  này làm kết quả.
- strace bắt ở syscall thứ 2 là dấu vân tay khởi động (mục 11).

#### 10.5.5 Kiểm soát lối tắt

| Kiểm soát | Kết quả | Đọc là |
|---|---|---|
| C2 bỏ 100 syscall đầu, luật strace, Mirai/lành tính, lần chạy có > 119 syscall (830 Mirai, 1.167 lành tính) | Vẫn bắt 100% trong cả lần chạy. **74,7% bị bắt ngay ở cửa sổ đầu tiên sau đoạn bỏ** (syscall 101–120), 85,8% trong 10 cửa sổ đầu sau đoạn bỏ. Báo động giả 10/1.167 = 0,86% (0,67% nếu tính trên cả 1.491 lành tính) | Một cửa sổ 20 syscall bất kỳ sau khởi động đã tách được phần lớn Mirai/lành tính: lối tắt (hay khác biệt thật) không chỉ nằm ở đoạn khởi động. Số giây (trung vị 3,2 s thay vì 0,05 s theo giả định U) gần như chỉ là giờ U của syscall thứ 120, sớm nhất có thể chấm, nên không nói gì về tốc độ |
| C2, malfam, luật strace (876 lần chạy > 119 syscall) | Cả lần chạy 82,5% thay vì 96,6%; 43,9% bị bắt ở cửa sổ đầu tiên sau đoạn bỏ (cách thường: 72,3% bắt trong 20 syscall đầu) | Đoán họ dựa nhiều vào đoạn đầu: bỏ nó thì mất 14 điểm |
| C3 đầu dò (số dòng, giờ, chip). sar, strace: không nội dung. pcap: giờ theo đồng hồ `Number × IAT` nên thực chất là "nhịp gói tới + chip" | Mirai/lành tính, bắt ≤ 10 s: nguồn nào trước 24,7% (thật 100%; 289/291 báo động trong 10 s của đầu dò này đến từ pcap), sar 0,5%, strace 0%, pcap 26,4% (thật 78,0%). malfam: nguồn nào trước 9,6% (thật 83,4%), pcap 14,9% (thật 21,6%) | sar và strace: nội dung đặc trưng làm nên kết quả. pcap: phần lớn cái pcap bắt được ở malfam có thể lặp lại chỉ bằng **nhịp gói tới**; đó có thể là hành vi (tốc độ quét) hoặc môi trường thu, đầu dò này không phân biệt được |
| `nonet` (sar bỏ cột mạng và ngắt) | Mirai sar bắt ≤ 1 s 99,2% (thật 99,8%); malfam sar bắt ≤ 10 s 83,9% (thật 80,8%) | Các cột forwarder làm lệch không phải nguồn của kết quả sar. Chỉ là kiểm soát một phần (7.5) |

Phần "đoán đợt thu" của C3 chưa làm ở E9 (mục 11).

#### 10.5.6 Ngưỡng có giữ được trên lần chạy mới không (chia đôi 20 lần)

Chia validation làm hai nửa theo họ × chip (lần chạy lẻ của mỗi nhóm vào A hay B ngẫu nhiên). Hiệu chỉnh và chọn α trên
nửa A (bỏ-một-ra), rồi áp dụng nguyên như vậy lên nửa B. Lần chia nào mà nửa A **không có α nào đạt** mục tiêu (luật bị
tắt, không báo gì) thì đếm riêng, không tính vào trung bình:

| Bài toán, luật | Lần chia không có α | Báo giả / sai họ trên B: trung bình (p10–p90) | Trên A: trung bình | Tỉ lệ lần chia có B vượt 1% |
|---|---|---|---|---|
| malfam, nguồn nào trước | **8/20** | 0,97% (0,49–2,07%) | 0,85% | 42% |
| malfam, strace | 0/20 | 0,94% (0,31–1,64%) | 0,81% | 25% |
| malfam, sar | 0/20 | 0,89% (0,32–1,46%) | 0,79% | 40% |
| malfam, pcap | 0/20 | 0,77% (0,45–1,15%) | 0,71% | 15% |
| mirai, strace | 0/20 | 0,81% (0,39–1,49%) | 0,84% | 25% |
| mirai, sar | 0/20 | 0,98% (0,54–1,34%) | 0,83% | 55% |
| mirai, pcap | 0/20 | 0,70% (0,25–1,22%) | 0,71% | 20% |
| mirai, 2 trong 3 | 0/20 | 0,91% (0,39–1,27%) | 0,87% | 15% |
| mirai, nguồn nào trước | **20/20** | (không có) | | |

- Trên lần chạy mới, tỉ lệ báo giả **xoay quanh 1%**, không chắc dưới 1%: trung bình 0,70–0,98%, nhưng 10% lần chia
  xấu nhất tới 1,2–2,1%, và 15–55% lần chia vượt 1%. Trên B cao hơn trên A một chút (0–0,15 điểm) vì α là giá trị lớn
  nhất còn đạt 1% trên A. Validation đầy đủ có gấp đôi số lần chạy nên dao động nhỏ hơn. Báo cáo test nên ghi "mục tiêu
  1%, đo được X% [CI]", không ghi "≤ 1%".
- Luật **nguồn nào trước** ở nửa cỡ hay mất ngưỡng: malfam 8/20 lần chia, mirai 20/20. Nguyên nhân ở 10.5.2 và 10.5.4:
  α của luật này đã ở mức π nhỏ nhất ngay trên cả validation. Ở những lần chia còn ngưỡng (malfam), B dao động rộng
  nhất (tới 2,1%).
- Tỉ lệ bắt trên B bằng trên A (ví dụ mirai sar 99,9% bắt ≤ 2 s; malfam strace 57,7% so với 58,6%).
- Bản trước của kiểm tra này luôn để lần chạy lẻ vào B, nên B luôn có nhiều Gafgyt/Generic hơn A và tỉ lệ sai họ của
  malfam trên B bị đẩy lên (phản biện lần 2); đã sửa.

#### 10.5.7 Giả định giờ và trễ forwarder

- strace không có giờ trong dataset: đổi U → F50 làm TTD trung vị malfam (nguồn nào trước) từ 2,54 s xuống 0,52 s và
  bắt ≤ 2 s từ 45,9% lên 63,3%. "Bao nhiêu giây" của strace chỉ trả lời được bằng giờ thật (`-tt`) trên dữ liệu của
  Quang (mục 14, câu 11).
- Cộng trễ forwarder đã đo (+0,6 s ≈ p50, +1,1 s ≈ p99, mục 7.2) vào mọi báo động: malfam nguồn nào trước (U) bắt
  ≤ 10 s 83,4% → 78,5% → 78,0%; ≤ 5 s 75,3% → 58,4% → 56,1%. Giảm mạnh ở mốc 5 s và 10 s vì lần chấm sar rơi **đúng**
  giây 5 và 10, nên trễ đẩy các báo động đó sang ngay sau mốc.

#### 10.5.8 Bộ phát lại

**[đo]** `src/realtime/replay.py` → `outputs/results/realtime/replay_*.json` (log từng lần chấm `.jsonl`; log của các lần
phát cả validation không đưa lên git vì 10–20 MB mỗi file, chạy lại là có). Một tiến trình, một vòng lặp `asyncio`,
12 máy giả (forwarder giả gửi theo khối), LightGBM 1 luồng. Máy trạm x86_64 4 nhân, không phải máy chủ của Quang.

1. **Khớp từng báo động (RT5).** Ở chế độ giờ sự kiện, bộ phát lại đi qua đường sống (dựng đặc trưng cộng dồn, lịch
   chấm, π, luật) và cho **đúng** giờ báo động, họ đoán, nguồn và tầm như E9 (`per_run_val_deployed.parquet`) ở mọi lần
   chạy: malfam 1.232 lần chạy (U, F50, và khi tách dòng strace dạng chữ), mirai 2.670 lần chạy (U, F50), 400 lần chạy
   có strace tới 20.000 dòng, và 48 lần chạy ở nhịp thật. Tức là với cùng bảng π và α, pipeline sống cho đúng các báo
   động của E9, nếu dữ liệu tới giống dataset. Lưu ý: bộ phát lại (như test và chạy sống) dùng π của **cả** validation,
   nên trên chính validation đó các báo động là "trong mẫu" (`per_run_val_deployed.parquet`): ví dụ "nguồn nào trước"
   của mirai có 0/1.491 báo động giả, so với 14/1.491 khi tính bỏ-một-ra ở bảng 10.5.4. Con số để báo cáo là bảng
   bỏ-một-ra; bộ phát lại chỉ chứng minh pipeline đúng.
2. **Mô phỏng forwarder (`--live`).** `tail -F` đọc mỗi 1 s (pha ngẫu nhiên) + 0,10–0,15 s, pcap + 5 ms, hẹn giờ sar
   T + 1,5 s. Mọi lần chạy có báo động ở chế độ sự kiện vẫn có báo động, cùng họ đoán. Báo động tới muộn hơn: trung vị
   0,56–0,64 s, p99 ~1,1 s (strace, sar), pcap 5 ms; đúng như số đo trong máy MIPS (mục 7.2), vì đây là mô phỏng theo
   số đó chứ không phải đo mới. Luật "2 trong 3" nhạy với thứ tự các nguồn tới (nó dùng π mới nhất của từng nguồn):
   có thêm 1 báo động giả (1 lần chạy lành tính ARM, ở giây 120), 14/1.491 thay vì 13/1.491 (cùng π của cả validation
   như bộ phát lại).
3. **Nhịp thật, tải thường** (36 lần chạy malfam, 12 máy, mỗi máy bắt đầu lệch nhau tới 120 s, 476 s): pipeline dùng
   trung bình **1,4% một nhân CPU**, giây bận nhất 4,0%. Từ lúc dữ liệu tới tới lúc có điểm: trung vị 0,96 ms, p99
   2,7 ms, lớn nhất 21 ms. Tồn đọng lớn nhất 102 sự kiện.
4. **Nhịp thật, tải nặng nhất** (12 lần chạy có nhiều syscall/giây nhất trong các lần chạy có sar ≥ 60 s, như mục 5;
   cả 12 bắt đầu **cùng lúc**, không giới hạn số dòng strace; trung bình 13.500 dòng/giây, cỡ mức 12 máy cùng chạy mẫu
   nặng ở mục 5: ~10.800 syscall/giây): pipeline dùng trung bình **3,1–3,4% một nhân**, nhưng **giây đầu tiên** (khi cả
   12 lần chạy cùng khởi động, mọi dòng đều phải tính đặc trưng) là **17–27%** một nhân (25–64% trong 0,25 s bận nhất;
   cao nhất với giả định F50, vì F50 dồn nửa số syscall vào 10 s đầu, và khi tách dòng strace dạng chữ). Từ lúc dữ liệu
   tới tới lúc có điểm: trung vị 1,4–3,2 ms, p99 5–11 ms; tính từ lúc dòng đến hạn p99 8–23 ms. Tồn đọng lớn nhất
   640–800 sự kiện (p99 ≤ 22). Tiến trình dùng 24–27% một nhân, phần lớn là forwarder giả (thứ không có trong pipeline
   thật). Bản trước của phép thử này chọn cả các lần chạy sar hỏng (D = 1–5 s, cả trăm nghìn dòng strace dồn vào vài
   giây), nên thành một cú dồn dập không có thật; đã sửa (phản biện lần 2).
5. **Sức xử lý (RT1)**: tính bằng dòng **có tính đặc trưng** trên mỗi giây CPU: ~51–70 nghìn (38–54 nghìn khi tách dòng
   strace dạng chữ), đo khi phát nhanh hết mức. Sau tầm cuối (strace 1.000 dòng, sar 120 s, pcap 50 cửa sổ) pipeline chỉ
   đếm dòng rồi bỏ (~2 µs/dòng), nên đếm cả dòng bị bỏ thì nhận được ~240–320 nghìn dòng/giây, nhưng con số đó không
   dùng để so. Lúc khởi động (12 máy cùng lúc, ~12–14 nghìn dòng cần tính đặc trưng mỗi giây) tải bằng ~15–25% sức xử
   lý, khớp đỉnh CPU đo ở điểm 4. Sau đó tải gần như chỉ là bỏ dòng (~2–5%).
6. Đạt RT1 (tải ≤ 60–70% sức xử lý, kể cả ở đỉnh) và RT2 (p99 < 1 s). "Không mất dòng nào" ở đây chỉ là kiểm tra code
   (hàng đợi trong cùng tiến trình, không giới hạn), không nói gì về socket hay relay thật; mất mát thật đo bằng RT7.
   **RT3** (so vòng lặp đơn / nhiều luồng / nhiều tiến trình trên bộ phát lại) **chưa làm**: ở mức tải này không cần;
   chỉ có bench chấm điểm ở mục 6.2.
7. Giới hạn: pcap ở đây là dòng có sẵn của dataset (cửa sổ 10 gói). Tính 39 đặc trưng từ gói thật (O7) chưa làm; đọc
   gói bằng dpkt tốn ~10 µs/gói (mục 6.3), tức ~14 ms CPU mỗi giây ở 1.400 gói/giây. sar ở đây cũng là dòng có sẵn,
   chưa gồm `sadf` (~4 ms mỗi lần gọi, 1 lần/giây mỗi máy). Forwarder giả đưa sẵn dữ liệu đã tách, nên chưa tính giải mã
   NDJSON của mục 9 (~3 µs mỗi bản ghi, tức ~3–4% một nhân ở 10.800 dòng/giây; với dòng đã qua tầm cuối có thể bỏ qua
   bằng cách định tuyến theo kết nối). Ba phần này thêm ~6–13% một nhân **[ước lượng từ số đo]**. Cộng 3% trung bình
   đã đo thì ~10–16% một nhân; giây khởi động cao hơn (điểm 4). Vẫn một vòng lặp là đủ.

#### 10.5.9 Không nên viết

- "Phát hiện Mirai trong 0,07 s": đó là dấu vân tay ở syscall thứ 2 cộng giả định giờ U.
- "sar phát hiện Mirai trong 1 s" như một kết quả hành vi: C5 đã kích hoạt.
- "Nhận ra họ mã độc trong 10 s với 83%" mà không nói đó là Mirai; trung bình đều 4 họ chỉ 29%.
- "FPR ≤ 1%": đúng hơn là ~1% gộp; ARM 2,6–4,2% tùy luật; trên 28 lần chạy lành tính ARM có chạy thật 21–46% (luật
  strace, sar, nguồn nào trước, 2 trong 3); trên lần chạy mới xoay quanh 1%. Trên test: gộp 0,64–1,07% (pcap 1,07%),
  ARM 2,1–3,3%, lành tính ARM có chạy thật 24–36% (cùng 4 luật; pcap 12%).
- Số giây của C2 (bỏ 100 syscall đầu) như một "độ chậm": đó là giờ U của syscall thứ 120.
- Bất kỳ số nào ở cột `*_insample` của `alpha.json` (đo trên chính dữ liệu dùng để hiệu chỉnh).
- Số giây của strace mà không ghi giả định giờ.

#### 10.5.10 Về tập test

Test là split chung của pipeline offline; E0/E1 đã chấm trên test này (mô hình khác). Test của E9 đã mở **1 lần**
(2026-10-22, 10.5.11) và không mở lại; sau đó không được chỉnh gì ở E9 rồi báo cáo lại số test (code chặn: chạy lại
phần validation khi test đã mở thì dừng, trừ khi `--force-reopen` và ghi lý do). Một số lựa chọn thiết kế được làm khi
đã biết kết quả test của E0/E1, nên test không hoàn toàn "chưa thấy". Holdout thật sự là dữ liệu của Quang (RT8).

#### 10.5.11 Kết quả trên test (mở 1 lần, 2026-10-22)

**[đo]** `python -m offline.exp_stream --final`, Tâm đồng ý ngày 2026-10-22. Dấu mở test
`outputs/results/offline/stream/test_opened.json`: mở 02:23 UTC, xong 02:35 UTC (12 phút), không mở lại. Kết quả:
`ttd_test.csv`, `confusion_test.csv`, `per_run_test.parquet`. Cùng cách học, cùng α đã chọn trên validation (bỏ-một-ra),
π của **cả** validation (như bộ phát lại và chạy sống); không chỉnh gì sau khi thấy test. Mô hình được học lại từ đầu
trên cùng train với cùng tham số, và lần chạy này cho lại **đúng** mọi kết quả validation của lần trước (mọi bảng, trừ
cột thời gian `fit_s` của `horizon_val.csv`; α; báo động của từng lần chạy; xác suất lệch tối đa 2e-8, không đổi π nào).
Test có malfam 1.540 lần chạy (Mirai 1.474, DarkNexus 44, Gafgyt 12, Generic 10) và mirai 1.474 Mirai + 1.865 lành
tính (ARM 389), tức 3.405 lần chạy khác nhau.

**Họ mã độc (malfam), cả 1.540 lần chạy** (cột cuối: validation, để so)

| Luật | Báo sai họ | Bắt ≤ 2 s | Bắt ≤ 10 s | Bắt trong cả lần chạy | TTD trung vị | Val: bắt ≤ 10 s · báo sai họ |
|---|---|---|---|---|---|---|
| strace (U) | 0,65% [0,31–1,19] | 59,9% [57,4–62,3] | 67,6% [65,2–69,9] | 86,8% | 0,81 s [0,76–0,96] | 68,0% · 0,97% |
| strace (F50) | 0,65% | 67,9% | 75,8% | 86,8% | 0,14 s | 77,4% · 0,97% |
| sar | 0,58% [0,27–1,11] | 62,5% [60,1–65,0] | 79,9% [77,9–81,9] | 89,6% | 2,0 s | 80,8% · 0,73% |
| pcap | 0,71% [0,36–1,27] | 6,9% [5,7–8,3] | 21,5% [19,5–23,6] | 30,5% | không có (bỏ lọt > 50%) | 21,6% · 0,65% |
| **nguồn nào trước (U)** | 0,78% [0,40–1,36] | 46,4% [43,9–49,0] | **84,2% [82,3–86,0]** | 90,6% | **2,51 s [2,08–2,95]** | 83,4% · 0,57% |
| nguồn nào trước (F50) | 0,78% | 63,1% | 86,6% | 90,6% | 0,56 s | 86,3% · 0,57% |

- strace tính bằng số syscall: trung vị 20; bắt đúng họ ở syscall thứ 2: 36,5%, thứ 10: 37,7%, thứ 100: 84,8%, thứ
  1.000: 86,8% (validation: 36,9 / 38,1 / 84,7 / 86,5%).
- Nguồn nào trước (U): báo động đầu tiên 63,5% từ strace, 26,8% từ sar, 9,7% từ pcap. Theo chip, bắt ≤ 10 s: ARM 74,9%,
  MIPS 94,1%, MIPSEL 90,6%, x86 84,6%.
- Cộng trễ forwarder đã đo (+0,6 s, +1,1 s): bắt ≤ 10 s 84,2% → 78,1% → 77,8% (validation 83,4 → 78,5 → 78,0%).

**Theo họ** (bắt ≤ 10 s · cả lần chạy · báo sai họ)

| Họ (số lần chạy) | Nguồn nào trước (U) | strace (U) |
|---|---|---|
| Mirai (1.474) | 87,0% [85,2–88,7] · 93,0% · 0,14% | 68,9% [66,4–71,2] · 87,9% · 0,34% |
| DarkNexus (44) | 22,7% [11,5–37,8] · 43,2% · 9,1% | 38,6% [24,4–54,5] · 70,5% · 0% |
| Gafgyt (12) | 33,3% [9,9–65,1] · 33,3% · 25% | 50,0% [21,1–78,9] · 50,0% · 33,3% |
| Generic (10) | 0% [0–30,8] · 10% · 30% | 30,0% [6,7–65,2] · 30,0% · 10% |
| Các họ khác Mirai gộp (66) | 21,2% [12,1–33,0] · 36,4% · 15,2% | 39,4% [27,6–52,2] · 60,6% · 7,6% |
| Trung bình đều 4 họ | 35,8% · 44,9% · 16,1% | 46,9% · 59,6% · 10,9% |

- Ma trận nhầm lẫn (nguồn nào trước, U): Mirai 1.371 đúng, 2 thành DarkNexus, 101 không báo; DarkNexus 19 đúng, 4 thành
  Mirai, 21 không báo; Gafgyt 4 đúng, 3 thành Mirai, 5 không báo; Generic 1 đúng (sau giây 10), 3 thành Mirai, 6 không
  báo.
- Các họ nhỏ dao động mạnh giữa validation và test (Gafgyt 10% → 33%, strace Generic 0% → 30%) vì chỉ có 8–44 lần chạy
  mỗi họ; khoảng tin cậy rộng 30–60 điểm. Vẫn không chọn được α cân bằng theo họ (α = 0, như validation).

**Mirai/lành tính** (1.474 Mirai, 1.865 lành tính; có lối tắt, chỉ để tham khảo)

| Luật | FPR theo lần chạy | ARM (389) | ARM có chạy thật (25) | Bắt ≤ 1 s | Bắt ≤ 10 s | Val: FPR · ARM |
|---|---|---|---|---|---|---|
| strace (U) | 0,75% [0,41–1,26] (14) | 2,1% | 32% (8) | 68,9% | 75,8% | 0,94% · 2,6% |
| sar | 0,86% [0,49–1,39] (16) | 3,3% | 36% (9) | 99,3% | 100% | 0,87% · 2,9% |
| pcap | **1,07% [0,66–1,65]** (20) | 3,1% | 12% (3) | 22,3% | 76,7% | 0,94% · 3,2% |
| nguồn nào trước (U) | 0,70% [0,37–1,19] (13) | 2,1% | 24% (6) [9–45] | 99,7% | 100% | 0,94% · 3,5% |
| 2 trong 3 (U) | 0,64% [0,33–1,12] (12) | 2,6% | 36% (9) [18–57] | 72,3% | 86,5% | 0,94% · 4,2% |

- "ARM có chạy thật" = lành tính ARM có bản ghi strace dài hơn 34 syscall (25/389 lần chạy, 239 tới 106.660 syscall);
  364 lần chạy còn lại là bản ghi cụt (chương trình in ra rồi thoát), báo nhầm 0–2,5%. Gộp validation và test (53 lần
  chạy lành tính ARM có chạy thật): nguồn nào trước 23%, sar 30%, strace 30%, 2 trong 3 42%, pcap 7,5%.
- Bảng trên tính "có chạy thật" theo độ dài strace (> 34 syscall) từ `per_run_test.parquet`. Trên validation nhóm này
  trùng `ARM_sig_moi` (28 lần chạy); trên test thì lệch 1 lần chạy: `ARM_sig_moi` của `ttd_test.csv` có 26 lần chạy, thêm
  1 lần chạy cụt (17 syscall) có dấu strace mới, bị luật sar báo nhầm ở giây 20. Theo `ARM_sig_moi` (26): sar 38,5%,
  strace 30,8%, nguồn nào trước 23,1%, 2 trong 3 34,6%, pcap 11,5%.
- pcap vượt mục tiêu 1% một chút (20/1.865). Kiểm tra chia đôi (10.5.6) đã báo trước: trên lần chạy mới, báo giả xoay
  quanh 1%, 15–55% lần chia vượt 1%.
- C5 vẫn kích hoạt: sar bắt 99,3% Mirai ở giây 1. strace vẫn bắt 99,3% ở syscall thứ 2 (dấu vân tay khởi động).

**Kiểm soát lối tắt trên test** (validation trong ngoặc)
- C2, Mirai/lành tính, strace, lần chạy > 119 syscall (1.026 Mirai, 1.466 lành tính): 73,8% Mirai bị bắt ngay ở cửa sổ
  đầu tiên sau đoạn bỏ (74,7%), 84,8% trong 10 cửa sổ đầu (85,8%); báo giả 10/1.466 = 0,68% (0,86%).
- C2, malfam, strace (1.082 lần chạy > 119 syscall): cả lần chạy 84,0% thay vì 96,9% (82,5% thay vì 96,6%); 44,6% bị
  bắt ở cửa sổ đầu tiên sau đoạn bỏ (43,9%).
- C3 đầu dò, bắt ≤ 10 s: Mirai/lành tính nguồn nào trước 25,4% (24,7%), pcap 27,5% (26,4%), sar 0,5% (0,5%), strace 0%
  (0%); malfam nguồn nào trước 9,9% (9,6%), pcap 17,1% (14,9%).
- `nonet`: Mirai sar bắt ≤ 1 s 98,4% (99,2%); malfam sar bắt ≤ 10 s 83,6% (83,9%).

**Bộ phát lại trên test** (`replay.py --part test --shard i/k`, chia 2–3 phần vì phát cả 1.540 lần chạy một lúc cần hơn
14 GB RAM; `outputs/results/realtime/replay_*_test_*.json`): ở chế độ giờ sự kiện, bộ phát lại cho **đúng** giờ báo
động, họ đoán, nguồn và tầm như `per_run_test.parquet` ở mọi lần chạy (malfam 1.540, mirai 3.339; cả U và F50). Ở chế
độ `--live` (trễ forwarder mô phỏng): cùng số lần chạy có báo động, cùng họ đoán ở mọi luật, và số báo giả Mirai/lành
tính không đổi ở mọi luật (kể cả 2 trong 3: 12/1.865); báo động tới muộn hơn trung vị 0,4–0,65 s, p99 ~1,1 s (pcap
5 ms).

**Đọc là**
- Các số gộp và theo chip trên test gần validation: chênh lệch lớn nhất ~3 điểm (malfam, nguồn nào trước, MIPS 91,1% →
  94,1%), và nằm trong khoảng tin cậy 95% của nhau, trừ vài số sát 100% của Mirai/lành tính ở mốc ≤ 1 s (sar 99,8% →
  99,3%, nguồn nào trước 100% → 99,7%; Fisher p ≈ 0,07) và pcap ≤ 1 s (20,1% → 22,3%, p = 0,17). Các nhóm nhỏ dao động
  nhiều hơn vì ít mẫu: các họ khác Mirai gộp 15,1% → 21,2%, trung bình đều 4 họ 29,1% → 35,8%, lành tính ARM có chạy thật
  21–46% → 24–36% (4 luật); strace Generic báo sai họ 6/8 → 1/10 (p = 0,013; với hàng trăm phép so, một chênh lệch như
  vậy là bình thường). Báo giả / báo sai họ gộp trên test thấp hơn validation ở 6/9 luật, cao hơn ở 3/9 (tối đa +0,21
  điểm). Không có dấu hiệu chọn ngưỡng hay mô hình bị "khớp" vào validation.
- Kết luận giữ nguyên: E9 **phát hiện và nhận ra Mirai** (87% trong 10 s, giờ dữ liệu, strace giả định U, chưa cộng trễ
  forwarder); các họ khác chỉ 21% trong 10 s (66 lần chạy); Mirai/lành tính có lối tắt (C5, dấu khởi động); với chương
  trình lành tính ARM có chạy thật, báo nhầm ở mức 20–45% (gộp validation và test, 53 lần chạy: 23–42% với strace, sar, nguồn nào
  trước, 2 trong 3; pcap 7,5%), không phải 1–3%.
- Ước lượng điểm của báo giả / báo sai họ trên test dưới 1% ở 8/9 luật chính (malfam: 4/4 luật, 0,58–0,78%;
  Mirai/lành tính: 4/5 luật, 0,64–0,86%), trừ pcap của Mirai/lành tính (1,07%, 20/1.865). Cận trên khoảng tin cậy của cả
  9 luật đều trên 1% (1,11–1,65%), nên không viết "giữ được 1%" hay "≤ 1%"; báo cáo "mục tiêu 1%, đo được X% [CI]".
- Test là split chung đã được E0/E1 chấm (10.5.10): kết quả này chỉ cho thấy E9 không bị khớp vào validation, trong cùng
  đợt thu của CIC. Holdout thật là dữ liệu của Quang (RT8).

## 11. Chống lối tắt: không để "phát hiện ngay" giả làm kết quả

Đã biết từ phản biện offline (`docs/review/phan_bien_doc_lap_offline.md`, nhánh PR #2):

- 100% lần chạy lành tính có syscall thứ 2 là `set_thread_area`/`set_tls`; Mirai chỉ 0,7%. Mirai/lành tính bị "bắt" ở
  syscall thứ 2. Bỏ 100 syscall đầu vẫn tách được (TPR 0,996), nên lối tắt không chỉ nằm ở đoạn khởi động.
- Lành tính và mã độc được CIC thu ở 2 đợt cách nhau nhiều tháng; sar và pcap có thể mang dấu vết của đợt thu.

Cách đo để không báo cáo nhầm:

| # | Biện pháp | Bỏ được lối tắt nào |
|---|---|---|
| C1 | **Kết quả chính là bài toán họ mã độc** (malfam: chỉ các mẫu mã độc, đoán họ). TTD = lúc báo động **đầu tiên**, và chỉ tính là bắt nếu báo động đó đoán **đúng họ** (báo sai họ trước thì coi là sai, không tính lần đúng sau đó) | Không có lành tính nên không có dấu vân tay lành tính, không có khác biệt đợt lành tính/mã độc |
| C2 | Mirai/lành tính báo cáo **hai bản**: đủ dữ liệu, và **bỏ đoạn khởi động** (bỏ K syscall đầu, ví dụ K = 100; đồng hồ TTD vẫn tính từ 0) | Dấu vân tay syscall thứ 2 |
| C3 | **Đầu dò lối tắt**: mô hình chỉ dùng đặc trưng "rỗng" (số dòng đã thấy, thời gian, kiến trúc) và mô hình đoán đợt thu từ sar/pcap. Nếu chúng bắt nhanh như mô hình thật thì tốc độ đó là giả. **E9 mới làm nửa đầu** (probe số dòng / giờ / chip: sar dùng giờ thật, không nội dung; strace không có giờ thật nên chỉ có số dòng + chip; pcap dùng đồng hồ `Number × IAT`, tức là **có** một đặc trưng nội dung là nhịp gói tới, nên probe pcap = "nhịp gói tới + chip", không phải "không nội dung"). Probe đoán đợt thu chưa làm ở E9 (E0 có probe tháng thu thập trên cả lần chạy) | Đặc trưng độ dài, đợt thu (một phần) |
| C4 | **Mirai/lành tính chỉ coi là kết quả thật trên dữ liệu của Quang**, nơi lành tính và Mirai chạy cùng điều kiện, cùng đợt | Đợt thu; một phần dấu vân tay (nếu chương trình lành tính của Quang build khác) |
| C5 | Báo cáo TTD **theo từng nguồn**. sar bắt ở giây 1 với độ chính xác gần tuyệt đối là dấu hiệu nghi lối tắt (ít hành vi nào hiện rõ trong 1 giây CPU). **Đã kích hoạt ở E9**: sar bắt 99,8% Mirai ở giây 1 (mục 10.5.4) | Đọc nhầm nguồn |
| C6 | Kiểm dấu vân tay trên dữ liệu của Quang trước khi chạy: chương trình lành tính của Quang có `set_tls` ở syscall 2 không? Nếu có, báo cho Quang để build lành tính giống kiểu mã độc (tĩnh, cùng libc) hoặc ghi rõ | Dấu vân tay mang sang dữ liệu mới |

## 12. Pipeline offline phải đổi gì

Tâm đã đồng ý (2026-10-21). Theo luật đặc tả offline: không sửa module nền (`features`, `data`, `splits`, `metrics`,
`zoo`, `report`, `config`), chỉ thêm file `exp_*` mới, kết quả ghi vào `outputs/`, test mở 1 lần.

Trạng thái: **O1–O5 xong** (`src/offline/exp_stream.py`, `src/realtime/stream_features.py`, `src/realtime/stream_policy.py`;
kiểm khớp O4 đạt trên toàn bộ validation; kết quả ở mục 10.5, test đã mở 1 lần ở 10.5.11). **O6** xong cho tên syscall (`SyscallWindow`, `parse_strace_line`; còn chờ Quang
xác nhận cách đếm dòng `resumed`, mục 14). **O7** chưa làm (tính 39 đặc trưng pcap từ gói sống). **O8** chờ dữ liệu của
Quang.

| # | Thay đổi | Vì sao | Làm ở đâu |
|---|---|---|---|
| O1 | **Mô hình theo tầm**: học trên tiền tố (N syscall, T giây sar, N cửa sổ pcap) thay vì cả lần chạy. Hai cách: mỗi tầm một mô hình (như E1), hoặc một mô hình học trên tiền tố độ dài ngẫu nhiên có thêm đặc trưng "đã thấy bao nhiêu" | Mô hình cả lần chạy chấm tiền tố cho FPR 1,00 (strace, sar ở tầm ngắn) và 0,75 (pcap 1 cửa sổ): đã đo trong E1 | `src/offline/exp_stream.py` (mới), dùng `features.load_prefix` có sẵn |
| O2 | **Lịch chấm theo đếm, TTD theo giây**: train theo số đếm (dataset không có giờ cho strace/pcap); lúc chạy, ở giây t lấy số syscall/cửa sổ/giây sar đã có thật để chọn mô hình tầm tương ứng | Không cần giờ trong dữ liệu train; giờ thật đến từ dữ liệu sống | `src/realtime/` |
| O3 | **Ngưỡng theo cả lần chạy** (mục 10.4), thay cho `threshold_at_fpr` theo dòng | FPR theo lần chạy mới là con số người dùng thấy | `exp_stream.py` |
| O4 | **Một code tính đặc trưng dùng chung**: lớp tính tiền tố cộng dồn (mean/std/max, cùng `ddof`, cùng cách xử lý NaN/inf, cùng tên syscall đã gộp và cột bị cắt cụt) dùng cho cả phát lại, chạy sống, và `convert/` | Lệch công thức giữa train và chạy sống làm mô hình kém mà khó tìm ra | `src/realtime/stream_features.py` + **test so khớp** với `features.load_prefix` trên validation (strace, sar khớp tuyệt đối; pcap lệch tối đa 6e-8 do float32; ngưỡng của test rtol 1e-5, atol 1e-6) |
| O5 | **Hợp nhất muộn** 3 nguồn: mỗi nguồn một xác suất đã hiệu chỉnh, kết hợp bằng luật. E9 có 2 luật: "nguồn nào trước" (π của nguồn vừa chấm ≤ α) và "2 trong 3" (π nhỏ thứ hai trong các π mới nhất của 3 nguồn ≤ α). Không có luật lấy trung bình | 3 nguồn không cùng đồng hồ trong dataset, không train được mô hình chung theo thời điểm | `exp_stream.py` |
| O6 | **Tên syscall và cột**: dòng strace sống → cột `Call_*` theo đúng tên của từng chip (gồm tên bị cắt cụt, gộp ngữ nghĩa giữa chip) | Mô hình chỉ biết tên cột của dataset | Dùng `features.semantic_name`, `truncated_calls`; ghi đề xuất nền nếu cần |
| O7 | **Đặc trưng pcap**: 39 công thức kiểu CICIoT2023 phải đối chiếu với số trong dataset (README sandbox mục 5) | Chạy sống phải tự tính từ gói | Cùng `convert/`; đây là rủi ro lớn nhất (mục 13) |
| O8 | Dữ liệu của Quang làm **holdout chưa thấy** (G6) | Kết quả cuối không bị lối tắt của dataset | `exp_stream.py --holdout` |

Không cần đổi: cách chia theo Hash, bộ mô hình (`zoo`), chỉ số (`metrics`).

## 13. Rủi ro

| Rủi ro | Ảnh hưởng | Cách xử lý |
|---|---|---|
| Công thức pcap và cách chia cửa sổ của CIC chưa công bố | Đặc trưng sống khác dataset → mô hình kém | Đối chiếu từng cột với dataset (PSI), làm trước khi đo TTD sống |
| strace ARM chỉ có trung vị 18 syscall/mẫu trong dataset | strace gần như vô dụng trên ARM | Báo cáo theo chip; ARM dựa vào sar + pcap |
| Forwarder lệch số đo (tiến trình, lưu lượng) | Mô hình kém trên dữ liệu sống | RT4; lọc cổng forwarder khỏi pcap |
| Giả định nhịp U khi phát lại | TTD theo giây của phát lại không đúng thật | Báo cáo cả theo đếm; giây thật lấy từ dữ liệu Quang |
| Nhiều lần chấm trong 1 lần chạy | Báo động giả tăng | Ngưỡng theo lần chạy (10.4) |
| Máy chủ quá tải khi chạy 4 QEMU | Mẫu chạy chậm, số đo lệch | `MAX_PARALLEL` đúng sức máy; đo syscall/s so với dataset |

## 14. Cần Quang chốt

1. **Cách forwarder**: đồng ý `tail -F … | nc` bằng busybox có sẵn (đề xuất, mục 7.5), hay dùng công cụ khác? Công cụ nào
   cũng phải chạy trong máy IoT; cài thêm vào image là trái điều 1.
2. **Relay phía Ubuntu**: Quang viết relay Python trong netns (nhận `nc`, gắn `run_id`, gửi NDJSON mục 9)? Mở cổng nào
   cho forwarder trong luật cô lập (hiện chỉ có TCP 8011)?
3. **Định dạng**: đồng ý NDJSON mục 9 (gửi nguyên văn dòng strace, nguyên byte sar)? Máy biên kết nối tới relay hay relay
   đẩy tới máy biên (cổng/Unix socket)?
4. **Đồng hồ**: đặt giờ máy IoT theo Ubuntu lúc boot (`date -s`) và ghi `t_guest_offset_s` được không? (máy IoT bật NTP
   nhưng mạng cô lập nên không đồng bộ được).
5. **Sự kiện lần chạy**: phát `run_start` đúng lúc lệnh `strace ./exec` được gửi, và `run_end` lúc dừng; `run_id` lấy
   từ đâu.
6. **pcap**: máy biên đọc `tap0` bằng AF_PACKET trong netns được không? Có thêm bộ lọc để `network.pcap` không chứa gói
   forwarder, hay giữ nguyên tshark và nhóm Tâm lọc sau?
7. **sadf**: cài `sadf` 12.7.5 (MIPS/MIPSEL/x86) và 11.6.x (ARM) trên Ubuntu để giải mã sar ở máy biên (đã thử: `sadf`
   12.6.1 của Ubuntu 24.04 không đọc được file 12.7.5).
8. **Đo độ lệch**: chạy cùng một tập mẫu lành tính có và không có forwarder (RT4); và cho biết `ANALYSIS_DURATION`
   cuối cùng.
9. **Tách strace**: CIC đếm dòng `<unfinished ...>` / `<... resumed>` (khi có `-f`) thế nào? Bộ tách của ta tính mỗi
   syscall 1 lần ở dòng bắt đầu, bỏ dòng `resumed`. Nếu CIC tính khác, đặc trưng sống sẽ lệch dataset.
10. **An toàn bộ nhận**: bộ nhận trong worker chỉ mở 1 cổng cho forwarder, giới hạn độ dài dòng, và coi dữ liệu sống là
    không đáng tin (mã độc có thể gửi dòng giả); file pha 2 vẫn là bản gốc (mục 7.3).
11. **Giờ của strace và pcap**: giữ `-tt` trong lệnh strace (giờ từng syscall) và cho biết giờ bắt đầu chạy mẫu theo đồng
    hồ của máy chủ. Dataset không có giờ cho strace (phải giả định U/F50, mục 10.1), nên giờ thật từ dữ liệu của Quang là
    thứ duy nhất trả lời được "strace bắt sau bao nhiêu giây". Với pcap: cho biết gói đầu tiên tới sau lúc chạy mẫu bao
    lâu (đồng hồ pcap của dataset đếm từ gói đầu tiên, nên thiếu đoạn này).

## 15. Kế hoạch làm

| # | Việc | Phụ thuộc | Ra gì |
|---|---|---|---|
| 1 | Bộ **phát lại** + khung pipeline (vòng lặp sự kiện, `run_id`, log JSONL) trên validation, dùng mô hình tầm có sẵn của E1 | Không | `src/realtime/` chạy được trên dataset; TTD theo đếm và theo giây (U) |
| 2 | Lớp đặc trưng tiền tố cộng dồn + test so khớp với `load_prefix` | Không | O4 |
| 3 | RT1–RT3 trên máy trạm | 1 | Bảng so sánh cách làm |
| 4 | `exp_stream.py`: mô hình theo tầm, ngưỡng theo lần chạy, hợp nhất, kiểm soát lối tắt C1–C3, test mở 1 lần | Tâm đồng ý mục 12 | TTD cho báo cáo (phần dataset) |
| 5 | Nguồn sống: client NDJSON, AF_PACKET, giải mã sar | Quang trả lời mục 14 | Chạy trong Ubuntu sandbox |
| 6 | Đặc trưng pcap/strace từ dữ liệu thô, đối chiếu dataset | Quang + O6, O7 | `convert/` dùng chung |
| 7 | RT4–RT8 trên dữ liệu của Quang | 5, 6 | TTD sống, kết quả cuối |

Trạng thái (2026-10-22): bước 1, 2 xong; bước 4 xong, kể cả mở test 1 lần (mục 10.5.11); bước 3: RT1, RT2 xong
(mục 10.5.8), RT3 chưa làm (không cần ở mức tải này). Bước 5–7 chờ Quang.

## 16. Nguồn

- Repo: `emu/sandbox/README.md`, `emu/sandbox/worker/service/analysis.py`, `emu/sandbox/worker/CHANGES.md`,
  `emu/sandbox/setup/sandbox.conf.example`, `emu/cic_images/` (nhánh `main`);
  `docs/research_notes/Phát hiện mã độc IoT bằng C/cic_sandbox_doi_chieu.md`; `emu/edge_openwrt/README.md`;
  `docs/200lab/system-design/spec.md`; `docs/offline_pipeline_specs.md`; `outputs/results/mb_lookup.csv` (nhánh `main`);
  kết quả offline `outputs/results/offline/early/horizon_mirai.csv`, `horizon_malfam.csv` và
  `docs/review/phan_bien_doc_lap_offline.md` (nhánh của PR #2).
- Số đo của tài liệu này: `src/realtime/bench_realtime.py` → `bench.json`; `src/realtime/exp_forwarder_qemu.py` →
  `forwarder_qemu.json`; `src/realtime/exp_carryover_qemu.py` → `carryover_qemu.json`; `src/realtime/replay.py` →
  `replay_*.json` (trong `outputs/results/realtime/`). E9: `src/offline/exp_stream.py` → `outputs/results/offline/stream/`
  (`ttd_val.csv`, `alpha.json`, `confusion_val.csv`, `splithalf_val_summary.csv`, `per_run_val*.parquet`,
  `horizon_val.csv`, `summary.json`).
- Mirsky, Y. và cộng sự (2018). *Kitsune: An Ensemble of Autoencoders for Online Network Intrusion Detection.* NDSS.
  https://arxiv.org/abs/1802.09089
- Welsh, M., Culler, D., Brewer, E. (2001). *SEDA: An Architecture for Well-Conditioned, Scalable Internet Services.* SOSP.
- Zaharia, M. và cộng sự (2013). *Discretized Streams.* SOSP. Tóm tắt: https://www.cs.princeton.edu/courses/archive/spr19/cos518/docs/L12-streaming.pdf
- Python docs, free threading: https://docs.python.org/3.13/howto/free-threading-python.html ; PEP 779: https://peps.python.org/pep-0779/
- LightGBM Python package (`ctypes`): https://lightgbm.readthedocs.io/en/latest/_modules/lightgbm/basic.html
- BusyBox `tail` (`-f`, `-F`, `-s SECONDS`): trợ giúp của busybox 1.37 trong image MIPS.
- Nguồn cho Wazuh, Splunk UF, Fluent Bit, Vector, Filebeat: trường `sources` của từng công cụ trong `outputs/results/realtime/forwarder_tools.json`
  (chưa kiểm chứng chéo).
