# Kiến trúc pipeline thời gian thực (T7): nghiên cứu và đề xuất

Ngày: 2026-10-21. Người yêu cầu: Tâm. Phạm vi: phần của nhóm Tâm, tức là **nhận dữ liệu Quang thu từ sandbox → tách
(parse) → dựng cửa sổ → mô hình chấm điểm → quyết định và phản ứng**. Phần thu dữ liệu (sandbox, QEMU, tshark,
strace, sar) là của Quang, ở đây chỉ coi là **giao diện** mà Quang sẽ chốt.

Ký hiệu nguồn: **[đọc từ file]** (đọc trong repo), **[đo]** (đã chạy `src/realtime/bench_realtime.py`, kết quả ở
`outputs/results/realtime/bench.json`), **[ước lượng]** (suy ra, chưa đo), **[tài liệu]** (nguồn ngoài, mục 11).

## 1. Tóm tắt

- GVHD đánh giá DPDK, gắn virtio trên VMware là quá phức tạp và lạc đề. "Thời gian thực" ở đây nên hiểu là **kiến
  trúc phần mềm của pipeline chạy sống**: các tầng nối với nhau bằng hàng đợi, chạy song song, không tầng nào chặn
  tầng khác, và **đo được** độ trễ từng tầng.
- Sandbox của Quang (nhánh `main`, thư mục `emu/sandbox/`) cho thấy một ràng buộc lớn: **chỉ pcap đọc được trong lúc
  mẫu đang chạy**. `strace.log` và `sar.out` nằm trong ổ đĩa máy ảo, chỉ lấy ra ở pha 2, khoảng **2,5–3 phút** sau
  khi mẫu bắt đầu. Muốn lấy sớm hơn thì phải sửa quy trình trong máy ảo, làm số đo lệch dataset (README sandbox mục 4).
- Lượng dữ liệu **nhỏ** so với sức máy: tải xấu nhất của 4 máy IoT cùng lúc khoảng **5.400 syscall/giây và 6.200
  gói/giây** **[đo từ dataset, ước lượng tải]**. Với cách gọi đúng, cả pipeline chỉ tốn khoảng **0,1 nhân CPU**.
- Cái làm chậm thật sự **không phải mô hình**, mà là: (1) **cách gọi** mô hình: chấm 1 dòng qua DataFrame chậm hơn
  chấm theo lô khoảng **600–1.100 lần mỗi dòng** **[đo]**; (2) **thư viện đọc gói**: scapy chậm hơn dpkt **18 lần**
  **[đo]**; (3) **chờ dữ liệu**: một cửa sổ pcap 10 gói mất trung bình **2–4 giây** mới đủ gói **[đo từ dataset]**.
- Nhiều luồng (thread) **có ích** trong Python ở bài này: LightGBM nhả GIL khi chấm nên 4 luồng chấm nhanh gấp 2–3
  lần 1 luồng **[đo]**. Nhưng lý do chính để dùng luồng là **không để tầng bắt gói bị chặn** khi mô hình đang chấm,
  không phải để chạy nhanh hơn.
- Đề xuất: **"hai tốc độ"**. Đường nhanh: pcap chạy sống, chấm theo cửa sổ, báo động theo k-trong-m. Đường chậm: khi
  strace/sar về (cuối lần chạy), mô hình đầy đủ cho kết luận cuối theo Hash, xác nhận hoặc lật lại đường nhanh. Một
  tiến trình, nhiều luồng, hàng đợi có giới hạn, gom lô nhỏ; SHAP chạy ở tiến trình riêng, ưu tiên thấp.
- Rủi ro mới mà trước giờ chưa ai nêu: **hiệu ứng người quan sát**. Máy biên chạy chung Ubuntu với 4 máy QEMU. Nếu
  máy biên ăn CPU, QEMU chạy chậm lại và chính các đặc trưng `IAT`, `Rate`, % CPU trong sar thay đổi. Phải giới hạn
  CPU của máy biên và đo độ lệch (mục 6.9).

## 2. "Thời gian thực" nghĩa là gì trong đề tài này

Có 3 nghĩa hay bị trộn lẫn:

| Nghĩa | Ý | Có áp dụng không |
|---|---|---|
| Hard real-time (hệ nhúng, RTOS) | Trễ hạn là hỏng | Không. Không ai mất mạng nếu cảnh báo trễ 1 giây |
| Tốc độ đường truyền (line rate, DPDK, kernel bypass) | Bắt hàng triệu gói/giây | Không. GVHD đã loại. Tải ở đây chỉ vài nghìn gói/giây |
| **Soft real-time / streaming** | Xử lý từng phần dữ liệu **ngay khi nó tới**, không chờ đủ cả file; độ trễ có giới hạn, đo được; không tụt lại phía sau khi tải cao | **Có.** Đây là nghĩa nên dùng cho T7 |

