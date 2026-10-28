# Đợt thu dữ liệu INetSim 25–26/10/2026: trả lời câu hỏi phần cứng và dữ liệu

Đợt này chỉ thu dữ liệu để tối ưu phần cứng; dữ liệu để Tâm xử lý sau, chưa báo. Tất cả số liệu dưới đây được tính từ bản kéo về
`emu/sandbox/sandbox_pull/20261026_072450/` (không lên git) và `outputs/results/realtime/live_20261025_204040.jsonl`.
Chạy lại: `python -I -X utf8 analyze_batch.py`, `analyze_host.py`, `analyze_auc.py` trong thư mục này.

## Tóm tắt

- **Nút cổ chai là CPU, không phải đĩa hay mạng.** Lúc chạy mẫu thật, CPU của Ubuntu dùng trung bình 94 %; 40 % số lần đo
  không còn chút CPU rảnh nào; hàng đợi trung bình 7,3 tiến trình cho 4 nhân.
- **Bộ đọc realtime chiếm khoảng 1/3 lượng CPU đang dùng** (120 % so với 186 % của QEMU, thang 400 %). Ở ARM nó còn ăn nhiều
  hơn chính QEMU (160 % so với 149 %).
- **RAM là điểm nghẽn thứ hai:** RAM trống thấp nhất 142 MB, swap dùng tới 735 MB, có lúc ghi ra swap 15 MB/s.
- **Thông lượng:** 3 máy chạy được 57 lượt/giờ (thời gian thực tế khoảng 63 s mỗi lượt), một lượt trung vị khoảng 170–185 s.
  Hàng đợi còn 3.107 mẫu thật, ở tốc độ này mất khoảng **54 giờ**.
- **Đường truyền realtime về laptop không mất gì:** gửi 1.079.036 bản tin, rớt 0; laptop chấm mỗi dòng mất 1,2 ms (trung vị).
- **Không lượt mẫu thật nào hỏng máy IoT.** 2/180 lượt ARM hỏng `sar.out` (trang cuối toàn byte 0) nên không chuyển được thành
  bảng `features`.
- **Dữ liệu sandbox vẫn tự tách được lành tính / độc** khi chạy INetSim: AUC strace 1,00, pcap 0,98, sar 0,996 (sar lệch khi
  bỏ chip ARM ra kiểm: 0,77).
- **Có INetSim thì pcap gần dataset CIC hơn**, nhất là lành tính, nhưng mẫu thật vẫn chỉ bằng khoảng một nửa dataset.
  Lưu ý: hai đợt chạy **khác bộ hash** (0 hash chung), nên phần so sánh B1/B3 không tách được tác động của mạng khỏi tác động
  của việc đổi mẫu.

## Đợt chạy gồm những gì

| Pha (giờ Ubuntu) | Loại | ARM | MIPS | MIPSEL | x86 | Ghi chú |
|---|---|---|---|---|---|---|
| 25/10 20:41 → 22:26 | lành tính | 45 | 45 | 18 | **0** | `sandbox run` chết 22:26 theo phiên ssh đã rớt (đã sửa bằng tmux) |
| 25/10 23:31 → 23:37 | lành tính | 3 (+3 huỷ) | | | | Ctrl+C: lab lấy 45 bài **mới** mỗi chip, không bù chỗ thiếu |
| 25/10 23:37 → 26/10 02:47 | **mẫu thật** | 45 | 45 | 45 | 45 | **180/180 đạt** |
| 26/10 02:49 → 03:15 | lành tính bù | | | 24 | | |
| **Tổng đạt** | | 48 lành + 45 thật | 45 + 45 | 42 + 45 | **0** + 45 | |

**Còn thiếu:** 45 lành tính x86 và 3 lành tính MIPSEL dưới INetSim. Trước đó tôi báo nhầm là x86 đã xong 45: thật ra đợt bị
dừng khi đang chạy MIPSEL, chip x86 chưa tới lượt.

So sánh với **đợt đêm cô lập** (25/10 02:13 → 07:58): 45 lành + 45 thật mỗi chip, cùng 3 máy, 120 s, realtime đọc RAM.
Đợt đêm không ghi `host_usage` / `pidstat`, nên chỉ so được trên run.json.

---

## A. Phần cứng

