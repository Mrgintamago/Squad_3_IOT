# So với dataset qua mọi lần chạy 27/10: quyết định nào cải thiện chỉ số nào

20 hash (10 ARM + 10 MIPS), mã độc, so với dataset CIC **cùng hash**. Mọi lần chạy tính lại cùng một cách
(`responder_20261027/numbers_table.py`, danh sách lần chạy `runs_20261027.txt`): KS-D trung bình từng bảng (0 = trùng
dataset; 15 syscall nhiều nhất / 13 cột sar / 18 cột pcap) và % lệch các chỉ số chính.
Mốc để đọc: **nhiễu chạy lại** (cùng cấu hình chạy lại) KS-D strace / sar / pcap ≈ ARM 0,011 / 0,056 / 0,038, MIPS
0,030 / 0,137 / 0,053 — chênh nhỏ hơn mức này giữa 2 lần chạy là chưa phải cải thiện thật.

> **28/10 (D16): bỏ hash test của mô hình** (`split_offline.json`) khỏi mọi phân tích: mục 2e và bảng mục 3 đã tính lại
> (ARM 7, MIPS 10, MIPSEL 7, x86 9 hash / lần chạy 27/10; bộ 160: 132 / 160 hash). Số trong mục 1–2d là bản cũ, còn tính
> cả hash test; kết luận không đổi — tính lại: ARM K‴ 0,026 / 0,118 / 0,196 vs SYN-ACK 1 % 0,026 / 0,118 / 0,212; MIPSEL
> RST 3 % strace 0,011 (tốt nhất); x86 ICMP 15 % 0,014 / 0,299 / 0,224 (tốt nhất); MIPS không có hash test (số giữ nguyên).

## 1. Quyết định → tác động (KS-D strace / sar / pcap)

| # | Quyết định (lần chạy) | ARM trước → sau | MIPS trước → sau | Kết luận |
|---|---|---|---|---|
| 1 | Mạng im lặng thay cô lập (R2 vs R1, ARM) | 0,027 / 0,149 / 0,318 → 0,017 / 0,145 / 0,295 | — | Gần như như nhau: không trả lời gì thì im lặng ≈ cô lập |
| 2 | Ít máy hơn (R3 1 máy vs R1 3 máy, MIPS) | — | 0,062 / 0,345 / 0,262 → 0,025 / 0,276 / 0,277 | strace, sar tốt lên rõ (tải máy chủ); sau đó 2 vs 3 máy chưa phân biệt được (nhiễu) |
| 3 | QEMU 8.2 → 6.2 (A vs R1) | 0,017 / 0,145 / 0,295 → 0,024 / 0,144 / 0,315 | 0,062 / 0,345 / 0,262 → 0,046 / 0,299 / 0,264 | Nhỏ: MIPS sar tốt hơn ~13 %, còn lại trong nhiễu |
| 4 | Thêm responder theo số gói nhận của sar (K) | → 0,047 / 0,194 / 0,310 | → 0,116 / 0,346 / 0,300 | **Xấu đi cả 3 bảng**: trả lời quá tay, mã độc gửi ít đi (`sendto` −64 … −82 %) |
| 5 | Hạ tỉ lệ theo `recvfrom` (K′) | → 0,048 / 0,182 / 0,247 | → 0,101 / 0,373 / 0,232 | **pcap tốt lên** (RST / ACK gần dataset hơn); strace vẫn xấu |
| 6a | MIPS: trả DNS đủ (K″) | — | → **0,018 / 0,244 / 0,248** | **Cải thiện lớn nhất của MIPS**: strace, sar về tốt nhất trong ngày (`sendto` −56 → +3 %) |
| 6b | ARM: SYN-ACK 11 → 2 % (K″) | → **0,031 / 0,114 / 0,189** | — | **Cải thiện lớn nhất của ARM**: cả 3 bảng tốt lên |
| 7 | ARM: RST 11 → 5 % (K‴) | → 0,030 / 0,119 / 0,186 | — | KS-D như cũ; cờ RST khớp đúng dataset (4,9 vs 5,2 %) |
| 8 | Chạy lại y nguyên 2 lần (Lặp 1, 2) | 0,029–0,032 / 0,108–0,119 / 0,175–0,186 | 0,018–0,062 / 0,232–0,280 / 0,230–0,248 | Cho mức nhiễu; MIPS Lặp 1 có hash `ed6baf48` hỏng log (kéo strace lên 0,062) |
| 9 | MIPS: ICMP unreachable 0,3 → 5 % (K⁗) | — | → 0,028 / 0,245 / **0,212** | pcap tốt nhất ngày (ICMP 0,2 → 2,9 %, dataset 7,3 %); strace / sar không đổi |