Vậy T7 cần chứng minh 3 điều, đo bằng số:

1. **Kịp tải**: sức xử lý lớn hơn tải xấu nhất, còn dư (spec cũ R12: tải không quá 60–70% sức xử lý).
2. **Độ trễ nhỏ và biết nó nằm ở đâu**: p50/p95/p99 cho từng tầng, tách thời gian **chờ** khỏi thời gian **xử lý**
   (spec cũ R11, R13).
3. **Phát hiện sớm**: thời gian từ lúc mẫu bắt đầu chạy tới lúc báo động (TTD), tính bằng **giây thật**, không phải
   chỉ bằng số cửa sổ như offline.

## 3. Hiện trạng: Quang đã làm gì, dữ liệu tới lúc nào

**[đọc từ file]** `emu/sandbox/README.md`, `emu/sandbox/worker/service/analysis.py` (nhánh `main`, commit ngày
2026-10-21), `docs/research_notes/Phát hiện mã độc IoT bằng C/cic_sandbox_doi_chieu.md`.

- 4 máy IoT QEMU (ARM, MIPS, MIPSEL, x86), mỗi máy trong 1 network namespace riêng của Ubuntu VMware, chạy nguyên
  worker CIC (`analysis.py`). Có lệnh `sandbox` để xếp hàng mẫu, chạy, theo dõi.
- `convert/` (log → bảng cửa sổ giống parquet) và `edge/` (máy biên) **còn trống**. Đây đúng là phần của nhóm Tâm.
- Máy biên theo hướng mới **chạy trong Ubuntu**, không phải trong OpenWrt. Hướng cũ (máy ảo OpenWrt ARM làm thiết bị
  biên, Python 3.6 chỉ thư viện chuẩn) chuyển sang `emu/edge_openwrt/`, giữ làm demo.

Dòng thời gian mỗi mẫu (theo `analysis.py`):

```
t0      tải mẫu vào máy ảo xong
t0      tshark -i tap0 -w network.pcap bắt đầu        ← pcap đọc được từ đây (ở phía Ubuntu)
t0+ε    sar -o sar.out 1 (trong máy ảo)
t0+ε    strace ... -o /strace.log ./exec (trong máy ảo) ← mẫu bắt đầu chạy: mốc 0 của TTD
        ... chạy ANALYSIS_DURATION (~110–115 s để khớp dataset) ...
        dừng tshark, kill strace, kill sar, chờ 30 s, tắt QEMU
        pha 2: boot lại, curl gửi strace.log, sar.out lên worker  ← strace/sar tới máy biên ở đây (~150–180 s)
```

| Nguồn | Tới máy biên lúc nào | Có thể làm sống không |
|---|---|---|
| pcap | **Ngay**, từng gói, trên `tap0` của từng netns | Có, không đổi gì trong máy ảo |
| strace | Sau pha 2 (~2,5–3 phút) | Chỉ khi sửa quy trình trong máy ảo (gửi log ra trong lúc chạy). Thêm tiến trình, thêm gói tin, thêm thiết bị ảo đều trái mục 4 của README sandbox |
| sar | Sau pha 2 | Như strace |

Kết luận: **đường sống chỉ có pcap**, khớp với hướng T7 cũ (mô hình chỉ pcap cho Mirai). strace/sar là "gần thời
gian thực" (kết luận ngay khi mẫu chạy xong). Đây là quyết định của Quang và GVHD, không phải của nhóm Tâm; kiến trúc
dưới đây chạy được cả hai trường hợp mà không phải viết lại.

## 4. Tải dữ liệu: cần xử lý nhanh cỡ nào

**[đo từ dataset]** Số cửa sổ mỗi Hash. Dataset không có thời gian cho strace/pcap, nên "mỗi giây" là chia đều cho
~120 s của một lần chạy. Lúc chạy thật sẽ có lúc dồn dập hơn (strace.log có dấu thời gian `-tt`, đo lại được khi có
dữ liệu của Quang).

| Chip | strace: cửa sổ/Hash trung vị · p99 · max | strace/giây ở max | pcap: cửa sổ/Hash trung vị · p99 · max | pcap gói/giây ở max | Thời gian đầy 1 cửa sổ pcap (trung vị) |
|---|---|---|---|---|---|
| ARM | 18 · 72.216 · 106.660 | ~890 | 27 · 572 · 41.171 | ~3.400 | ~4,4 s |
| MIPS | 1.593 · 122.387 · 184.253 | ~1.540 | 37 · 1.032 · 15.175 | ~1.260 | ~3,2 s |
| MIPSEL | 1.603 · 119.836 · 178.125 | ~1.480 | 53 · 1.359 · 15.430 | ~1.290 | ~2,3 s |
| x86 | 1.152 · 121.466 · 175.532 | ~1.460 | 35 · 623 · 2.192 | ~180 | ~3,4 s |