### A1. Chạy 3 máy cùng lúc thì nghẽn ở đâu?

`host_usage` (vmstat 10 s) lúc chạy mẫu thật, 1.120 lần đo:

| | us | sy | id | wa | r (hàng đợi) | load 1 phút | RAM trống thấp nhất | swap dùng cao nhất | ghi ra swap cao nhất |
|---|---|---|---|---|---|---|---|---|---|
| Mẫu thật (cả 4 chip) | 79 % | 15 % | 6 % | 0 % | 7,3 | 7,9 | 142 MB | 735 MB | 15,5 MB/s |

- **CPU:** chỉ còn 6 % rảnh; 40 % số lần đo `id = 0`. Hàng đợi 7,3 > 4 nhân → tiến trình phải chờ CPU.
- **Đĩa:** `wa = 0` → không nghẽn đĩa.
- **RAM:** trống chỉ còn 142 MB, đã phải đẩy ra swap (các đợt MIPSEL và x86). Chưa tới mức thiếu hẳn nhưng là điểm nghẽn tiếp theo
  nếu tăng số máy.

`pidstat` (CPU theo từng tiến trình, 10 s một lần), lúc chạy mẫu thật, thang 400 % = 4 nhân:

| Nhóm | Cả 4 chip | ARM | MIPS | MIPSEL | x86 |
|---|---|---|---|---|---|
| QEMU (3 máy IoT) | **186 %** | 149 % | 199 % | 201 % | 192 % |
| Bộ đọc realtime (`realtime.py`) | **120 %** | **160 %** | 93 % | 107 % | 122 % |
| INetSim + dnsmasq | 4 % | 4 % | 4 % | 5 % | 3 % |
| Worker CIC (`server.py`) | 3 % | 5 % | 3 % | 3 % | 3 % |
| tshark | 0,7 % | | | | |
| Dịch vụ khác của Ubuntu (suricata, wazuh-dashboard, polkitd, gnome-shell, python3 khác…) | 9 % | | | | |
| **Tổng** | **324 %** | 329 % | 309 % | 327 % | 331 % |

**Kết luận A1:** máy đang hết CPU. Một phần ba lượng CPU dùng là của bộ đọc realtime, không phải của máy IoT. Riêng ARM thì
bộ đọc ăn nhiều hơn QEMU.

### A2. Mẫu thật có nặng máy hơn lành tính không?

| Pha | us | sy | id | hàng đợi | load 1 phút | QEMU (pidstat) | bộ đọc realtime |
|---|---|---|---|---|---|---|---|
| Lành tính (ARM, MIPS, MIPSEL, 20:42 → 22:26) | 70 % | 15 % | 15 % | 5,3 | 6,2 | chưa ghi | chưa ghi |
| Mẫu thật (cả 4 chip) | 79 % | 15 % | 6 % | 7,3 | 7,9 | 186 % | 120 % |
| Lành tính bù MIPSEL | 74 % | 18 % | 8 % | 6,9 | 6,9 | 152 % | 131 % |
| Mẫu thật MIPSEL | 79 % | 17 % | 4 % | 8,6 | 9,5 | 201 % | 107 % |

**Có.** Mẫu thật làm QEMU nặng hơn khoảng 30 % (MIPSEL: 201 % so với 152 %), CPU rảnh giảm từ 15 % xuống 6 %. Bộ đọc
realtime thì tốn gần như nhau ở cả hai loại. `pidstat` chỉ bật từ 23:30 nên lượt lành tính đầu không có số theo tiến trình.

### A3. Mỗi mẫu tốn bao lâu?

Thời gian một lượt (giây, trung vị / p90 / lớn nhất):

| | ARM | MIPS | MIPSEL | x86 |
|---|---|---|---|---|
| Mẫu thật | 169 / 195 / 250 | 178 / 205 / 216 | 184 / 220 / 355 | 180 / 202 / 210 |
| Lành tính | 155 / 187 / 232 | 171 / 177 / 211 | 188 / 236 / 242 | – |
| Đêm cô lập (mọi loại) | | | | trung vị 168 |

- Mỗi lượt gồm 120 s phân tích cố định, cộng khoảng 50–65 s khởi động máy IoT, lấy log từ đĩa ảo và dọn dẹp.
- Thông lượng với 3 máy: **mẫu thật 57 lượt/giờ** (180 lượt trong 3,15 giờ, khoảng 63 s mỗi lượt), lành tính 62 lượt/giờ. Mỗi chip
  45 mẫu thật mất 45–50 phút.