## 2. Đầu ngày → bây giờ

| Chip | Bảng | Đầu ngày (R1) | Bây giờ (TB cấu hình chốt) | Thay đổi |
|---|---|---|---|---|
| ARM | strace | 0,017 | 0,030 | **Xấu hơn chút** — vẫn trong nhiễu nền dataset (hash khác); đổi lại pcap / sar tốt lên: responder làm ARM mở thêm kết nối (`socket` ×3, `recvfrom` ×3) |
| ARM | sar | 0,145 | 0,114 | Tốt hơn 21 % (gói nhận −98 % → −54 %) |
| ARM | pcap | 0,295 | 0,179 | **Tốt hơn 39 %** (RST / ACK / ICMP từ 0 → gần dataset) |
| MIPS | strace | 0,062 | 0,039 (K⁗ 0,028) | **Tốt hơn 37–55 %**, ≈ nhiễu chạy lại |
| MIPS | sar | 0,345 | 0,252 | Tốt hơn 27 % (tiến trình mới −50 → −29 %) |
| MIPS | pcap | 0,262 | 0,240 → K⁗ **0,212** | Tốt hơn 19 % (RST / ACK / ICMP từ 0 lên) |

Còn lệch lớn nhất: **gói nhận ở card mạng ngoài** (ARM −54 %, MIPS −94 %), **số cửa sổ pcap** (−26 … −55 %), ICMP MIPS
(2,9 vs 7,3 %), `recvfrom` ×2–4. Đều là phía Internet gửi về.

## 2b. MIPSEL, x86: lần chạy đầu (19:12–19:36, 10 hash / chip từ bộ 300, tỉ lệ responder suy theo MIPS / ARM)

| Chip | KS-D strace / sar / pcap | So từng hash | Nhận xét |
|---|---|---|---|
| MIPSEL | **0,024 / 0,237 / 0,192** | strace khớp tới từng hash (vd 17.936 vs 18.010; 10 vs 10; 333 vs 325) | Lần đầu đã tốt như MIPS sau cả ngày chỉnh; `recvfrom` ×5,7, ICMP 1,5 vs 4,2 %, gói nhận −94 % như MIPS |
| x86 | 0,040 / 0,336 / 0,253 | **Mọi hash hoạt động chỉ ~½ dataset** (strace cửa sổ, `sendto` 7,5–9,5k vs 17–20k) | Chậm đều mọi hash → tốc độ máy IoT x86, không phải mạng (`recvfrom` −18 %, RST 13,8 vs 15,5 %); máy chủ bận 39 %, steal 0 → thử 1 máy x86; ICMP 0,6 vs 11,1 % → tăng `unreach` sau |

## 2c. Đợt 1 (20:01–21:11, cả 4 chip, mỗi chip 1 thay đổi)

| Chip | Thay đổi | KS-D strace / sar / pcap trước → sau | Được | Mất |
|---|---|---|---|---|
| ARM | SYN-ACK 2 % → 0,5 % | 0,030 / 0,119 / 0,186 → 0,031 / 0,174 / 0,198 | ACK 18,5 → 7,3 % (dataset 8,1); `recvfrom` +214 → −4 % | Ít phiên Telnet → mã độc làm ít việc: strace cửa sổ −8 → −39 %, `sendto` −30 → −54 %, sar xấu đi |
| MIPS | ICMP 5 % → 12 % | 0,028 / 0,245 / 0,212 → 0,054 / 0,290 / 0,201 | ICMP 2,9 → 5,5 % (dataset 7,3); pcap tốt nhất | strace / sar nhích lên nhưng trong khoảng nhiễu chạy lại MIPS |
| MIPSEL | RST 4,8 % → 1,5 % | 0,024 / 0,237 / 0,192 → 0,027 / 0,261 / 0,185 | `recvfrom` ×5,7 → ×2,8 | Cờ RST 4,6 → 1,6 %, ACK 6,2 → 2,5 % — thấp hơn dataset (5,2 / 5,1) |
| x86 | 1 máy thay 3 | 0,040 / 0,336 / 0,253 → **0,017** / 0,296 / 0,260 | strace tốt hẳn; `sendto` −55 → −40 % | Vẫn ~60–75 % dataset; ICMP 0,8 vs 11,1 % chưa chỉnh |