Cửa sổ strace là 20 syscall, bước 1, nên **số cửa sổ ≈ số syscall**. Cửa sổ pcap là 10 gói.

**Tải xấu nhất** (4 chip cùng chạy mẫu nặng nhất cùng lúc): khoảng **5.400 syscall/giây** và **6.200 gói/giây**
(~620 cửa sổ pcap/giây). Phần lớn thời gian tải thấp hơn hàng trăm lần (trung vị: dưới 15 syscall/giây và dưới 5
gói/giây mỗi máy).

Điều này cho thấy: ở bài này **thời gian chờ dữ liệu lớn hơn thời gian xử lý rất nhiều**. Một cửa sổ pcap 10 gói
thường mất 2–4 giây mới đầy, trong khi chấm điểm nó mất vài micro giây.

## 5. Số đo: từng khối tốn bao nhiêu

**[đo]** Máy trạm x86_64, 4 nhân Xeon 2,8 GHz, Python 3.13, LightGBM 4.7. **Không phải thiết bị IoT**, chỉ dùng để so
sánh các cách làm với nhau. Mô hình đo: LightGBM 50 cây, 31 lá, train trên cửa sổ MIPS Mirai/Benign (pcap 39 đặc
trưng, strace 127 đặc trưng), ~175 KB.

### 5.1 Cách gọi mô hình

| Cách gọi | pcap (µs/dòng) | strace (µs/dòng) | Ghi chú |
|---|---|---|---|
| `predict_proba(DataFrame 1 dòng)` (cách offline đang đo) | 1.156 | 1.459 | p50. Chủ yếu là chi phí kiểm tra DataFrame của pandas/sklearn |
| `booster.predict(numpy 1 dòng)` | 32 | 35 | Bỏ pandas, gọi thẳng booster: nhanh hơn ~35–40 lần |
| Lô 8 dòng | 4,6 | 6,3 | |
| Lô 32 dòng | 1,7 | 3,3 | |
| Lô 128 dòng | **1,0** | **2,6** | Đã gần chạm đáy |
| Lô 512 / 2048 dòng | 1,0 | 2,4–2,5 | Không nhanh thêm, chỉ thêm trễ chờ gom |
| Python thuần, duyệt cây (cho OpenWrt không có numpy) | 27 | 170 | Kết quả khớp LightGBM (sai khác 3e-15) |

Ý nghĩa: số "6,8 ms mỗi dự đoán" trong `benchmark/cost.csv` offline gần như toàn là chi phí của DataFrame. Ở tải
xấu nhất 5.400 dòng strace/giây, cách gọi đó cần **~7,8 giây CPU cho mỗi giây dữ liệu** (không kịp), còn gọi theo lô
128 chỉ cần **~14 ms** (dư sức).

### 5.2 Song song: luồng hay tiến trình

Chấm 400 lô × 256 dòng, mỗi đơn vị dùng 1 luồng LightGBM.

| | 1 | 2 | 4 |
|---|---|---|---|
| Luồng (`ThreadPoolExecutor`), pcap, dòng/giây | 620 nghìn | 898 nghìn | **1,26 triệu** |
| Tiến trình (`ProcessPoolExecutor`), pcap | 346 nghìn | 579 nghìn | 659 nghìn |
| Luồng, strace | 350 nghìn | 617 nghìn | **999 nghìn** |
| Tiến trình, strace | 274 nghìn | 394 nghìn | 418 nghìn |

LightGBM gọi thư viện C qua `ctypes`, và `ctypes` nhả GIL trong lúc gọi, nên nhiều luồng chạy song song thật. Tiến
trình chậm hơn vì mỗi lô phải đóng gói (pickle) và gửi qua ống. **Với phần chấm điểm, luồng tốt hơn tiến trình.**
Với phần Python thuần (tách dòng, dựng cửa sổ), luồng **không** chạy song song được vì GIL, nhưng phần này rất rẻ
(mục 5.3) nên không cần.

### 5.3 Đọc, tách, dựng cửa sổ, hàng đợi

