# Kiến trúc pipeline thời gian thực (T7): nghiên cứu, đề xuất và kế hoạch đo

Ngày: 2026-10-21. Người yêu cầu: Tâm. Bản 2: cập nhật theo quyết định của Tâm là **cả 3 nguồn (strace, sar, pcap)
đều phải sống**, Quang làm bộ chuyển tiếp (forwarder), và theo mục tiêu đo của T7 (mục 2).

Phạm vi: phần của nhóm Tâm, tức là **nhận dữ liệu Quang gửi ra từ sandbox → tách (parse) → dựng cửa sổ và đặc trưng →
mô hình chấm điểm → quyết định và phản ứng → đo thời gian phát hiện**. Phần thu dữ liệu (sandbox, QEMU, tshark,
strace, sar, forwarder) là của Quang; ở đây coi là **giao diện** (mục 9) mà hai bên cùng chốt.

Ký hiệu nguồn: **[đọc từ file]** (đọc trong repo), **[đo]** (đã chạy script trong `src/realtime/`, kết quả ở
`outputs/results/realtime/`), **[ước lượng]** (suy ra, chưa đo), **[tài liệu]** (nguồn ngoài, mục 16).

## 0. Trạng thái (2026-10-21, làm tiếp từ 13:22 UTC)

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

**Đang làm**
- `src/offline/exp_stream.py` (mô hình theo tầm, ngưỡng theo lần chạy, hợp nhất, kiểm soát lối tắt): chạy trên
  validation. Bộ phát lại `src/realtime/replay.py`: chạy sau đó. Test chỉ mở 1 lần ở cuối.

**Tiếp theo**: bộ phát lại (đối chiếu kết quả, đo trễ và sức xử lý) → mở test 1 lần → điền kết quả vào tài liệu → gửi
Quang câu hỏi ở mục 14.

## 1. Tóm tắt

- **Mục tiêu đo** (Tâm, 2026-10-21): chạy một mẫu mã độc, thu đặc trưng của dataset **trong lúc nó chạy**, và đo mô
  hình phát hiện ra **sau bao nhiêu giây**. Kết quả chính: thời gian tới khi phát hiện (TTD, giây) ở một mức báo
  động giả cố định trên các lần chạy lành tính, và đường "tỉ lệ mẫu đã bị bắt theo từng giây".
- **Không cần đa luồng.** Kể cả khi cả 3 nguồn đều sống, lúc bận nhất cả pipeline chỉ cần khoảng **0,1 nhân CPU**. Một
  vòng lặp sự kiện (event loop) đọc được cả 12 luồng dữ liệu (3 nguồn × 4 máy) và chạy mô hình, vì mỗi lần chấm chỉ
  mất dưới 1 ms. Chỉ phần giải thích SHAP (mất vài giây) cần một tiến trình phụ riêng. Đa luồng là một lựa chọn,
  không phải yêu cầu (mục 8.2).
- **Mỗi máy IoT chạy 1 mẫu một lúc, và được reset sau mỗi mẫu** (đĩa mới, boot mới, RAM trống) ở cả CIC lẫn sandbox
  của Quang. Mẫu trước không để lại gì trong máy cho mẫu sau. Cái có thể làm lệch số đo là **các máy khác chạy cùng lúc
  trên cùng máy chủ** (chung CPU) và chính forwarder (mục 4.2).
- **Forwarder** (đo trong máy IoT MIPS thật bằng image CIC, mục 7): dùng `tail` + `nc` có sẵn trong máy IoT, không cài
  gì thêm, dòng strace tới máy chủ sau **~0,65 s (p50), ~1,1 s (p99)**, chương trình bị chậm đi chỉ **~3%**. Cho strace
  ghi thẳng vào ống thì nhanh hơn (~0,1 s) nhưng chương trình bị chậm **~56%**: không dùng. Máy chủ đọc thẳng ổ đĩa
  ảo thì **không thấy gì trong 60 s** (nhật ký ext4): không dùng. Các công cụ lớn (Wazuh, Splunk...) xem mục 7.3.
- **Pipeline offline phải đổi** (mục 12): mô hình hiện học từ cả lần chạy 2 phút, nên chấm khi mới chạy vài giây sẽ báo
  động giả gần như 100% (đã đo offline: FPR = 1,00 với strace và sar ở tầm ngắn). Cần **mô hình theo tầm** (học trên
  những gì biết được sau N syscall / T giây / N cửa sổ pcap), **ngưỡng chọn theo cả lần chạy** (một lần chạy lành tính
  báo động bất kỳ lúc nào là 1 báo động giả), và **một code tính đặc trưng dùng chung** cho train và chạy sống.