Rút ra: x86 chậm là do tốc độ máy IoT (1 máy giúp rõ, chưa đủ). ARM / MIPSEL: bớt trả lời thì `recvfrom` khớp hơn nhưng
mã độc làm ít việc đi hoặc cờ RST / ACK tụt dưới dataset → giá trị nằm giữa (ARM SYN-ACK ~1 %, MIPSEL RST ~3 %). MIPS ICMP
12 % đúng hướng. Mặc định repo giữ cấu hình chốt trước đợt 1 cho tới khi chạy lại xác nhận.

## 2d. Đợt 2 (22:47–23:50, cả 4 chip, mỗi chip 1 thay đổi)

| Chip | Thay đổi | KS-D strace / sar / pcap trước → sau | Được | Mất |
|---|---|---|---|---|
| ARM | SYN-ACK 0,5 % → 1 % | 0,031 / 0,174 / 0,198 → 0,030 / 0,122 / 0,198 | So với đợt 1: strace cửa sổ −39 → −7 %, sar trở lại. So với K‴ (2 %): ACK 18,5 → 11,3 % (dataset 8,1), `recvfrom` +214 → +135 % | pcap 0,198, cao hơn khoảng lặp lại của K‴ (0,175–0,186); gói nhận −71 % (K‴ −51 … −58 %); mô hình mirai gọi Mirai trên pcap 92 % (K‴ 97 %) |
| MIPS | Chạy lại y nguyên đợt 1 (ICMP 12 %) | 0,054 / 0,290 / 0,201 → 0,053 / 0,272 / 0,195 | Lặp lại được: ICMP 5,1–5,5 % (dataset 7,3), pcap 0,195–0,201 (K⁗ 0,212) | strace cửa sổ −17 … −20 % ở cả 2 lần (K⁗ −1 %). Mọi chênh với K⁗ đều nằm trong nhiễu chạy lại MIPS (0,030 / 0,137 / 0,053) |
| MIPSEL | RST 1,5 % → 3 % | 0,027 / 0,261 / 0,185 → **0,017** / 0,246 / 0,192 | strace tốt nhất MIPSEL; RST 3,1 %, ACK 4,2 % (dataset 5,2 / 5,1); `recvfrom` +248 % (nằm giữa +469 và +175) | — |
| x86 (1 máy) | ICMP 2 % → 15 % | 0,017 / 0,296 / 0,260 → **0,014** / 0,303 / **0,233** | ICMP 0,8 → 4,9 % (dataset 11,1); pcap tốt nhất x86 | Mô hình mirai: pcap 80 → 75 %, sar 84 → 91 % (7 hash, chênh 1 hash) |

Rút ra: ARM giữ SYN-ACK 2 % (K‴), vì 1 % làm cờ ACK khớp hơn nhưng pcap và mức mô hình nhận Mirai tụt. MIPS ICMP 12 %
so với 5 % chưa phân định được: mọi chênh đều trong nhiễu. MIPSEL RST 3 % và x86 ICMP 15 % là ứng viên tốt (x86 ICMP vẫn
chỉ bằng ½ dataset). Mặc định repo chưa đổi. Mọi khác biệt giờ cỡ nhiễu của 10 hash, nên bước sau là xác nhận trên bộ
lớn hơn, phân tầng (`set300_20261027/`, chờ duyệt), không chỉnh tiếp trên 10 hash.

Mô hình E9 chấm cả đợt 2 (`model_scoring_20261027/`): malfam đoán cùng họ như các lần trước (malfam không có lớp Benign
nên không đo được "nhận ra mã độc"); mirai gọi Mirai trên sandbox strace 100 %, sar 81–100 %, pcap 82–96 % (dataset 100 %; chấm lại 28/10 bỏ hash test, D16).

## 2e. Bộ 160 (28/10 00:32–04:34, 40 hash / chip phân tầng, cấu hình tốt nhất mỗi chip)