- Một đợt đủ 4 chip × (45 lành + 45 thật) = 360 lượt ≈ **6,3 giờ**.
- Hàng đợi còn: ARM 1.349, MIPS 530, MIPSEL 562, x86 666 = **3.107 mẫu thật ≈ 54 giờ** nếu giữ tốc độ này.

### A4. Máy nặng thì realtime có trễ không?

Trễ strace = lúc dòng strace tới máy biên trừ đi giờ trong strace (tính trên Ubuntu, đã gồm độ lệch đồng hồ máy IoT ~0,5 s):

| | ARM | MIPS | MIPSEL | x86 |
|---|---|---|---|---|
| Mẫu thật INetSim: trung vị các lượt / p99 trung vị / lớn nhất | 3,4 / 6,8 / 65 s | 1,7 / 4,8 / 114 s | 2,0 / 6,1 / 98 s | 2,0 / 4,1 / 111 s |
| Đêm cô lập: trung vị / p99 trung vị / lớn nhất | 2,2 / 5,7 / 87 s | 1,7 / 4,0 / 123 s | 1,8 / 4,4 / 124 s | 2,0 / 4,7 / 123 s |
| Dữ liệu đầu tiên tới sau khi mẫu chạy: strace / sar / pcap | 1,8 / **37** / 24 s | 1,6 / 3,2 / 4,8 s | 2,3 / 4,0 / 5,7 s | 2,0 / 3,8 / 11 s |

- Strace thường tới sau 2–3 s, đuôi 99 % dưới 7 s. Thỉnh thoảng có đợt trễ 1–2 phút (giá trị "lớn nhất"), gặp ở cả đợt đêm.
- **ARM chậm nhất:** trễ strace 3,4 s (đêm 2,2 s), đúng lúc bộ đọc ăn 160 % CPU. Sar ARM tới sau 37 s vì sar ARM là định dạng
  cũ (sysstat 11.6.0).
- 170/180 lượt mẫu thật có realtime đầy đủ (`complete`); 10 lượt thiếu (ARM 3, MIPS 3, MIPSEL 3, x86 1). 180/180 khớp
  `strace.log` thật (`verified`).

### A5. Truyền về laptop có mất gì không?

- Ubuntu gửi **1.079.036 bản tin**, **rớt 0**, 0 lỗi kết nối. 315/315 lượt có luồng gửi đi đều tới laptop.
- Laptop chấm mỗi dòng mất trung vị 1,2 ms, p99 22 ms, tối đa 93 ms → laptop không phải nút cổ chai.
- Đường hầm ssh được khởi động lại lúc 23:30 với keepalive 10 phút, không mất bản tin nào.
- Bộ nhận ước lượng lệch đồng hồ Ubuntu ↔ laptop lúc cuối đợt khoảng 9 ms.

### A6. Có lượt nào hỏng vì quá tải không?

| Loại hỏng | Mẫu thật (180) | Lành tính đợt này |
|---|---|---|
| Máy IoT bị phá (`guest_damaged`), lỗi pha 2 | 0 | 3, đều là 3 lượt ARM bị Ctrl+C huỷ |
| Mất đuôi `strace.log` (byte 0) | 0 | 0 (sửa chờ `SBX_SYNCED` từ 25/10 đã có tác dụng) |
| `sar.out` hỏng trang cuối → không vào `features` | **2** (ARM 0557a154…, 099a6ca4…) | 0 |
| Thiếu realtime summary | 0 | 0 |
| Realtime không đầy đủ (`complete = false`) | 10 | 0 |

`sar.out` hỏng **không liên quan tới quyền / owner**: file hỏng và file đọc được đều `wang:wang 644`. File hỏng có kích thước
đúng bội 4096 và đuôi là byte 0 (ví dụ 3.139 byte 0 ở trang cuối): trang cuối chưa ghi xuống đĩa thì máy IoT đã tắt. Đây cùng
cơ chế với lỗi strace trước đó; nhiều khả năng `sadc` trong máy IoT vẫn ghi tiếp sau dấu `SBX_SYNCED`. Chưa kiểm chứng.