| Khối | Chi phí | Ở tải xấu nhất |
|---|---|---|
| Tách 1 dòng strace bằng regex (lấy tên syscall; dòng giả lập theo định dạng `-f -tt -T -y -yy`) | 0,5 µs | 5.400 dòng/s → ~3 ms/s |
| Cập nhật cửa sổ trượt 20 syscall kiểu cộng/trừ | 0,6 µs | ~3 ms/s |
| Đếm lại cả cửa sổ mỗi lần (`Counter`) | 1,9 µs | Chậm hơn 3 lần, vẫn rẻ (cửa sổ chỉ 20) |
| Đọc 1 gói pcap bằng **dpkt** | 10 µs | 6.200 gói/s → ~63 ms/s |
| Đọc 1 gói pcap bằng **scapy** | 188 µs | ~1,2 s/s: **không kịp**, đừng dùng scapy cho đường sống |
| `queue.Queue` giữa 2 luồng, 1 phần tử | 1,7 µs | |
| `multiprocessing.Queue` giữa 2 tiến trình, 1 phần tử | 33 µs | Đắt: gửi theo lô |
| `multiprocessing.Queue`, lô 64 dòng | 1,0 µs/dòng | Gom lô làm hàng đợi tiến trình rẻ ngang hàng đợi luồng |

**Tổng ở tải xấu nhất, theo cách đề xuất**: ~63 ms (đọc gói) + ~6 ms (strace) + ~15 ms (chấm) ≈ **0,1 nhân CPU**
**[ước lượng từ số đo]**. Ubuntu VMware chậm hơn máy trạm, và còn phải chia CPU với 4 QEMU, nên phải đo lại tại chỗ
(mục 8, RT1).

### 5.4 Thiết bị biên OpenWrt (hướng demo cũ)

Máy ảo OpenWrt ARM có **1 vCPU** (lệnh QEMU của CIC không có `-smp`) và Python 3.6 chỉ thư viện chuẩn. Ở đó:

- Nhiều luồng hay nhiều tiến trình **không làm nhanh hơn** vì chỉ có 1 nhân. Luồng chỉ dùng để tách việc chờ
  (đọc mạng) khỏi việc tính.
- Mô hình pcap bằng Python thuần: 27 µs/dòng trên máy trạm. Repo đã đo ~1 ms/cửa sổ cho một mô hình 100 cây trên
  máy ảo ARM (`emu/edge_openwrt/README.md`). Với ~340 cửa sổ/giây (mẫu ARM nặng nhất) là khoảng 1/3 CPU: **kịp**
  **[ước lượng]**.
- Mô hình strace bằng Python thuần chậm hơn ~6 lần mô hình pcap. Ở ~1.500 cửa sổ/giây thì **không kịp** trên máy ảo
  ARM **[ước lượng]**. Nếu GVHD muốn strace chạy trên thiết bị biên thì phải chấm thưa (ví dụ 1 cửa sổ mỗi 20
  syscall, tức bước 20 thay vì bước 1) hoặc gom theo giây.

## 6. Các kỹ thuật, và dùng thế nào ở bài này

### 6.1 Pipeline nhiều tầng nối bằng hàng đợi (producer–consumer)

Chia việc thành các tầng, mỗi tầng làm 1 việc, nối với nhau bằng hàng đợi. Tầng trước bỏ dữ liệu vào, tầng sau lấy
ra. Lợi ích: tầng chậm không làm tầng nhanh phải đứng chờ; đo được từng tầng; thay một tầng (ví dụ nguồn sống ↔ nguồn
phát lại) không đụng các tầng khác. Đây là ý của kiến trúc SEDA (Welsh và cộng sự, 2001) **[tài liệu]**, và cũng là
cách Kitsune (NDSS 2018) chia "bắt gói → trích đặc trưng → mô hình" để chạy trực tuyến trên Raspberry Pi **[tài liệu]**.

Tầng ở bài này: **Nguồn → Tách → Cửa sổ → Chấm → Quyết định → Phản ứng / Ghi log / Giải thích**.

### 6.2 Luồng, tiến trình hay asyncio

| Cách | Hợp với | Ở bài này |
|---|---|---|
| `threading` | Chờ I/O (đọc socket, đọc file), và gọi thư viện C có nhả GIL (LightGBM, numpy) | **Dùng chính**: mỗi chip 1 luồng đọc pcap; 1 luồng chấm |
| `multiprocessing` | Tính toán Python thuần nặng, cần nhiều nhân; hoặc cần cách ly (lỗi một bên không kéo sập bên kia) | Dùng cho **SHAP** (nặng, không được chặn đường nóng) và cho việc **chuyển đổi cả file** strace/sar lúc cuối lần chạy nếu file rất lớn |
| `asyncio` | Rất nhiều kết nối mạng cùng lúc, mỗi cái ít việc | Không cần: chỉ có 4 nguồn. Có thể dùng nếu sau này nhận log qua HTTP từ nhiều worker |
| Python không GIL (3.13t/3.14t, PEP 703/779) | Luồng Python thuần chạy song song thật | Không dùng: còn mới, nhiều thư viện chưa hỗ trợ, OpenWrt không có. Ghi vào phần "hướng mở" |