Hash: `set300_20261027/hashes160.txt` (`pick_subset.py`: tỉ lệ họ như bộ 300 — Mirai 38, DarkNexus 1, họ còn lại 1 / chip).
Cấu hình: ARM K‴ (SYN-ACK 2 %), MIPS K⁗ (ICMP 5 %), MIPSEL RST 3 %, x86 ICMP 15 % 1 máy. 160 / 160 đạt.
Số đầy đủ: `responder_20261027/numbers_table_set160.md`, `dist_set160.md`, `direction_set160.md` (`index_set160.jsonl` để phân tích lại).

| Chip | KS-D strace / sar / pcap, bỏ hash test | Cùng hash với đợt 2 (bỏ test): bộ 160 vs đợt 2 | Còn lệch (sandbox / dataset) |
|---|---|---|---|
| ARM (31 hash) | 0,126 / 0,113 / 0,173 — bỏ `043794c7`: **0,030 / 0,108 / 0,179** | 0,026 / 0,140 / 0,212 vs K‴ 0,025–0,027 / 0,113–0,119 / 0,186–0,196 (5 hash) | ACK 21,8 / 6,6 %, `recvfrom` +142 % |
| MIPS (37) | 0,038 / 0,243 / 0,191 | 0,048 / 0,276 / 0,197 vs 0,053 / 0,272 / 0,195 | gói nhận sar −93 %, RST 3,3 / 7,0 %, ICMP 3,4 / 6,1 % |
| MIPSEL (31) | 0,022 / 0,251 / 0,196 | 0,016 / 0,276 / 0,187 vs 0,011 / 0,266 / 0,188 | gói nhận sar −93 %, ICMP 2,3 / 6,6 %, RST 3,2 / 8,2 % |
| x86 1 máy (33) | **0,015** / 0,216 / 0,199 | 0,024 / 0,292 / 0,222 vs 0,014 / 0,299 / 0,224 | gói nhận sar −88 %, cửa sổ pcap −62 % |

- Trên hash chung, mọi chênh với đợt 2 nằm trong nhiễu chạy lại → cấu hình tốt nhất mỗi chip lặp lại được trên bộ lớn hơn.
- ARM `043794c7` (Mirai): 78.115 cửa sổ strace, dataset 4.996 (gấp 15,6), `close` phình theo; 1 lượt duy nhất, chưa biết lặp
  lại không. Các hash ARM khác 0,3–1,1 lần dataset.
- Lệch lớn nhất còn lại giống nhau ở cả 4 chip: sar gói nhận (MIPS dataset 17,5 gói/s, sandbox 1,2) và số cửa sổ pcap
  (−40 … −61 %), trong khi `recvfrom` lại cao hơn dataset. Dataset nhận nhiều gói mà không phải trả lời TCP cho máy IoT
  (đã ghi ở K′) → chỉnh tỉ lệ responder không lấp được khoảng này. **28/10: nguồn đã tìm ra** — gói của các máy IoT
  khác chạy cùng lúc ở CIC (chung mạng lớp 2, cùng MAC mặc định), tới máy nhưng không giao lên: `inbound_packets_20261028/`.
- Ứng viên lượt sau (mỗi chip 1 thứ): MIPSEL ICMP 5 → 12 % (như MIPS đợt 1); ARM SYN-ACK 2 → 1 % trên bộ 160 (ACK cao gấp
  3,3 dataset); MIPS, x86 giữ nguyên.

Mô hình E9 (`model_scoring_20261027/score_e9_set160*.md`, bỏ 28 hash test — D16): mirai gọi Mirai ở tầm cuối 94–100 %
(dataset 97–100 %), mọi tầm strace 100 %, sar 85–100 %, pcap 78–89 % (dataset 94–100 %).

## 3. Số đầy đủ từng lần chạy (bỏ hash test — D16; `responder_20261027/numbers_table_20261027.md`)


### ARM

KS-D TB (0 = trùng dataset):