**Liên quan tới cột `in_sar` của `hash_list.csv`** (dataset CIC không có sar cho hash đó): trong mọi lượt mẫu thật đã chạy (474
lượt), hash có `in_sar = 0` hỏng `sar.out` ở **4/11 lượt (36 %)**, còn hash có `in_sar = 1` chỉ hỏng **5/463 (1 %)**. Tức là
hash mà CIC mất sar thì ở sandbox của mình cũng hay mất sar: lỗi có vẻ đi theo mẫu, không chỉ do thời điểm tắt máy. Mới có 11
lượt `in_sar = 0` nên đây mới là dấu hiệu, chưa phải kết luận.
`in_sar = 0` **không phải nguyên nhân của nhãn Unknown**: Unknown đi với `in_strace = 0` (2.647/2.647 hash Unknown không có
strace; chỉ 84 trong số đó thiếu cả sar). `in_sar = 0` có 688 hash: Benign 355, Mirai 234, Unknown 84, Gafgyt 9, DarkNexus 6.

Sự cố không phải do quá tải máy IoT nhưng do quá tải Ubuntu: ssh của lab rớt lúc load 15 (22:10), kéo theo `sandbox run`
chết lúc 22:26. Đã sửa: lab chạy `sandbox run` trong tmux và đặt `ServerAliveCountMax=40`.

### A7. Bật INetSim có làm máy nặng hơn chạy cô lập không?

- **Chi phí trực tiếp nhỏ:** INetSim + dnsmasq chỉ tốn khoảng 4 % (thang 400 %).
- Thời gian một lượt: trung vị 170–185 s (INetSim) so với 168 s (cô lập), dài hơn khoảng 5 %.
- Trễ realtime gần như nhau, trừ ARM (xem A4).
- **Không so được CPU / RAM của cả máy** vì đợt đêm không ghi `host_usage`.

---

## B. Dữ liệu (cho Tâm, chưa báo)

> **Lưu ý chung:** đợt INetSim và đợt đêm cô lập dùng **hai bộ hash khác nhau hoàn toàn** (0/45 hash chung ở mỗi chip): mẫu thật
> được chọn tiếp từ hàng đợi, không lặp lại hash đã chạy. Ví dụ ARM: đêm là 45 mẫu ngoài Mirai (DarkNexus 34…), đợt INetSim là
> 39 Mirai + 4 DarkNexus. Vì vậy mọi chênh lệch trong B1 và B3 là **mạng + đổi mẫu**, chưa tách riêng được tác động của mạng.

### B1. Có INetSim thì pcap gần dataset CIC hơn không?

Số cửa sổ pcap mỗi lượt (trung vị). Dataset CIC lấy theo bảng so sánh ngày 25/10 (worklog):

| | ARM | MIPS | MIPSEL | x86 |
|---|---|---|---|---|
| Mẫu thật · INetSim | 17 | 170 | 137 | 49 |
| Mẫu thật · cô lập | 7 | 140 | 67 | 27 |
| Mẫu thật · dataset CIC | 31 | 353 | 344 | 169 |
| Lành tính · INetSim | 15,5 | 27 | 28 | – |
| Lành tính · cô lập | 8 | 17 | 17 | 15 |
| Lành tính · dataset CIC | 26–37 (cả 4 chip) | | | |

**Gần hơn.** Lành tính MIPS / MIPSEL đã vào khoảng của dataset; ARM lành tính vẫn thấp. Mẫu thật tăng 1,2–2 lần nhưng vẫn chỉ
bằng 30–55 % dataset. Số dòng sar không đổi (118–119 dòng/lượt, khớp dataset).

### B2. Dữ liệu sandbox còn tự tách được lành / độc khi có INetSim không?

Gộp đặc trưng theo lượt (trung bình các cửa sổ, **không** dùng số cửa sổ để tránh học độ dài lượt), RandomForest 300 cây, AUC:

| Nguồn | Đợt | 5-fold | Bỏ ARM ra kiểm | Bỏ MIPS | Bỏ MIPSEL | Bỏ x86 |
|---|---|---|---|---|---|---|
| strace | INetSim (135 lành / 178 thật) | 1,000 | 1,000 | 1,000 | 1,000 | – |
| strace | Cô lập (180 / 175) | 1,000 | 1,000 | 1,000 | 1,000 | 1,000 |
| sar | INetSim | 0,996 | **0,765** | 0,998 | 0,995 | – |
| sar | Cô lập | 1,000 | **0,506** | 1,000 | 1,000 | 1,000 |
| pcap | INetSim | 0,984 | 0,962 | 1,000 | 0,999 | – |
| pcap | Cô lập | 0,996 | 0,915 | 1,000 | 0,998 | 0,993 |

- **Vẫn tách được**, gần như tuyệt đối. Cột "bỏ x86" để trống vì đợt INetSim chưa có lành tính x86.
- sar không tổng quát sang ARM (định dạng sysstat 11.6.0 khác 3 chip còn lại).
- **Cẩn thận khi đọc AUC 1,0:** lành tính và mẫu thật chạy ở **hai khung giờ khác nhau với tải máy khác nhau** (A2). sar đo cả máy
  IoT nên có thể học được "tải lúc chạy" thay vì hành vi. strace 1,0 có thể chỉ phản ánh chương trình lành tính do LLM viết khác
  hẳn mã độc. Muốn chắc phải trộn lành và thật trong cùng một lượt (`--with-benign`).

### B3. Có mạng giả thì mẫu thật làm nhiều việc hơn không?

Trung vị mỗi lượt mẫu thật (đếm thô trong `strace.log`):

| | ARM | MIPS | MIPSEL | x86 |
|---|---|---|---|---|
| Tổng syscall · INetSim / cô lập | 34 / 330 | 2.598 / 3.893 | 2.136 / 2.394 | 695 / 575 |
| `connect` · INetSim / cô lập | 2 / 3 | **79 / 11** | **32 / 11** | 15 / 8 |
| `socket` · INetSim / cô lập | 4 / 4 | 81 / 12 | 39 / 12 | 17 / 10 |
| `sendto` · INetSim / cô lập | 0 / 0 | 384 / 902 | 287 / 27 | 128 / 160 |
| Gói pcap · INetSim / cô lập | 177 / 76 | 1.693 / 1.395 | 1.368 / 668 | 481 / 265 |

- Với INetSim, mẫu MIPS / MIPSEL / x86 mở kết nối nhiều hơn 2–7 lần và có nhiều gói mạng hơn.
- ARM: 24/45 lượt có dưới 40 syscall (mẫu thoát sớm). Nhiều khả năng do bộ mẫu khác (Mirai thay vì DarkNexus), chưa xác định.
- **Chưa kết luận được là do mạng**, vì khác bộ hash (xem lưu ý chung). Muốn tách: chạy lại **cùng 45 hash mỗi chip** ở cả hai
  điều kiện (chỉ đếm như bảng trên, không phân tích hành vi từng mẫu).

---

## Đề xuất (chưa chốt)

1. **Giảm CPU của bộ đọc realtime trước khi nghĩ tới nâng phần cứng.** Nó chiếm khoảng 1/3 CPU đang dùng. Cách rẻ để thử: quét
   1 s thay vì 0,5 s, hoặc tắt realtime khi chỉ thu dữ liệu offline với số lượng lớn (realtime chỉ bật khi demo).
2. **Tắt các dịch vụ không thuộc sandbox trên Ubuntu** (suricata, wazuh-dashboard, giao diện gnome…): khoảng 9 % CPU, và
   giải phóng RAM (RAM trống chỉ còn 142 MB, đã dùng swap).
3. **Đo nhanh trước khi chạy 54 giờ còn lại:** một đợt ngắn (vd 10 mẫu/chip) với 2 / 3 / 4 máy, realtime bật và tắt, để biết
   cấu hình nào cho nhiều lượt/giờ nhất mà không tăng lượt hỏng.
4. **Bù dữ liệu đợt INetSim:** 45 lành tính x86 + 3 lành tính MIPSEL (`sandbox run x86 --benign --limit 45 --inetsim --realtime`;
   tên chip đứng **trước** `--realtime`).
5. Nếu cần trả lời B1/B3 cho chắc: chạy cùng bộ hash ở cả cô lập và INetSim.
6. `sar.out` hỏng trang cuối (2/180): xem `sadc` có còn ghi sau `SBX_SYNCED` không; có thể dừng `sadc` trước khi `sync`.