Quy tắc ngắn: **luồng cho chờ, tiến trình cho tính Python nặng, gom lô khi qua ranh giới tiến trình.**

### 6.3 Gom lô nhỏ (micro-batching)

Tầng chấm không chấm từng cửa sổ một. Nó lấy từ hàng đợi **tới khi đủ B cửa sổ hoặc đã chờ T mili giây**, cái nào
tới trước thì chấm cả lô. Ví dụ B = 128, T = 20 ms. Lúc tải thấp, mỗi lô chỉ có 1–2 cửa sổ và trễ thêm tối đa 20 ms;
lúc tải cao, lô đầy và mỗi dòng chỉ tốn ~1–2,5 µs (mục 5.1). Đây là cách Spark Streaming đổi một ít trễ lấy nhiều
thông lượng **[tài liệu]**; ở đây phần trễ thêm (≤ T) rất nhỏ so với 2–4 giây chờ đầy một cửa sổ pcap.

### 6.4 Cửa sổ trượt tính dần (incremental)

- strace: cửa sổ 20 syscall, bước 1. Giữ 1 `deque` 20 phần tử và 1 mảng đếm: thêm syscall mới thì +1, đẩy syscall cũ
  ra thì −1. Mỗi syscall O(1) (mục 5.3).
- pcap: cửa sổ 10 gói, không chồng nhau. Giữ tổng, tổng bình phương, min, max... của 10 gói để ra trung bình,
  phương sai mà không phải lưu lại cả 10 gói.
- **Cửa sổ chưa đầy**: lúc lưu lượng thưa, 10 gói có thể mất nhiều giây. Có thể "xả" cửa sổ thiếu sau X giây để chấm
  sớm hơn, **nhưng** dataset chỉ có cửa sổ thiếu ở cuối file, nên mô hình ít thấy cửa sổ thiếu: chấm sớm có thể kém
  chính xác hơn. Đây là một đánh đổi cần đo (mục 8, RT5), không tự quyết.
- **Một code cho cả hai**: `convert/` (log → bảng giống parquet, để train) và máy biên (chạy sống) phải dùng **cùng
  một lớp tính đặc trưng**. Nếu viết hai lần, rất dễ lệch công thức giữa lúc train và lúc chạy (training/serving
  skew), và mô hình sẽ kém mà khó tìm ra vì sao.

### 6.5 Hàng đợi có giới hạn và xử lý quá tải (backpressure)

Mọi hàng đợi đều có giới hạn (`queue.Queue(maxsize=...)`). Khi đầy, phải chọn 1 trong 3:

| Chính sách | Khi nào |
|---|---|
| **Chặn** (tầng trước đứng chờ) | Chế độ phát lại: không được mất dữ liệu, chậm một chút không sao |
| **Bỏ cái cũ nhất** và đếm số bị bỏ | Chế độ sống: thà bỏ vài cửa sổ còn hơn để cảnh báo trễ mãi |
| **Lấy mẫu thưa** (ví dụ chỉ chấm 1/k cửa sổ strace) | Khi biết trước tải quá sức (OpenWrt, mục 5.4) |

Ở chế độ sống, tầng bắt gói **không bao giờ được chặn**, vì gói đã qua thì mất. Độ dài hàng đợi là tín hiệu sớm của
quá tải, nên ghi nó vào log mỗi giây.

### 6.6 Thời gian sự kiện và thời gian xử lý

Mỗi bản ghi mang 2 dấu thời gian: **lúc nó xảy ra** (thời gian của gói tin, hoặc `-tt` trong strace) và **lúc máy biên
xử lý xong**. Hiệu của hai cái là độ trễ thật. Tách thêm các mốc giữa (vào hàng đợi, ra hàng đợi, chấm xong) thì biết
trễ nằm ở **chờ** hay **xử lý**. TTD = lúc báo động − lúc `strace ./exec` bắt đầu (mốc lấy từ log worker hoặc
`run.json` của Quang).

Mọi dữ liệu gắn với **Hash** của mẫu đang chạy trên chip đó, vì mỗi netns chỉ chạy 1 mẫu một lúc. Máy biên cần biết
lúc nào mẫu bắt đầu và kết thúc trên từng chip (sự kiện "bắt đầu/kết thúc lần chạy").

### 6.7 Quyết định theo luồng