| # | Lần chạy | Đổi gì | hash | strace | sar | pcap |
|---|---|---|---|---|---|---|
| 1 | R1 | Bỏ INetSim → mạng im lặng; 2 máy / 60 s; QEMU 8.2 | 7 | 0.013 | 0.144 | 0.316 |
| 2 | R2 | Đối chiếu: cô lập (không ai trả lời gì) | 7 | 0.014 | 0.157 | 0.343 |
| 3 | A | QEMU 8.2 → 6.2 | 7 | 0.018 | 0.141 | 0.331 |
| 4 | K | + responder theo sar (RST 45 %, SYN-ACK 45 % đích) + tshark 3.6 | 7 | 0.042 | 0.189 | 0.311 |
| 5 | K′ | Hạ theo `recvfrom`: RST / SYN-ACK 11 % | 7 | 0.046 | 0.178 | 0.249 |
| 6 | K″ | SYN-ACK 11 % → 2 % | 7 | 0.025 | 0.114 | 0.193 |
| 7 | K‴ (chốt) | RST 11 % → 5 % | 7 | 0.026 | 0.118 | 0.196 |
| 8 | Lặp 1 | Chạy lại y nguyên K‴ | 7 | 0.025 | 0.113 | 0.186 |
| 9 | Lặp 2 | Chạy lại y nguyên K‴ | 7 | 0.027 | 0.119 | 0.190 |
| 10 | Đợt 1 | SYN-ACK 2 % → 0,5 % đích | 7 | 0.032 | 0.166 | 0.207 |
| 11 | Đợt 2 | SYN-ACK 0,5 % → 1 % đích (giữa 2 % và 0,5 %) | 7 | 0.026 | 0.118 | 0.212 |

Chỉ số chính, lệch so với dataset (cờ pcap: % cửa sổ sandbox / dataset):

| # | Lần chạy | strace cửa sổ | `sendto` | `recvfrom` | sar nhận | sar gửi | sar tiến trình | pcap cửa sổ | RST | ACK | ICMP |
|---|---|---|---|---|---|---|---|---|---|---|---|
| 1 | R1 | +7 % | +6 % | -78 % | -98 % | +5 % | +1 % | -35 % | 0.0 / 6.2 | 0.0 / 8.8 | 0.0 / 5.6 |
| 2 | R2 | +7 % | +7 % | -82 % | -100 % | +5 % | +3 % | -36 % | 0.0 / 6.2 | 0.0 / 8.8 | 0.0 / 5.6 |
| 3 | A | -0 % | -6 % | -80 % | -99 % | -4 % | -5 % | -43 % | 0.0 / 6.2 | 0.0 / 8.8 | 0.0 / 5.6 |
| 4 | K | -35 % | -79 % | +378 % | -35 % | -58 % | -33 % | -58 % | 26.0 / 6.2 | 46.2 / 8.8 | 1.5 / 5.6 |
| 5 | K′ | -38 % | -70 % | +264 % | -62 % | -56 % | -32 % | -64 % | 11.2 / 6.2 | 32.5 / 8.8 | 2.4 / 5.6 |
| 6 | K″ | -5 % | -21 % | +512 % | -48 % | -13 % | +5 % | -33 % | 8.9 / 6.2 | 21.8 / 8.8 | 2.9 / 5.6 |
| 7 | K‴ (chốt) | -4 % | -26 % | +300 % | -62 % | -18 % | -4 % | -40 % | 5.1 / 6.2 | 17.3 / 8.8 | 3.4 / 5.6 |
| 8 | Lặp 1 | -3 % | -24 % | +363 % | -58 % | -15 % | +2 % | -37 % | 5.4 / 6.2 | 19.2 / 8.8 | 3.0 / 5.6 |
| 9 | Lặp 2 | +8 % | -10 % | +382 % | -56 % | -2 % | +11 % | -29 % | 5.3 / 6.2 | 17.3 / 8.8 | 3.0 / 5.6 |
| 10 | Đợt 1 | -37 % | -53 % | +3 % | -88 % | -50 % | -34 % | -67 % | 3.9 / 6.2 | 5.9 / 8.8 | 3.9 / 5.6 |
| 11 | Đợt 2 | -4 % | -20 % | +229 % | -73 % | -16 % | -5 % | -42 % | 5.0 / 6.2 | 10.8 / 8.8 | 3.6 / 5.6 |

### MIPS

KS-D TB (0 = trùng dataset):

