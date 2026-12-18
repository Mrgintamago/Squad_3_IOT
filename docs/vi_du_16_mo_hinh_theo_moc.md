# Ví dụ phần trực tuyến: 16 mô hình theo mốc quan sát

Tiếp nối file `vi_du_tien_xu_ly_mau_mirai.md`. Dùng lại cùng một mẫu:
Hash `ab6c9f36…` (Mirai, MIPS, nằm trong tập huấn luyện), có 2.161 dòng strace và 51 dòng pcap.

Số liệu lấy từ code (`src/offline/exp_stream.py`, `src/realtime/stream_policy.py`, `src/config.py`), từ kết quả đã lưu (`outputs/results/offline/stream/horizon_val.csv`) và từ báo cáo A03 (mục 1.8, 2.2).

---

## 1. Vì sao không dùng luôn mô hình ngoại tuyến

Mô hình ngoại tuyến học trên **cả lần chạy**: mean, std và max được tính trên toàn bộ 2.161 dòng của mẫu.

Khi chạy thật (live), hệ thống phải quyết định **trong lúc mẫu đang chạy**, lúc mới nhận được vài dòng. Đặc trưng tính trên vài dòng **khác hẳn** đặc trưng tính trên cả lần chạy. Ví dụ với cột `socket` của mẫu này:

| Tính trên | socket_mean | socket_std | socket_max |
|---|---|---|---|
| Cả lần chạy (2.161 dòng) | 0,176 | 0,462 | 2 |
| Chỉ 1 dòng (dòng 120) | 1,000 | **0** | 1 |

Mô hình ngoại tuyến chưa bao giờ thấy một mẫu có std = 0 và mean = 1, nên nó đoán sai. Báo cáo (mục 2.2.1) ghi: áp mô hình học trên cả lần chạy lên 10 lời gọi đầu tiên thì **100% mẫu lành tính bị báo nhầm**.

**Cách giải quyết:** mỗi lượng dữ liệu đã nhận (mỗi **mốc quan sát**) có **một mô hình riêng**, học trên đúng lượng dữ liệu đó.

---

## 2. Mốc quan sát là gì

**Mốc quan sát = lượng dữ liệu đã nhận được của một nguồn tính tới lúc chấm.**

| Nguồn | Đơn vị của mốc | Các mốc | Số mô hình |
|---|---|---|---|
| strace | Số dòng (cửa sổ 20 lời gọi) đã nhận, tính **sau khi bỏ 100 lời gọi đầu** | 1, 2, 5, 10, 20, 50, 100, 200, 500, 1.000 | 10 |
| pcap | Số dòng (mỗi dòng = 10 gói tin) đã nhận | 1, 2, 5, 10, 20, 50 | 6 |
| sar | Không dùng | – | 0 |
| **Tổng** | | | **16** |

- Lưới mốc được đặt sẵn trong `src/config.py` (`PREFIX_STRACE_N`, `PREFIX_PCAP_N`) trước khi chạy thí nghiệm.
- Các mốc **dày ở đầu, thưa dần về sau** (1, 2, 5, 10, …) để những giây đầu có nhiều lần chấm.

### Vì sao bỏ 100 lời gọi đầu của strace (ký hiệu bo100)