- Mỗi cửa sổ cho một xác suất. **Không** báo động theo một cửa sổ, mà theo **k trong m cửa sổ gần nhất của cùng một
  Hash** vượt ngưỡng τ (spec cũ R7; offline E5 đã thử (2,3) và ngưỡng chặt).
- Các mức: ghi log → cảnh báo → chặn (in luật `iptables`, không chặn thật) → cô lập, như E5.
- Có thể **dừng sớm**: đã chắc chắn thì không cần chấm tiếp Hash đó, đỡ tải.

### 6.8 Tách việc nặng khỏi đường nóng

SHAP, ghi file lớn, vẽ hình **không** chạy trong luồng chấm. Khi có cảnh báo, luồng chấm chỉ bỏ "cửa sổ + xác suất"
vào một hàng đợi riêng. Một tiến trình khác, ưu tiên thấp (`nice`), chạy SHAP và ghi giải thích. Nếu tiến trình này
chậm thì giải thích tới muộn, nhưng cảnh báo vẫn đúng giờ (spec cũ R4).

### 6.9 Hiệu ứng người quan sát (rủi ro riêng của bài này)

Máy biên chạy chung Ubuntu với 4 máy QEMU. QEMU giả lập CPU bằng phần mềm, rất ăn CPU, và tốc độ của nó quyết định
`IAT`, `Rate`, số syscall trong 120 s, % CPU trong sar. Nếu máy biên lấy CPU của QEMU thì **chính dữ liệu bị đo thay
đổi**, và mô hình train trên dataset có thể kém đi mà không phải do mô hình.

Cách hạn chế:

1. Giữ máy biên nhẹ (mục 5: ~0,1 nhân), chạy với `nice`, có thể ghim vào 1 nhân riêng (`taskset`).
2. **Đo**: chạy cùng một tập mẫu lành tính 2 lần, có và không có máy biên, so phân bố đặc trưng bằng PSI/KS (mục 8,
   RT4). Nếu lệch, ghi vào báo cáo hoặc chuyển máy biên sang máy khác.
3. Đọc gói từ phía Ubuntu (`tap0`), **không** cài gì vào máy IoT.

### 6.10 Những thứ không khuyên dùng

| | Vì sao không |
|---|---|
| DPDK, kernel bypass, gắn virtio | GVHD đã loại; tải chỉ vài nghìn gói/giây, không cần |
| Kafka, Flink, Spark Streaming | Dành cho hàng triệu sự kiện/giây trên nhiều máy. Ở đây 1 máy, vài nghìn sự kiện/giây; thêm phần cài đặt mà không thêm gì để đo |
| scapy / pyshark trên đường sống | Chậm hơn dpkt 18 lần (scapy) hoặc gọi tshark ở dưới (pyshark) |
| Viết lại bằng C | GVHD yêu cầu chỉ Python |

## 7. Kiến trúc đề xuất

### 7.1 Sơ đồ

```
Ubuntu VMware (cùng máy với 4 QEMU)
│
│  netns arm / mips / mipsel / x86 (của Quang)
│   ├── tap0 ──────────────┐ (gói tin, sống)
│   └── worker CIC ──┐     │
│                    │     │
│      run start/end, strace.log, sar.out (sau pha 2)
│                    │     │
└── MÁY BIÊN (1 tiến trình Python, nice)
    │
    │  [Nguồn]  luồng đọc pcap × 4 chip (AF_PACKET trên tap0, hoặc đọc dần network.pcap, hoặc phát lại parquet)
    │           luồng theo dõi sự kiện lần chạy (bắt đầu/kết thúc, file log về)
    │              │ queue (giới hạn, bỏ cũ nhất + đếm)
    │  [Tách + Cửa sổ]  1 luồng mỗi chip: gói → cửa sổ 10 gói (cùng code với convert/)
    │              │ queue
    │  [Chấm]   1 luồng: gom lô (≤128 hoặc ≤20 ms) → booster.predict(numpy)
    │              │
    │  [Quyết định]  theo Hash: k trong m, các mức log/cảnh báo/chặn/cô lập, dừng sớm
    │      │                 │                          │
    │  [Phản ứng]       [Ghi log JSONL]          queue → [Giải thích] tiến trình riêng: SHAP
    │  in luật iptables  mốc thời gian từng tầng
    │
    └── ĐƯỜNG CHẬM (khi strace/sar về sau pha 2):
        file → convert (cùng code) → mô hình đầy đủ (strace+sar+pcap) → kết luận cuối theo Hash
        → so với kết luận của đường nhanh: xác nhận / lật lại, ghi cả hai
```

### 7.2 Vì sao 1 tiến trình nhiều luồng, không phải mỗi chip 1 tiến trình