| # | Lần chạy | Đổi gì | hash | strace | sar | pcap |
|---|---|---|---|---|---|---|
| 1 | R1 | Bỏ INetSim → mạng im lặng; 3 máy / 25 s; QEMU 8.2 | 10 | 0.062 | 0.345 | 0.262 |
| 2 | R3 | Đối chiếu: 1 máy | 10 | 0.025 | 0.276 | 0.277 |
| 3 | A | QEMU 8.2 → 6.2 (3 máy) | 10 | 0.046 | 0.299 | 0.264 |
| 4 | K | + responder theo sar (RST 55 % đích, bỏ 72 % DNS) + tshark 3.6 | 10 | 0.116 | 0.346 | 0.300 |
| 5 | K′ | Hạ theo `recvfrom`: RST 4,4 % | 10 | 0.101 | 0.373 | 0.232 |
| 6 | K″ (chốt) | Trả DNS đủ (bỏ 72 % → 0) | 10 | 0.018 | 0.244 | 0.248 |
| 7 | K‴ | Đối chiếu: 2 máy thay 3 | 10 | 0.028 | 0.250 | 0.239 |
| 8 | Lặp 1 | Chạy lại y nguyên K″ | 10 | 0.062 | 0.280 | 0.230 |
| 9 | Lặp 2 | Chạy lại y nguyên K″ | 10 | 0.037 | 0.232 | 0.242 |
| 10 | K⁗ | ICMP unreachable 0,3 % → 5 % đích | 10 | 0.028 | 0.245 | 0.212 |
| 11 | Đợt 1 | ICMP unreachable 5 % → 12 % đích | 10 | 0.054 | 0.290 | 0.201 |
| 12 | A (1 máy) | QEMU 6.2, 1 máy (đối chiếu số máy) | 10 | 0.026 | 0.236 | 0.284 |
| 13 | K (1 máy) | Như K, 1 máy | 10 | 0.113 | 0.342 | 0.297 |
| 14 | K′ (1 máy) | Như K′, 1 máy | 10 | 0.091 | 0.337 | 0.230 |
| 15 | Đợt 2 | Chạy lại y nguyên Đợt 1 (ICMP 12 %) để đo nhiễu | 10 | 0.053 | 0.272 | 0.195 |

Chỉ số chính, lệch so với dataset (cờ pcap: % cửa sổ sandbox / dataset):

| # | Lần chạy | strace cửa sổ | `sendto` | `recvfrom` | sar nhận | sar gửi | sar tiến trình | pcap cửa sổ | RST | ACK | ICMP |
|---|---|---|---|---|---|---|---|---|---|---|---|
| 1 | R1 | -29 % | -34 % | -73 % | -98 % | -55 % | -50 % | -71 % | 0.0 / 9.3 | 0.0 / 9.1 | 0.0 / 7.3 |
| 2 | R3 | -4 % | -8 % | -64 % | -98 % | -35 % | -34 % | -58 % | 0.0 / 9.3 | 0.0 / 9.1 | 0.0 / 7.3 |
| 3 | A | -21 % | -28 % | -63 % | -98 % | -48 % | -45 % | -66 % | 0.0 / 9.3 | 0.0 / 9.1 | 0.0 / 7.3 |
| 4 | K | -42 % | -64 % | +743 % | -90 % | -74 % | -59 % | -76 % | 26.4 / 9.3 | 28.7 / 9.1 | 0.1 / 7.3 |
| 5 | K′ | -45 % | -56 % | +6 % | -98 % | -67 % | -61 % | -77 % | 2.9 / 9.3 | 3.0 / 9.1 | 0.1 / 7.3 |
| 6 | K″ (chốt) | +7 % | +3 % | +293 % | -95 % | -29 % | -25 % | -53 % | 3.0 / 9.3 | 3.4 / 9.1 | 0.3 / 7.3 |
| 7 | K‴ | -7 % | -16 % | +239 % | -96 % | -38 % | -34 % | -58 % | 3.1 / 9.3 | 3.5 / 9.1 | 0.2 / 7.3 |
| 8 | Lặp 1 | -23 % | -32 % | +117 % | -96 % | -49 % | -48 % | -65 % | 3.0 / 9.3 | 3.2 / 9.1 | 0.2 / 7.3 |
| 9 | Lặp 2 | -5 % | -14 % | +297 % | -96 % | -36 % | -32 % | -58 % | 3.1 / 9.3 | 3.8 / 9.1 | 0.1 / 7.3 |
| 10 | K⁗ | -1 % | -7 % | +327 % | -94 % | -35 % | -29 % | -55 % | 3.1 / 9.3 | 3.8 / 9.1 | 2.9 / 7.3 |
| 11 | Đợt 1 | -20 % | -27 % | +177 % | -94 % | -55 % | -45 % | -67 % | 3.2 / 9.3 | 3.3 / 9.1 | 5.5 / 7.3 |
| 12 | A (1 máy) | -1 % | -1 % | -66 % | -98 % | -34 % | -33 % | -57 % | 0.0 / 9.3 | 0.0 / 9.1 | 0.0 / 7.3 |
| 13 | K (1 máy) | -44 % | -63 % | +748 % | -89 % | -74 % | -60 % | -76 % | 27.8 / 9.3 | 29.2 / 9.1 | 0.1 / 7.3 |
| 14 | K′ (1 máy) | -40 % | -49 % | +25 % | -98 % | -61 % | -56 % | -74 % | 3.0 / 9.3 | 3.2 / 9.1 | 0.2 / 7.3 |
| 15 | Đợt 2 | -17 % | -25 % | +117 % | -93 % | -45 % | -40 % | -61 % | 2.9 / 9.3 | 3.4 / 9.1 | 5.1 / 7.3 |