- **Lối tắt** (mục 11): Mirai/lành tính bị "phát hiện" ngay ở syscall thứ 2 vì dấu vân tay khởi động, và vẫn tách được
  khi bỏ 100 syscall đầu. Nên kết quả chính báo cáo trên **bài toán họ mã độc** (không có lành tính), còn Mirai/lành
  tính chỉ tin khi chạy trên dữ liệu của Quang (lành tính và Mirai chạy **cùng điều kiện**).
- **Làm ngay được, không cần Quang**: bộ **phát lại** (replay) các lần chạy trong dataset theo đúng nhịp thời gian, qua
  đúng pipeline sống, để đo TTD trên tập validation (mục 10.1).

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

- Tải tổng ~0,1 nhân (mục 6.3). Một vòng lặp đủ sức.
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

1. **Trong máy IoT**: forwarder dùng chung 1 vCPU giả lập và card mạng. Đã đo: `tail -F` + `nc` làm chương trình chậm
   ~3% ở tải nặng, không đổi ở tải nhẹ; ghi thẳng vào ống làm chậm 56%.
2. **Trên máy chủ**: máy biên, relay, tshark chạy chung CPU với 4 QEMU. Giữ máy biên nhẹ (`nice`, có thể `taskset` 1
   nhân riêng), không chạy Wazuh/Splunk server trên cùng máy.

Đo bằng RT4 (mục 10): cùng các mẫu lành tính, chạy có và không có forwarder + máy biên, so phân bố đặc trưng (PSI/KS).

### 8.5 Những thứ không khuyên dùng

| | Vì sao không |
|---|---|
| DPDK, kernel bypass | GVHD đã loại; tải nhỏ |
| Kafka, Flink, Spark Streaming | Cho hàng triệu sự kiện/giây trên nhiều máy; ở đây 1 máy, vài nghìn sự kiện/giây |
| Wazuh / Splunk server chạy chung máy với QEMU | Nặng (vài GB RAM), lấy CPU của QEMU; thêm một tầng trễ giữa dữ liệu và mô hình |
| strace ghi thẳng vào ống | Làm chương trình chậm 56% (đã đo) |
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

- **Nhịp thời gian**: sar có giờ thật (1 dòng/giây) → dùng đúng giờ đó. strace và pcap **không có giờ** trong dataset →
  giả định chia đều trên khoảng thời gian sar của lần chạy (giả định U). Vì giả định này, TTD của strace và pcap báo
  cáo **cả bằng số syscall / số cửa sổ** (không cần giả định) **và** bằng giây theo U (ghi rõ là ước lượng). Thêm một
  giả định khác để xem kết quả nhạy thế nào (ví dụ dồn 50% syscall vào 10 s đầu).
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
  lần chạy gần 100%. Ngưỡng τ (và k-trong-m) chọn trên validation sao cho **FPR theo lần chạy ≤ 1%**.
- **Khoảng tin cậy** bootstrap theo Hash cho TTD và tỉ lệ bắt được.
- **Mẫu số đúng**: TTD chỉ tính trên mẫu mã độc; mẫu không bị bắt ghi là "bỏ lọt" (không bỏ khỏi bảng); FPR chỉ tính trên
  lành tính.
- **Trễ báo cáo p50/p95/p99**, không dùng trung bình.

## 11. Chống lối tắt: không để "phát hiện ngay" giả làm kết quả