- Tải tổng ~0,1 nhân (mục 5.3), một tiến trình là đủ, còn dư nhiều.
- Phần nặng nhất là đọc gói (dpkt, Python thuần, giữ GIL) ~63 ms/s ở tải xấu nhất: vẫn nhỏ.
- Chấm bằng LightGBM nhả GIL, nên luồng chấm chạy song song với luồng đọc.
- Ít tiến trình thì ít ăn CPU của QEMU (mục 6.9), dễ gỡ lỗi, không phải gửi dữ liệu qua ống.
- Nếu đo tại chỗ thấy không kịp (RT1), mới tách mỗi chip ra 1 tiến trình và gửi theo lô (mục 5.3 cho thấy gửi theo
  lô 64 thì rẻ). Thiết kế theo tầng + hàng đợi nên đổi được mà không viết lại tầng nào.

### 7.3 Ba kiểu nguồn, cùng một giao diện

Mọi tầng sau chỉ thấy "bản ghi có dấu thời gian, kèm chip và Hash", không cần biết nó từ đâu tới:

| Nguồn | Dùng khi | Ghi chú |
|---|---|---|
| **Phát lại parquet** của dataset, theo tốc độ ×1, ×2, ×10 | **Làm ngay**, chưa cần Quang | Dataset không có thời gian cho pcap/strace, nên phải giả định nhịp (chia đều 120 s, mục 4) |
| **Đọc dần `network.pcap`** đang được tshark ghi | Khi có sandbox | Đúng y gói mà dataset dùng. Cần thử: tshark ghi pcapng và có thể đệm, gói tới trễ |
| **AF_PACKET trên `tap0`** (socket thư viện chuẩn, cần root trong netns) | Khi có sandbox, chế độ sống chính | Không đụng tshark của CIC. Kiểm khớp: sau mỗi lần chạy so số gói với `network.pcap` |

Cách này cũng giúp **kiểm**: cùng một mẫu, phát lại từ file và chạy sống phải ra cùng các cửa sổ.

### 7.4 Bản ghi log

Mỗi cửa sổ 1 dòng JSONL: chip, Hash, số thứ tự cửa sổ, thời gian sự kiện, các mốc `t_in_queue`, `t_scored`,
`t_decided`, xác suất, mức quyết định, độ dài các hàng đợi lúc đó, số bản ghi đã bỏ. Từ log này tính hết các số đo ở
mục 8 mà không cần chạy lại.

## 8. Cần đo gì để viết vào báo cáo T7

| # | Đo gì | Cách | Đạt khi |
|---|---|---|---|
| RT1 | Sức xử lý tối đa so với tải xấu nhất | Phát lại ×1, ×2, ×5, ×10 tới khi hàng đợi dài mãi hoặc bắt đầu bỏ | Tải thật ≤ 60–70% sức xử lý |
| RT2 | Độ trễ từng tầng | Từ log JSONL: p50/p95/p99, tách chờ và xử lý | p99 xử lý < khoảng cách giữa 2 cửa sổ |
| RT3 | So sánh cách làm | Cùng 1 lần phát lại: (a) 1 luồng làm hết, chấm từng dòng DataFrame; (b) nhiều luồng, chấm từng dòng numpy; (c) nhiều luồng + gom lô; (d) mỗi chip 1 tiến trình | Bảng: sức xử lý, p99, CPU dùng. Đây là phần "kỹ thuật thời gian thực" để trình bày |
| RT4 | Hiệu ứng người quan sát | Cùng tập mẫu lành tính, có/không máy biên; PSI/KS trên `IAT`, `Rate`, CPU sar | PSI < 0,1 ở các đặc trưng chính |
| RT5 | TTD bằng giây | Mẫu Mirai của Quang: lúc báo động − lúc `strace ./exec`; thử xả cửa sổ thiếu sau X giây | Trung vị và p90 TTD; recall và FPR theo X |
| RT6 | Đường nhanh so với đường chậm | Theo Hash: kết luận pcap sống vs mô hình đầy đủ sau pha 2 | Tỉ lệ đồng ý, số ca lật lại |
| RT7 | Kiểm dữ liệu chưa thấy | Mẫu Mirai Quang mới chạy, cả lành tính và mã độc trong **cùng điều kiện** | Nếu recall vẫn cao thì pcap không chỉ học "đợt thu thập" (phản biện offline đã cảnh báo) |

RT7 quan trọng: offline, mô hình pcap tách Mirai/lành tính rất tốt (TPR 0,83 ở 10 cửa sổ đầu, ngưỡng chặt, FPR 0), nhưng
phản biện độc lập đã cảnh báo một phần có thể là khác biệt giữa 2 đợt thu thập của CIC. Dữ liệu Quang chạy lại trong
cùng điều kiện là cách kiểm tốt nhất.