- **Dấu vân tay khởi động:** chỉ riêng lời gọi thứ 2 đã tách được 99,3% mẫu Mirai khỏi mẫu lành tính. Đây là dấu vết của cách chương trình được biên dịch và khởi động, không phải hành vi mã độc. Bỏ 100 lời gọi đầu để mô hình không dựa vào dấu hiệu này.
- Cụ thể, code bỏ **119 dòng đầu** (`SKIP_ROWS = 100 + 20 − 1`). Dòng 120 là dòng đầu tiên mà cửa sổ 20 lời gọi nằm hẳn sau 100 lời gọi đầu (cửa sổ này chứa lời gọi #101 → #120).

### Vì sao không dùng sar (ký hiệu nosar)

- Đặc trưng sar đoán đúng **kiến trúc** 100% và đoán được **đợt thu thập**. Khi phát lại dữ liệu, mô hình sar báo động 99,8% mẫu Mirai ngay ở giây đầu tiên, tức là nó dựa vào dấu vết môi trường chứ không phải hành vi.

Cấu hình được chốt gọi là **bo100_nosar**: bài toán Mirai so với lành tính, dùng strace (sau bo100) và pcap, không dùng sar.

---

## 3. Ví dụ: cùng một mẫu, mỗi mốc cho ra một dòng đặc trưng khác nhau

### strace (sau bo100)

| Mốc N | Dòng được dùng | Lời gọi được bao phủ | socket_mean | socket_std | socket_max | read_mean |
|---|---|---|---|---|---|---|
| 1 | 120 | #101 → #120 | 1,000 | 0 | 1 | 5,00 |
| 2 | 120 → 121 | #101 → #121 | 1,000 | 0 | 1 | 5,00 |
| 5 | 120 → 124 | #101 → #124 | 1,000 | 0 | 1 | 5,00 |
| 10 | 120 → 129 | #101 → #129 | 1,300 | 0,458 | 2 | 4,90 |
| 20 | 120 → 139 | #101 → #139 | 1,600 | 0,490 | 2 | 3,20 |
| 50 | 120 → 169 | #101 → #169 | 0,780 | 0,807 | 2 | 4,46 |
| 100 | 120 → 219 | #101 → #219 | 0,590 | 0,694 | 2 | 4,59 |
| 200 | 120 → 319 | #101 → #319 | 0,395 | 0,599 | 2 | 6,25 |
| 500 | 120 → 619 | #101 → #619 | 0,238 | 0,545 | 2 | 4,51 |
| 1.000 | 120 → 1.119 | #101 → #1.119 | 0,197 | 0,465 | 2 | 2,26 |

Cách tính **giống hệt** phần ngoại tuyến (mean, std, max cho từng cột), chỉ khác ở chỗ **chỉ lấy N dòng đầu sau bo100**, không lấy cả 2.161 dòng.

- Ở mốc nhỏ, đặc trưng rất khác giá trị của cả lần chạy (socket_mean = 1,0 so với 0,176).
- Mốc càng lớn thì càng gần giá trị của cả lần chạy.

Mỗi mốc có **399 đặc trưng strace** (133 tên lời gọi × 3).

### pcap

| Mốc N | Dòng được dùng | Telnet_mean | Telnet_std | Telnet_max | Tot size_mean |
|---|---|---|---|---|---|
| 1 | 1 | 0,200 | 0 | 0,2 | 63,6 |
| 2 | 1 → 2 | 0,400 | 0,200 | 0,6 | 63,0 |
| 5 | 1 → 5 | 0,240 | 0,186 | 0,6 | 144,3 |
| 10 | 1 → 10 | 0,250 | 0,163 | 0,6 | 140,7 |
| 20 | 1 → 20 | 0,170 | 0,149 | 0,6 | 184,3 |
| 50 | 1 → 50 | 0,086 | 0,125 | 0,6 | 226,2 |

Mỗi mốc có **117 đặc trưng pcap** (39 cột × 3). pcap không bỏ dòng đầu.

**Mẫu ngắn hơn mốc:** dùng toàn bộ dữ liệu mẫu có. Ví dụ mẫu chỉ có 30 dòng pcap thì ở mốc 50 dùng cả 30 dòng. Lúc chạy thật cũng làm như vậy: khi lần chạy kết thúc mà chưa tới mốc kế tiếp, hệ thống chấm thêm một lần bằng mô hình của mốc kế tiếp trên toàn bộ dữ liệu đã nhận.

---

## 4. Huấn luyện 16 mô hình

Với **mỗi mốc**, làm 3 bước:

1. **Tạo bảng huấn luyện của mốc đó:** mỗi mẫu trong tập huấn luyện thành 1 dòng, đặc trưng tính trên N dòng đầu như bảng ở mục 3. Mẫu `ab6c9f36…` góp 1 dòng vào bảng của **mỗi** mốc: 16 bảng, mỗi bảng có 1 dòng của nó.
2. **Huấn luyện một LightGBM** (150 cây, tốc độ học 0,2, `class_weight="balanced"`) cho bài toán Mirai so với lành tính.
3. **Kiểm tra trên tập kiểm định** cùng mốc.

Cùng một phép chia train/validation/test theo Hash như phần ngoại tuyến (mã `12c71c5d`).

| Nguồn | Số mẫu huấn luyện mỗi mốc | Số mẫu kiểm định | AUC trên tập kiểm định |
|---|---|---|---|
| pcap (6 mốc) | 10.682 (Benign 5.967 + Mirai 4.715) | 2.670 | 0,959 (mốc 1) → 0,994 (mốc 50) |
| strace (10 mốc) | 8.007 (chỉ các mẫu có hơn 119 dòng strace) | 1.997 | 0,999 (mốc 1) → 1,000 (mốc 1.000) |

(Strace có ít mẫu hơn vì mẫu nào có từ 119 dòng strace trở xuống thì không còn dữ liệu sau bo100.)

Tóm lại: **mô hình mốc N chỉ thấy dữ liệu dạng "N dòng đầu"**, nên khi chạy thật mới nhận N dòng thì dữ liệu đầu vào có cùng dạng với dữ liệu mô hình đã học.

---

## 5. Lúc chạy thật: chấm theo mốc

Khi một mẫu đang chạy, máy biên làm theo vòng lặp:

```
nhận dữ liệu → nguồn nào vừa đủ một mốc?
   → tính mean, std, max trên phần đã nhận
   → chấm bằng mô hình của đúng mốc đó → xác suất p
   → đổi p thành điểm hiếm π → nếu π ≤ α thì báo động
```

Ví dụ thật (Bảng 2.9 của báo cáo), lần chạy `mipsel-2-20261103052117`, một mẫu Mirai trên MIPSEL ngày 03/11:

| Thời điểm (s) | Nguồn và mốc | Mô hình dùng | π | Kết quả |
|---|---|---|---|---|
| 1,67 | pcap, mốc 1 | pcap-1 | 0,98190 | Không báo |
| 4,36 | pcap, mốc 2 | pcap-2 | 0,00067 | **Báo động** (π ≤ α = 0,00134) |
| 7,57 | strace, mốc 1 → 20 | strace-1 … strace-20 | 0,00086 | Đã báo trước đó |
| 8,42 – 29,69 | strace 50 → 1.000; pcap 5, 10 | | – | Tiếp tục chấm, ghi nhật ký |
| 68,38 – 86,65 | pcap 20, 50 | | – | Kết thúc các mốc |

Mẫu Mirai này bị phát hiện ở **giây 4,36**, khi mới nhận được 2 dòng pcap (20 gói tin).

---

## 6. Điểm hiếm π và ngưỡng α (ngắn gọn)

**Vấn đề:** 16 mô hình cho ra 16 thang xác suất khác nhau. Cùng một p = 0,9 có thể là "hiếm" ở mô hình này nhưng "thường gặp" ở mô hình kia. Ngoài ra, một lần chạy được chấm nhiều lần, mỗi lần chấm thêm là thêm một cơ hội báo nhầm.

**Cách làm:** đổi p thành **điểm hiếm π**, bằng cách so với điểm của các lần chạy lành tính trong tập kiểm định, chấm bằng **cùng mô hình của cùng mốc**:

```
π = (1 + b) / (1 + n)
n = số lần chạy lành tính dùng để so sánh
b = số lần chạy trong số đó có điểm ≥ p
```

- Ví dụ trong báo cáo: n = 4 lần chạy lành tính có điểm 0,1; 0,3; 0,7; 0,95. Lần chấm mới có p = 0,8, nên b = 1 và π = 2/5 = 0,4.
- π càng nhỏ thì p càng hiếm gặp ở dữ liệu lành tính. Đây là giá trị p thực nghiệm trong conformal prediction.
- Với pcap, n = 1.491 lần chạy lành tính, nên π nhỏ nhất = 1/1.492 ≈ 0,00067 (đúng giá trị π ở giây 4,36 trong ví dụ trên).

**Ngưỡng α chung cho cả 16 mô hình:** chọn trên tập kiểm định sao cho **không quá 1% lần chạy lành tính bị báo động** (xét mọi lần chấm của lần chạy đó). Kết quả: α = 2/1.492 ≈ 0,00134.

- Trên tập kiểm định: báo nhầm 10/1.491 lần chạy lành tính (0,67%), phát hiện 1.076/1.179 lần chạy Mirai (91,3%).
- Khi chạy thật ngày 03/11: phát hiện 36/37 Mirai, thời gian phát hiện trung vị 4,84 s, nhưng **báo nhầm 10/40 lần chạy lành tính (25%)**, trong đó 8 lần ở ARM.

## 6b. Bảng tính π theo từng mốc cho một mẫu (số thật)

Mẫu `0a12a110…` (Mirai, ARM, tập kiểm định). Mỗi dòng là một mô hình mốc, chấm mẫu này **một lần**.

- n = số mẫu lành tính của tập kiểm định mà mô hình đó chấm (pcap: 1.491; strace: 1.167).
- b = **đếm** trong n mẫu lành tính đó có bao nhiêu mẫu được **cùng mô hình** chấm p ≥ p của dòng.
- π = (1 + b) / (1 + n). Báo động nếu π ≤ α = 2/1.492 ≈ 0,00134.

| Mô hình | p (xác suất Mirai) | n | b | π = (1 + b)/(1 + n) | π ≤ 0,00134? |
|---|---|---|---|---|---|
| pcap-1 | 0,5943 | 1.491 | 98 | 99/1.492 = 0,06635 | Không |
| pcap-2 | 0,5711 | 1.491 | 94 | 95/1.492 = 0,06367 | Không |
| pcap-5 | 0,1613 | 1.491 | 185 | 186/1.492 = 0,12466 | Không |
| pcap-10 | 0,4728 | 1.491 | 52 | 53/1.492 = 0,03552 | Không |
| pcap-20 | 0,8057 | 1.491 | 11 | 12/1.492 = 0,00804 | Không |
| pcap-50 | 0,9996 | 1.491 | 0 | 1/1.492 = 0,00067 | **Có** |
| strace-1 | 0,9935 | 1.167 | 4 | 5/1.168 = 0,00428 | Không |
| strace-2 | 0,9997 | 1.167 | 0 | 1/1.168 = 0,00086 | **Có** |
| strace-5 → strace-1.000 (8 mô hình) | 0,99998 → 1,0000 | 1.167 | 0 | 1/1.168 = 0,00086 | **Có** |

### Làm tay hai dòng

**Dòng pcap-20** (p = 0,8057):
1. Lấy p của 1.491 mẫu lành tính do mô hình pcap-20 chấm, xếp giảm dần:
   `0,9936  0,9872  0,9655  0,9260  0,9217  0,8957  0,8657  0,8428  0,8341  0,8250  0,8147 | 0,7488  0,7237 …`
2. Đếm số giá trị ≥ 0,8057: có 11 giá trị (trước dấu `|`), nên b = 11.
3. π = (1 + 11)/(1 + 1.491) = 12/1.492 = 0,00804.
4. 0,00804 > 0,00134, nên **không báo động**. Có 11 mẫu lành tính bị chấm "giống Mirai" hơn mẫu này, nên chưa đủ hiếm.

**Dòng strace-2** (p = 0,99972):
1. p của 1.167 mẫu lành tính do mô hình strace-2 chấm, xếp giảm dần:
   `0,9991  0,9983  0,9956  0,9956  0,5721 …`
2. Giá trị lành tính cao nhất là 0,9991 < 0,99972, nên không có giá trị nào ≥ p và b = 0.
3. π = (1 + 0)/(1 + 1.167) = 1/1.168 = 0,00086, là giá trị nhỏ nhất có thể.
4. 0,00086 ≤ 0,00134, nên **báo động**.

Hệ thống báo động ở **lần chấm đầu tiên theo thời gian** có π ≤ α. Thứ tự các dòng trong bảng không phải thứ tự thời gian.

### So sánh: một mẫu lành tính (`41899346…`)

Mọi p đều rất nhỏ (≤ 0,0003), nên ở mọi mốc có hàng trăm mẫu lành tính khác cũng có điểm cao như vậy. π nhỏ nhất của mẫu này là **0,545** (ở pcap-2: b = 812, π = 813/1.492), lớn hơn α rất nhiều, nên **không báo động** ở mốc nào.

(Khi tính π cho chính một mẫu lành tính của tập kiểm định, mẫu đó được bỏ ra khỏi phép đếm. Ví dụ ở pcap-2: đếm được 813 mẫu, kể cả chính nó, nên b = 812.)

---

## 7. Tóm tắt một dòng

```
Mỗi mốc (strace 10 mốc sau bo100, pcap 6 mốc) = 1 bảng huấn luyện "N dòng đầu" = 1 LightGBM
→ 16 mô hình; lúc chạy thật, nguồn nào đủ mốc thì chấm bằng mô hình của mốc đó
→ đổi p thành π, báo động khi π ≤ α = 0,00134.
```

---

## Ghi chú khi trình bày

- Phần này do **Nguyễn Xuân Quang** phụ trách. Nếu bị hỏi, nói được ý chính ở mục 1–5 là đủ.
- Báo cáo mô tả mốc strace là "1, 2, 5, … lời gọi (tính sau 100 lời gọi đầu)". Trong code, mốc là **số dòng (cửa sổ) sau bo100**. Mỗi dòng mới thêm đúng 1 lời gọi, nhưng mốc 1 đã là một cửa sổ chứa 20 lời gọi (#101 → #120). Nói "mốc N = N cửa sổ đầu tiên sau 100 lời gọi đầu" là chính xác nhất.