### MIPSEL

KS-D TB (0 = trùng dataset):

| # | Lần chạy | Đổi gì | hash | strace | sar | pcap |
|---|---|---|---|---|---|---|
| 1 | Lần 1 (theo MIPS) | Lần đầu: im lặng + responder RST 4,8 %, SYN-ACK 0,2 %, ICMP 5 %; 3 máy / 25 s | 7 | 0.019 | 0.242 | 0.194 |
| 2 | Đợt 1 | RST 4,8 % → 1,5 % đích | 7 | 0.027 | 0.265 | 0.179 |
| 3 | Đợt 2 | RST 1,5 % → 3 % đích (giữa 4,8 % và 1,5 %) | 7 | 0.011 | 0.266 | 0.188 |

Chỉ số chính, lệch so với dataset (cờ pcap: % cửa sổ sandbox / dataset):

| # | Lần chạy | strace cửa sổ | `sendto` | `recvfrom` | sar nhận | sar gửi | sar tiến trình | pcap cửa sổ | RST | ACK | ICMP |
|---|---|---|---|---|---|---|---|---|---|---|---|
| 1 | Lần 1 (theo MIPS) | -17 % | -6 % | +539 % | -93 % | -50 % | -57 % | -5 % | 4.7 / 4.6 | 6.4 / 4.4 | 1.1 / 3.5 |
| 2 | Đợt 1 | -34 % | -15 % | +231 % | -95 % | -56 % | -62 % | -15 % | 1.6 / 4.6 | 2.6 / 4.4 | 1.2 / 3.5 |
| 3 | Đợt 2 | -26 % | -20 % | +297 % | -94 % | -51 % | -59 % | -3 % | 3.1 / 4.6 | 4.4 / 4.4 | 1.0 / 3.5 |

### X86

KS-D TB (0 = trùng dataset):

| # | Lần chạy | Đổi gì | hash | strace | sar | pcap |
|---|---|---|---|---|---|---|
| 1 | Lần 1 (theo ARM) | Lần đầu: im lặng + responder RST 5 %, SYN-ACK 2 %, ICMP 2 %; 3 máy / 25 s | 9 | 0.041 | 0.328 | 0.248 |
| 2 | Đợt 1 | 1 máy thay 3 (tỉ lệ responder giữ nguyên) | 9 | 0.017 | 0.293 | 0.248 |
| 3 | Đợt 2 | ICMP unreachable 2 % → 15 % đích, 1 máy | 9 | 0.014 | 0.299 | 0.224 |

Chỉ số chính, lệch so với dataset (cờ pcap: % cửa sổ sandbox / dataset):

| # | Lần chạy | strace cửa sổ | `sendto` | `recvfrom` | sar nhận | sar gửi | sar tiến trình | pcap cửa sổ | RST | ACK | ICMP |
|---|---|---|---|---|---|---|---|---|---|---|---|
| 1 | Lần 1 (theo ARM) | -32 % | -54 % | -9 % | -89 % | -32 % | -27 % | -69 % | 12.6 / 15.6 | 18.0 / 15.4 | 0.6 / 11.2 |
| 2 | Đợt 1 | -25 % | -40 % | +39 % | -89 % | -25 % | -29 % | -64 % | 13.7 / 15.6 | 18.0 / 15.4 | 0.9 / 11.2 |
| 3 | Đợt 2 | -22 % | -45 % | +33 % | -87 % | -30 % | -26 % | -64 % | 12.8 / 15.6 | 17.0 / 15.4 | 5.2 / 11.2 |