## 9. Cần Quang chốt (giao diện)

1. **pcap**: máy biên đọc `tap0` bằng AF_PACKET (đọc thứ 2, song song với tshark) có được không, hay phải đọc dần
   `network.pcap`? tshark đang ghi pcapng hay pcap?
2. **Sự kiện lần chạy**: lấy mốc "bắt đầu chạy mẫu" và "kết thúc" ở đâu (dòng log worker như `Started strace`, hay
   `run.json`)? Hash của mẫu đang chạy trên mỗi chip lấy ở đâu?
3. **strace/sar**: giữ quy trình CIC (chỉ có sau pha 2) hay có làm chế độ thứ hai gửi log sống? Nếu có, gửi qua đâu.
4. **File log về đâu**: đường dẫn `~/sandbox_var/runs/<chip>/<sha256>/` có cố định không, có file "xong" để máy biên
   biết lúc nào đọc được không.
5. **Đồng hồ**: thời gian trong máy ảo (`strace -tt`) và thời gian của Ubuntu có lệch nhau không (NTP bị chặn vì mạng
   cô lập). Cần để tính TTD.
6. **CPU**: Ubuntu VM có bao nhiêu vCPU, chạy mấy QEMU cùng lúc, có chừa được 1 nhân cho máy biên không.
7. **`convert/`**: ai viết bộ tính đặc trưng pcap/strace. Đề xuất: nhóm Tâm viết **một lớp dùng chung** cho cả
   `convert/` và máy biên (mục 6.4).

## 10. Kế hoạch làm

| # | Việc | Phụ thuộc | Ra gì |
|---|---|---|---|
| 1 | Khung pipeline: các tầng, hàng đợi có giới hạn, log JSONL, nguồn phát lại parquet | Không | `src/realtime/` chạy được trên dataset |
| 2 | Mô hình pcap theo cửa sổ (Mirai/lành tính), xuất booster; bản Python thuần cho OpenWrt | Không | Mô hình + kiểm khớp |
| 3 | RT1–RT3 trên máy trạm bằng nguồn phát lại | 1, 2 | Bảng so sánh cách làm |
| 4 | Lớp tính đặc trưng pcap/strace dùng chung với `convert/` | Quang chốt công thức đối chiếu dataset | Một code, hai chỗ dùng |
| 5 | Nguồn sống (AF_PACKET / đọc dần pcap), sự kiện lần chạy | Quang trả lời mục 9 | Chạy trong Ubuntu sandbox |
| 6 | Đường chậm strace/sar sau pha 2 + so với đường nhanh | 4, 5 | RT6 |
| 7 | RT4, RT5, RT7 trên mẫu thật của Quang | 5 | Số liệu cho báo cáo T7 |

Bước 1–3 làm được ngay, không phải chờ ai.

## 11. Nguồn

- Repo: `emu/sandbox/README.md`, `emu/sandbox/worker/service/analysis.py` (nhánh `main`);
  `docs/research_notes/Phát hiện mã độc IoT bằng C/cic_sandbox_doi_chieu.md`; `emu/edge_openwrt/README.md`;
  `docs/200lab/system-design/spec.md` (R7, R11–R15); kết quả offline `outputs/results/offline/early/horizon_mirai.csv`
  và `docs/review/phan_bien_doc_lap_offline.md` (nhánh của PR #2).
- Số đo của tài liệu này: `src/realtime/bench_realtime.py`, `outputs/results/realtime/bench.json`.
- Mirsky, Y., Doitshman, T., Elovici, Y., Shabtai, A. (2018). *Kitsune: An Ensemble of Autoencoders for Online
  Network Intrusion Detection.* NDSS. https://arxiv.org/abs/1802.09089
- Welsh, M., Culler, D., Brewer, E. (2001). *SEDA: An Architecture for Well-Conditioned, Scalable Internet Services.*
  SOSP. (Kiến trúc nhiều tầng nối bằng hàng đợi, có kiểm soát quá tải.)
- Zaharia, M. và cộng sự (2013). *Discretized Streams: Fault-Tolerant Streaming Computation at Scale.* SOSP. (Gom lô
  nhỏ đổi trễ lấy thông lượng.) Tóm tắt bài giảng: https://www.cs.princeton.edu/courses/archive/spr19/cos518/docs/L12-streaming.pdf
- Python docs, *Python support for free threading*: https://docs.python.org/3.13/howto/free-threading-python.html ;
  PEP 779: https://peps.python.org/pep-0779/
- LightGBM Python package (gọi thư viện C qua `ctypes`): https://lightgbm.readthedocs.io/en/latest/_modules/lightgbm/basic.html