Đã biết từ phản biện offline (`docs/review/phan_bien_doc_lap_offline.md`, nhánh PR #2):

- 100% lần chạy lành tính có syscall thứ 2 là `set_thread_area`/`set_tls`; Mirai chỉ 0,7%. Mirai/lành tính bị "bắt" ở
  syscall thứ 2. Bỏ 100 syscall đầu vẫn tách được (TPR 0,996), nên lối tắt không chỉ nằm ở đoạn khởi động.
- Lành tính và mã độc được CIC thu ở 2 đợt cách nhau nhiều tháng; sar và pcap có thể mang dấu vết của đợt thu.

Cách đo để không báo cáo nhầm:

| # | Biện pháp | Bỏ được lối tắt nào |
|---|---|---|
| C1 | **Kết quả chính là bài toán họ mã độc** (malfam: chỉ các mẫu mã độc, đoán họ). TTD = lúc đoán **đúng họ** với độ tin cậy ≥ τ lần đầu | Không có lành tính nên không có dấu vân tay lành tính, không có khác biệt đợt lành tính/mã độc |
| C2 | Mirai/lành tính báo cáo **hai bản**: đủ dữ liệu, và **bỏ đoạn khởi động** (bỏ K syscall đầu, ví dụ K = 100; đồng hồ TTD vẫn tính từ 0) | Dấu vân tay syscall thứ 2 |
| C3 | **Đầu dò lối tắt**: mô hình chỉ dùng đặc trưng "rỗng" (số dòng đã thấy, thời gian, kiến trúc) và mô hình đoán đợt thu từ sar/pcap. Nếu chúng bắt nhanh như mô hình thật thì tốc độ đó là giả | Đặc trưng độ dài, đợt thu |
| C4 | **Mirai/lành tính chỉ coi là kết quả thật trên dữ liệu của Quang**, nơi lành tính và Mirai chạy cùng điều kiện, cùng đợt | Đợt thu; một phần dấu vân tay (nếu chương trình lành tính của Quang build khác) |
| C5 | Báo cáo TTD **theo từng nguồn**. sar bắt ở giây 1 với độ chính xác gần tuyệt đối là dấu hiệu nghi lối tắt (ít hành vi nào hiện rõ trong 1 giây CPU) | Đọc nhầm nguồn |
| C6 | Kiểm dấu vân tay trên dữ liệu của Quang trước khi chạy: chương trình lành tính của Quang có `set_tls` ở syscall 2 không? Nếu có, báo cho Quang để build lành tính giống kiểu mã độc (tĩnh, cùng libc) hoặc ghi rõ | Dấu vân tay mang sang dữ liệu mới |

## 12. Pipeline offline phải đổi gì

Tâm đã đồng ý (2026-10-21). Theo luật đặc tả offline: không sửa module nền (`features`, `data`, `splits`, `metrics`,
`zoo`, `report`, `config`), chỉ thêm file `exp_*` mới, kết quả ghi vào `outputs/`, test mở 1 lần.

Trạng thái: **O1–O5 xong** (`src/offline/exp_stream.py`, `src/realtime/stream_features.py`, `src/realtime/stream_policy.py`;
kiểm khớp O4 đạt trên toàn bộ validation). **O6** xong cho tên syscall (`SyscallWindow`, `parse_strace_line`; còn chờ Quang
xác nhận cách đếm dòng `resumed`, mục 14). **O7** chưa làm (tính 39 đặc trưng pcap từ gói sống). **O8** chờ dữ liệu của
Quang.

| # | Thay đổi | Vì sao | Làm ở đâu |
|---|---|---|---|
| O1 | **Mô hình theo tầm**: học trên tiền tố (N syscall, T giây sar, N cửa sổ pcap) thay vì cả lần chạy. Hai cách: mỗi tầm một mô hình (như E1), hoặc một mô hình học trên tiền tố độ dài ngẫu nhiên có thêm đặc trưng "đã thấy bao nhiêu" | Mô hình cả lần chạy chấm tiền tố cho FPR 1,00 (strace, sar ở tầm ngắn) và 0,75 (pcap 1 cửa sổ): đã đo trong E1 | `src/offline/exp_stream.py` (mới), dùng `features.load_prefix` có sẵn |
| O2 | **Lịch chấm theo đếm, TTD theo giây**: train theo số đếm (dataset không có giờ cho strace/pcap); lúc chạy, ở giây t lấy số syscall/cửa sổ/giây sar đã có thật để chọn mô hình tầm tương ứng | Không cần giờ trong dữ liệu train; giờ thật đến từ dữ liệu sống | `src/realtime/` |
| O3 | **Ngưỡng theo cả lần chạy** (mục 10.4), thay cho `threshold_at_fpr` theo dòng | FPR theo lần chạy mới là con số người dùng thấy | `exp_stream.py` |
| O4 | **Một code tính đặc trưng dùng chung**: lớp tính tiền tố cộng dồn (mean/std/max, cùng `ddof`, cùng cách xử lý NaN/inf, cùng tên syscall đã gộp và cột bị cắt cụt) dùng cho cả phát lại, chạy sống, và `convert/` | Lệch công thức giữa train và chạy sống làm mô hình kém mà khó tìm ra | `src/realtime/stream_features.py` + **test so khớp** với `features.load_prefix` trên validation (sai khác ≤ 1e-9) |
| O5 | **Hợp nhất muộn** 3 nguồn: mỗi nguồn một xác suất đã hiệu chỉnh, kết hợp bằng luật (trung bình các nguồn đã có, hoặc 2 trong 3) | 3 nguồn không cùng đồng hồ trong dataset, không train được mô hình chung theo thời điểm | `exp_stream.py` |
| O6 | **Tên syscall và cột**: dòng strace sống → cột `Call_*` theo đúng tên của từng chip (gồm tên bị cắt cụt, gộp ngữ nghĩa giữa chip) | Mô hình chỉ biết tên cột của dataset | Dùng `features.semantic_name`, `truncated_calls`; ghi đề xuất nền nếu cần |
| O7 | **Đặc trưng pcap**: 39 công thức kiểu CICIoT2023 phải đối chiếu với số trong dataset (README sandbox mục 5) | Chạy sống phải tự tính từ gói | Cùng `convert/`; đây là rủi ro lớn nhất (mục 13) |
| O8 | Dữ liệu của Quang làm **holdout chưa thấy** (G6) | Kết quả cuối không bị lối tắt của dataset | `exp_stream.py --holdout` |

Không cần đổi: cách chia theo Hash, bộ mô hình (`zoo`), chỉ số (`metrics`).

## 13. Rủi ro

| Rủi ro | Ảnh hưởng | Cách xử lý |
|---|---|---|
| Công thức pcap và cách chia cửa sổ của CIC chưa công bố | Đặc trưng sống khác dataset → mô hình kém | Đối chiếu từng cột với dataset (PSI), làm trước khi đo TTD sống |
| strace ARM chỉ ~50 syscall/mẫu trong dataset | strace gần như vô dụng trên ARM | Báo cáo theo chip; ARM dựa vào sar + pcap |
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

Bước 1–3 làm ngay được.

## 16. Nguồn

- Repo: `emu/sandbox/README.md`, `emu/sandbox/worker/service/analysis.py`, `emu/sandbox/worker/CHANGES.md`,
  `emu/sandbox/setup/sandbox.conf.example`, `emu/cic_images/` (nhánh `main`);
  `docs/research_notes/Phát hiện mã độc IoT bằng C/cic_sandbox_doi_chieu.md`; `emu/edge_openwrt/README.md`;
  `docs/200lab/system-design/spec.md`; `docs/offline_pipeline_specs.md`; `outputs/results/mb_lookup.csv` (nhánh `main`);
  kết quả offline `outputs/results/offline/early/horizon_mirai.csv`, `horizon_malfam.csv` và
  `docs/review/phan_bien_doc_lap_offline.md` (nhánh của PR #2).
- Số đo của tài liệu này: `src/realtime/bench_realtime.py` → `bench.json`; `src/realtime/exp_forwarder_qemu.py` →
  `forwarder_qemu.json`; `src/realtime/exp_carryover_qemu.py` → `carryover_qemu.json` (trong `outputs/results/realtime/`).
- Mirsky, Y. và cộng sự (2018). *Kitsune: An Ensemble of Autoencoders for Online Network Intrusion Detection.* NDSS.
  https://arxiv.org/abs/1802.09089
- Welsh, M., Culler, D., Brewer, E. (2001). *SEDA: An Architecture for Well-Conditioned, Scalable Internet Services.* SOSP.
- Zaharia, M. và cộng sự (2013). *Discretized Streams.* SOSP. Tóm tắt: https://www.cs.princeton.edu/courses/archive/spr19/cos518/docs/L12-streaming.pdf
- Python docs, free threading: https://docs.python.org/3.13/howto/free-threading-python.html ; PEP 779: https://peps.python.org/pep-0779/
- LightGBM Python package (`ctypes`): https://lightgbm.readthedocs.io/en/latest/_modules/lightgbm/basic.html
- BusyBox `tail` (`-f`, `-F`, `-s SECONDS`): trợ giúp của busybox 1.37 trong image MIPS.
- Nguồn cho Wazuh, Splunk UF, Fluent Bit, Vector, Filebeat: trường `sources` của từng công cụ trong `outputs/results/realtime/forwarder_tools.json`
  (chưa kiểm chứng chéo).
