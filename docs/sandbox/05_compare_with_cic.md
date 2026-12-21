# Sandbox IoT: chạy giống CIC tới đâu, và đo độ giống thế nào

> Kiến trúc: [`01_architecture.md`](01_architecture.md) · cài đặt: [`02_install.md`](02_install.md) · từng script:
> [`04_how_it_works.md`](04_how_it_works.md). Nguồn về CIC: code sandbox CIC công bố + đọc ngược từ chính dataset
> (`docs/research_notes/Phát hiện mã độc IoT bằng C/cic_sandbox_doi_chieu.md`). Thí nghiệm: `emu/sandbox/experiments/`.

## 1. CIC chạy ra dataset thế nào, nhóm chạy thế nào

Nhãn cột "Nguồn": **[code]** đọc từ code CIC công bố · **[dataset]** đọc ngược từ parquet · **[đo]** nhóm đo / thử.

| Mục | CIC (lúc ghi dataset) | Nhóm (Phần I, từ 27/10) | Giống? |
|---|---|---|---|
| Máy chủ | Container `ubuntu:22.04` (`sandbox-worker`, privileged) **[code]** — code công bố 03/2026, **sau** đợt chạy (04–09/2025), nên bản lúc chạy có thể khác; kernel là của máy chủ CIC (không công bố); dataset không để lại dấu vết phiên bản | Ubuntu 24.04 trong VMware (8 vCPU / 12 GB); QEMU / tshark lấy đúng gói của 22.04 (`/opt/jammy`) | gần: cùng bản phần mềm, khác máy vật lý |
| QEMU | 6.2 (gói 22.04) **[code]**, suy từ Dockerfile | 6.2 `1:6.2+dfsg-2ubuntu6.31` (`setup/jammy_qemu.sh`); A/B với 8.2: strace / pcap gần như không đổi, sar MIPS gần hơn ~13–15 % **[đo]** | ✅ có lẽ (ảnh hưởng nhỏ) |
| tshark | 3.6 (gói 22.04) **[code]**, suy từ Dockerfile | 3.6.2; chưa A/B trên mẫu thật (selftest cùng số gói; tshark chỉ ghi gói) | ✅ có lẽ |
| Image, lệnh QEMU, chuỗi lệnh trong máy (worker `analysis.py`) | image CIC, `-M virt-2.9` / `malta`, card mạng CIC **[code]** | giữ nguyên, không sửa | ✅ |
| Thời gian phân tích | sar ~120 s / mẫu → `ANALYSIS_DURATION` ~110–120 s **[dataset]** (code công bố để 30 s) | 120 s | ✅ |
| Lấy log | Boot lại pha 2, `curl` gửi lên **[code]** | Đọc thẳng ổ đĩa ảo (cùng file; mẫu phá máy vẫn lấy được) | khác cách, cùng file |
| Số máy cùng chip, nhịp bắt đầu | ARM trung vị 2 máy, cách 60 s; MIPS / MIPSEL / x86 3 máy, cách 24–27 s; mỗi đợt 1 chip **[dataset]** | `SLOTS_<CHIP>` / `RUN_GAP_<CHIP>`: ARM 2 / 60 s, chip khác 3 / 25 s; theo đợt từng chip | ✅ (đang so lại số máy MIPS) |
| Mạng | **Internet thật** qua NAT Docker **[code]**; trong dataset: máy IoT nhận RST / SYN-ACK / ICMP unreachable / time exceeded, TTL 56–63 **[dataset: sar `net-tcp`, `net-eicmp`, pcap]** | **Không** cho Internet thật (cô lập hoàn toàn). Giả phía Internet trả lời ở gateway: mạng im lặng + **responder** (DNS trả đủ; RST / SYN-ACK / ICMP unreachable cho một phần đích, tỉ lệ hiệu chỉnh từ dataset; TTL như Internet); ARM / MIPS / MIPSEL thêm **máy hàng xóm** (gói quét của máy cùng chip lọt sang như mạng lớp 2 chung của CIC, D17) | **giả lập** — chỗ lệch lớn nhất còn lại |
| C2 của mã độc | C2 còn sống ở một phần mẫu → họ hiếm (Gafgyt, DarkNexus, Agent) nhận lệnh rồi quét **[dataset: pcap]** | Không có C2 → họ hiếm gần như im lặng (Mirai không cần C2 để quét) | ❌ ở họ hiếm (~4 % dataset) |
| Lưu lượng tấn công (flood) | Không thấy trong dataset (0 hash có cửa sổ UDP tốc độ cao) **[dataset]** | Không có | ✅ |
| Lành tính | Đợt riêng, cách mã độc nhiều tháng (01/2026 vs 04–09/2025) **[dataset]** | 1 đợt nhỏ 29/10 (10 chương trình LLM / chip, chạy liền trước 10 mã độc cùng cấu hình, tập `model-…`; xuất ở `outputs/results/sandbox/20261029/`), chỉ để đo báo nhầm. strace / sar lệch Benign dataset như nhau ở cô lập / INetSim / Phần I → lệch do chương trình (mục 4c) | khác chương trình (LLM ≠ GPT-4.1-mini) |
| Realtime | Không có | Phần I không realtime (bộ đọc RAM làm chậm máy IoT) | ✅ |

Đã thử và bỏ: **INetSim** (trả lời mọi kết nối bằng dịch vụ giả) — RST / ACK giả quá nhiều, mã độc gửi ít hẳn → strace
lệch; im lặng (không ai trả lời) giống dataset hơn, responder giống hơn nữa (`experiments/dataset_compare_20261026`,
`responder_20261027`).

## 2. Responder: giả "Internet trả lời" mà vẫn cô lập

Cơ chế (card mạng, tường lửa iptables, từng loại gói được trả lời thế nào): [`01_architecture.md`](01_architecture.md) mục 3.
Ở đây là các thông số và cách hiệu chỉnh.

| Thông số (`net/responder.conf`) | Nghĩa | Hiệu chỉnh theo |
|---|---|---|
| `rst` / `synack` / `unreach` | Phần **đích** (chọn cố định theo IP đích) trả RST / SYN-ACK (chỉ cổng quét) / ICMP host unreachable; còn lại im lặng | `recvfrom` (strace) + cờ RST / ACK / ICMP (pcap) của dataset — **không** dùng số gói nhận của sar (đa số gói nhận ở CIC không phải trả lời cho mã độc) |
| `dns_drop` | Xác suất bỏ gói DNS | Để 0: bỏ DNS làm mã độc chờ timeout, gửi ít hẳn |
| `ttl` | TTL gói trả lời, chọn theo kết nối | TTL dataset (Linux 64 / Windows 128 trừ số chặng) |

`$SBX_VAR/responder.conf` trên Ubuntu (nếu có) ghi đè bản repo — dùng khi thử tỉ lệ mới. Thông số thật của từng lượt
nằm trong `run.json` → `fake_net.redirect.responder`; tên tập convert có `+resp-<6 ký tự>` riêng cho mỗi bộ tỉ lệ.

## 3. Đo độ giống dataset

Quy tắc: mẫu đại diện vài trăm hash, phân tầng đúng tỉ lệ họ; mỗi lượt thử chỉ đổi 1 thứ; xét độ
lớn khác biệt (KS-D, Wasserstein) chứ không p-value; so từng đặc trưng, cùng nhãn (mã độc với mã độc).

| Công cụ (laptop, trừ khi ghi khác) | Làm gì |
|---|---|
| `experiments/responder_20261027/analyze.sh <tmp> [ngày]` | Kéo features các lượt của bộ hash về rồi chạy 3 công cụ dưới; `INDEX=index_x.jsonl` phân tích lại đúng bộ lượt đã lưu, `NHOM=` chỉ tính vài nhóm |
| `experiments/dataset_compare_20261026/dist.py` | KS-D và Wasserstein/σ từng đặc trưng (15 syscall nhiều nhất, sar, pcap) cho từng nhóm lượt, kèm **nhiễu nền** = dataset so với dataset (hash khác, cùng tỉ lệ họ) |
| `experiments/responder_20261027/direction.py` | Hướng lệch (KS-D không cho biết): tổng syscall / hash, tỉ lệ cờ pcap, gói/s trên card mạng — sandbox vs dataset |
| `experiments/responder_20261027/repeatability.py` | **Nhiễu lặp lại**: chạy lại cùng cấu hình, cùng hash lệch nhau bao nhiêu; lệch vs dataset ≤ nhiễu lặp lại thì không còn sửa được bằng cấu hình |
| `experiments/audit_20261027/audit_day.py` (chạy trong Ubuntu) | Bảng mọi đợt trong 1 ngày theo cấu hình (QEMU, tshark, mạng + thông số, số máy) + lượt có vấn đề — kiểm "mỗi lượt đổi 1 thứ" thật |
| `experiments/set300_20261027/eval300.py` | Bộ hash có đại diện dataset không (so với bộ ngẫu nhiên cùng tỉ lệ họ) |
| `experiments/responder_20261027/numbers_table.py` | Bảng so dataset qua mọi lần chạy, cùng 1 cách tính (lần chạy chọn theo khung giờ trong 1 file danh sách) |
| `experiments/model_scoring_20261027/score_e9.py` | **Phép thử theo đúng mục đích:** mô hình E9 của Tâm (train trên dataset) chấm cùng hash ở sandbox và dataset, so kết luận |

Thử cấu hình mới: chỉ đổi 1 thứ mỗi lượt (`audit_day.py` để chắc), chạy trên bộ hash cố định (`sandbox run … --only
<file> --silent`, script mẫu `experiments/responder_20261027/run_resp.sh`), tỉ lệ responder thử ghi vào
`~/sandbox_var/responder.conf` trên Ubuntu (ghi đè `emu/sandbox/net/responder.conf`), xong thì `analyze.sh`.

Đọc KS-D: 0 = trùng phân phối, 1 = tách hẳn. Một đặc trưng **khớp** khi lệch vs dataset ≤ nhiễu nền (✅); 1–2 lần nhiễu
⚠️; > 2 lần ❌. Nhiễu nền dataset-vs-dataset không thay được nhiễu lặp lại (cùng hash, chạy lại) — cần cả hai.

## 4. Kết quả tới 27/10 (20 hash: 10 ARM + 10 MIPS)

KS-D trung bình strace / sar / pcap (càng nhỏ càng giống; bỏ hash test của mô hình — D16: ARM 7, MIPS 10 hash):

| Cấu hình | ARM (2 máy) | MIPS (3 máy) |
|---|---|---|
| INetSim, QEMU 8.2 (bản cũ, 26/10) | strace lệch: RST / ACK giả 20 / 52 % cửa sổ | strace 0,30 lần dataset (4 máy) |
| Im lặng, QEMU 8.2 | 0,013 / 0,144 / 0,316 | 0,062 / 0,345 / 0,262 |
| Im lặng, QEMU 6.2 | 0,018 / 0,141 / 0,331 | 0,046 / 0,299 / 0,264 |
| + responder (chốt: ARM K‴, MIPS K″) | 0,026 / 0,118 / 0,196 | 0,018 / 0,244 / 0,248 |

- Nhiễu chạy lại (3 lần cùng cấu hình chốt, tính 27/10 còn gồm hash test): KS-D strace / sar / pcap ARM 0,011 / 0,056 / 0,038, MIPS 0,030 / 0,137 /
  0,053; tổng `sendto` / mẫu dao động ±20 % (MIPS 13,8k – 21,8k, dataset 20,4k cùng 9 hash) — chênh nhỏ hơn mức này giữa 2
  cấu hình là chưa phân biệt được (vd MIPS 2 máy vs 3 máy).
- strace (syscall) đã khớp: mọi đặc trưng trong nhiễu nền dataset; MIPS lệch vs dataset 0,039 ≈ 1,3 lần nhiễu chạy lại;
  `sendto` / `socket` / số cửa sổ ở mức dataset. Báo cáo đầy đủ: `emu/sandbox/experiments/report_20261027.md`.
- Còn lệch: pcap (~6 lần nhiễu lặp lại) và sar mạng (~2,4 lần) — phía "Internet trả lời": dataset có ICMP ở ~7 % cửa sổ
  MIPS (mỗi lượt ~9 gói ICMP: ~6 unreachable, ~1 time exceeded), sandbox ~0,3 % (K⁗ trả ICMP cho 5 % đích: 2,9 %); card mạng ngoài dataset nhận ~22 gói/s. 28/10: phần lớn số gói nhận này (MIPS ~16 / 17,7 gói/s) **không dành cho máy
  IoT** — lưu lượng của máy khác chạy cùng lúc ở CIC (chung mạng lớp 2, QEMU không đặt MAC), máy nhận rồi tường lửa
  chặn, mã độc không thấy: `emu/sandbox/experiments/inbound_packets_20261028/`.
- MIPSEL, x86 (lần đầu 27/10 tối, 10 hash / chip): MIPSEL KS-D 0,019 / 0,242 / 0,194 ngay lần đầu; x86 3 máy chỉ ~½ dataset
  (máy IoT x86 chậm), 1 máy: strace 0,041 → 0,017. Đợt 1 cả 4 chip: `emu/sandbox/experiments/dataset_comparison_20261027.md`.
- Số liệu đầy đủ, nhiễu lặp lại 3 lần chạy: `experiments/responder_20261027/README.md`.

## 4b. Mô hình chấm sandbox như dataset không (27/10, `experiments/model_scoring_20261027/`)

Hai mô hình của E9, chấm cùng hash ở sandbox và dataset (bỏ hash test của mô hình, D16):

- `malfam` (đoán họ; **không có lớp Benign**, nên luôn gọi là mã độc → chỉ so họ): đoán **cùng họ** với dataset strace
  93–100 %, sar 68–86 %, pcap 71–91 %.
- `mirai` (Benign / Mirai, 5–7 hash Mirai / chip): sandbox gọi là Mirai strace 100 %, sar 81–100 %, pcap 82–96 % (dataset
  100 %). Bộ 160 (28/10, 29–35 hash Mirai / chip): strace 100 %, sar 85–100 %, pcap 78–89 % (dataset 94–100 %). Responder nâng MIPS sar 80 → 93–96 %, pcap 78 → 83–85 % so với lúc chưa có.

Chỗ lệch phân phối còn lại (sar / pcap, nhất là MIPS và x86) thể hiện đúng ở hai nguồn đó. Lần chấm này chỉ có mã độc.
Báo nhầm trên lành tính sandbox cũ (25–26/10, QEMU 8.2, chưa responder; `mirai`, luật "nguồn nào trước", Tâm đo lại
28/10): 331 / 367 lượt (90 %) — cô lập 190 / 192 (99 %), INetSim 141 / 175 (81 %); lành tính validation CIC 14 / 1.491
(0,94 %). "100 %" (180 / 180, 20 / 20) chỉ là đợt 25/10. Lành tính dưới cấu hình Phần I (29/10, mục 4c): chưa chấm.

## 4c. Kết quả 28–29/10: bộ 160, máy hàng xóm, đợt lành tính + mã độc

KS-D TB strace / sar / pcap so dataset cùng hash (bỏ hash test, D16).

| Bước | ARM | MIPS | MIPSEL | x86 |
|---|---|---|---|---|
| Bộ 160 (28/10, 31–40 hash / chip, cấu hình tốt nhất mỗi chip, x86 1 máy) | 0,030 / 0,108 / 0,179 ¹ | 0,038 / 0,243 / 0,191 | 0,022 / 0,251 / 0,196 | 0,015 / 0,216 / 0,199 |
| Máy hàng xóm lượt 2 (29/10 đêm, 99 hash so cặp bộ 160): pcap bộ 160 → hàng xóm | 0,173 → 0,180 | 0,191 → 0,228 | 0,196 → 0,221 | — |
| Đợt 29/10 (10 hash / chip, cấu hình chốt D17) | 0,048 / 0,157 / 0,199 | 0,087 / 0,262 / 0,247 | 0,057 / 0,311 / 0,245 | 0,028 / 0,289 / 0,246 |

¹ bỏ hash `043794c7` (strace gấp 15,6 dataset). Các dòng khác bộ hash → so trong cùng dòng, không so chéo dòng; cùng
hash chạy lại (đêm / ngày, x86 hôm nay / bộ 160) chênh 0,01–0,04.

- **Máy hàng xóm (D17):** CIC chung mạng lớp 2 → gói quét của máy cùng đợt lọt vào máy khác. Bật cho ARM / MIPS /
  MIPSEL: sar rxpck MIPS / MIPSEL 1,2 → ~9 gói/s (dataset 17–18), Rate / IAT gần hơn, strace không đổi; nhưng pcap TB
  MIPS / MIPSEL cao hơn (syn / TTL xấu đi). x86 tắt: gói nhận vượt dataset 3,5 lần, pcap 0,238 → 0,393; 3 máy kém 1 máy.
  Chi tiết: `emu/sandbox/experiments/inbound_packets_20261028/` mục 4–6, `docs/sandbox/01_architecture.md` mục 3.4.
- **Hiệu chỉnh theo đầu ra E9 (29–30/10, D18):** đo \|Δlogit\| TreeSHAP cùng hash (`experiments/dataset_audit_20261029/`).
  - DNS AAAA NODATA: sar MIPS 7,35 → 3,31, MIPSEL 6,88 → 4,48, x86 13,03 → 10,14 (hết `sysntpd` hỏi DNS lặp).
  - x86 thêm tới 44 hash: DNS6 không khác (sar 10,23 → 11,00). x86 lệch do `sysntpd` chạy trong cửa sổ đo (sar 6 không
    NTP vs 12,6–14,9 có NTP), không do DNS6 (`experiments/x86_more_20261030/`).
  - Chép quảng bá: xấu đi (MIPS 13,38) → bỏ.
  - ARM bỏ hàng xóm (pcap 3,7–4,2 có hàng xóm vs 2,8 không có).
  - x86 3 máy kém 1 máy ở mọi biến thể (máy chậm → NTP rơi vào cửa sổ đo).
  - x86 tắt `sysntpd` trước khi đo (D20, 31/10, `experiments/ntp_x86_20261030/`): lệnh `resolv.conf` 8.8.8.8 của CIC
    làm ntpd hỏi DNS ra mạng ở 57–64 % lượt. 44 hash: sar / pcap 11,00 / 4,90 → 9,05 / 2,86 (pcap chắc chắn). Hoãn
    ntpd thay vì tắt: pcap như nhau, sar kém hơn, lành tính tốt hơn → chưa chọn (ưu tiên mã độc). Chạy lại DNS6 rồi off
    trong cùng 1 phiên (31/10 chiều): off vẫn tốt hơn, sar +1,99 (CI95 +0,82 … +3,15), pcap +6,16.
  - Lành tính đi ngược mã độc vì Benign dataset có dấu NTP hỏng (lối tắt).
- **Kiểm chéo bằng KS-D (31/10, D21):** KS-D 15 cột E9 dựa nhiều nhất, trên đúng phần E9 nhìn
  (`experiments/dataset_audit_20261029/` mục E). Cùng chiều E9 ở sar 10 / 14 quyết định, pcap 6 / 14. Ngược ở DNS6 pcap
  (`DNS` khớp nhưng `TCP` / `syn` xa thêm) và D20 (pcap `Rate` / `IAT` xa thêm). Lần chạy lại cùng phiên cũng ra đúng
  kiểu ngược này.
- **Máy IoT chậm (31/10 → 1/11):** 2 lượt chạy lại x86 boot 46–74 s thay vì 37–42 s, gói pcap còn ~1 / 3, sar `mirai`
  11,00 → ~20 cùng cấu hình. Lệch này lớn hơn mọi núm đã chỉnh, nên chỉ so lượt cùng tốc độ (D21). Nguyên nhân (1/11):
  VMware chạy tiếp Ubuntu từ trạng thái tạm dừng (laptop sleep / tắt), không phải laptop bận; tắt hẳn Ubuntu rồi bật
  lại thì boot không mẫu về 16–17 s (`ntp_x86_20261030` mục 6). D20 lặp lại lần 3 (sar +2,80, pcap +5,52), vượt nhiễu
  chạy lại giữa 2 phiên chậm (sar 0,2–1,0). Boot theo lượt (giây, trung vị):

  | Lượt | ARM | MIPS | MIPSEL | x86 |
  |---|---|---|---|---|
  | Hàng xóm lượt 2 (29/10 01–05h) | 23–24 | 38 | 41–42 | — |
  | Đợt lành tính + mã độc (29/10 10–15h, bản xuất) | 27–32 | 46 | 44 | 42 |
  | DNS6 (29/10 17–21h) | 22–23 | 30–35 | 33 | 37–41 |
  | Quảng bá (29/10 22h → 30/10) | 35 | 59–86 | 60 | 47–52 (3 máy) |
  | x86 thêm hash, NTP off / late (30–31/10) | — | — | — | 36–41 |
  | x86 chạy lại, Ubuntu chạy tiếp + game (31/10 12–17h) | — | — | — | 54–74 |
  | x86 chạy lại lần 3, Ubuntu chạy tiếp (31/10 23h → 1/11 03h) | — | — | — | 49–54 |
- **Thước 2: mô hình không thấy lối tắt (2/11, `experiments/ruler_nosar_20261102/`).** Tâm nêu: chỉnh cho E9 giống
  CIC có thể chỉ chép dấu vết đợt thu (sar, syscall khởi động). Chấm lại mọi lượt D18 / D20 bằng `bo100_nosar` (strace
  bỏ 119 dòng đầu + pcap, không sar):
  - D18 / D20 vẫn đứng: DNS6 MIPS strace 2,93 → 0,83; ARM không hàng xóm pcap +1,07; chép quảng bá strace kém hơn;
    `NTP_OFF` pcap tốt hơn cả 3 lần, strace ngang (trong nhiễu).
  - x86 1 máy: thước 2 không phân biệt với 3 máy, chỉ còn sar ủng hộ.
  - Lành tính: DNS6 làm báo nhầm 5 → 11 / 40 (7 mới, 1 hết; p ≈ 0,07), E9 thì 39 → 34. Kiểm lại khi có lành tính giống
    CIC.
- **Bộ 300 + 40 lành tính theo D18 / D20 (2/11, Ubuntu bật mới, `experiments/set300_d18_20261102/`, bản xuất
  `outputs/results/sandbox/20261102/`):** 340/340 đạt.
  - So bản xuất 29/10 cùng 10 hash / chip: sar MIPS 10,23 → 4,30, MIPSEL 8,71 → 4,65, x86 16,15 → 4,93; pcap ARM
    4,26 → 3,01, x86 6,55 → 3,55.
  - Bắt Mirai: E9 300/300, luật không sar 293/300. Lành tính bị báo: E9 38/40, không sar 9/40.
  - ARM bỏ hàng xóm không giảm báo nhầm lành tính (4/10 → 4/10): giả thuyết ARM của Tâm không đứng.
  - KS-D kiểm chéo: sar cùng chiều E9 ở cả 4 chip (cột đổi nhiều nhất `queue_ldavg`, một phần do máy nhanh hơn
    bản 29/10); pcap MIPS / MIPSEL / x86 theo KS xa hơn (TCP / SYN / Telnet nhiều hơn dataset, x86 hết DNS lặp).
  - MIPS cùng cấu hình mà E9 thấy lệch hơn lượt DNS6 29/10 (sar 3,25 → 5,98, pcap 2,08 → 3,85, cùng tốc độ boot);
    KS thì ngang (0,109 → 0,107, 0,320 → 0,289). Quyết định ở MIPS cần thấy qua 2 phiên và cả 2 thước.
  - x86 sar 11,40 vs 9,05 lượt `NTP_OFF` phiên nhanh 30–31/10 (CI chạm 0, KS ngang), vs 17,41 phiên chạy tiếp từ tạm dừng.
  - Bảng chi tiết chip × thước × nguồn (bắt Mirai, lành tính báo nhầm, báo động đầu tiên, |Δlogit| CI95): README
    thí nghiệm mục 3. Theo E9 lành tính bị báo nhầm vì sar (luật sar 10/10 mọi chip); thước không sar bắt Mirai thấp
    nhất ở ARM (67/72) vì strace ARM thường < 120 syscall.
- **Bộ 400 + 40 lành tính (7/12, hash khác bộ 300, cùng D18 / D20, `experiments/set400_20261207/`):** 440/440 đạt.
  - Luật không sar: bắt Mirai 370/382 (ARM 95/96, MIPS 92/95, MIPSEL 93/96, x86 90/95), lành tính báo nhầm 7/40
    (ARM 2, MIPS 0, MIPSEL 1, x86 4). E9 ba nguồn: lành tính báo nhầm 39/40 → kết luận bỏ sar của 2/11 lặp lại trên bộ mới.
  - |Δlogit| sar TB: ARM 3,49 / MIPS 6,83 / MIPSEL 4,58 / x86 7,91 (2/11: 2,04 / 5,31 / 6,78 / 13,12); pcap 3,2–3,9
    (2/11: 3,3–4,2). Khác hash nên chỉ so mức, không so cặp.
- **Chạy sống luật không sar (3/11, bộ 29/10, D18 / D20, `experiments/live_nosar_20261103/`, bản xuất
  `outputs/results/sandbox/20261103/`):** lành tính bị báo 10/40 (ARM 8), Mirai 36/37. Cùng 40 chương trình lành tính
  qua 3 phiên (29/10 D17, 2/11 và 3/11 D18; `figures_20261104/`, hình `benign_by_hash.png`): báo nhầm 5 / 9 / 10 trên
  40, gộp 15 chương trình; 3 chương trình bị báo cả 3 phiên (ARM 2, x86 1), 3 bị báo 2 phiên, 9 chỉ 1 phiên → một phần
  gắn với chương trình, phần lớn đổi theo phiên. Số báo nhầm sandbox của luật này nhạy theo phiên (cùng hash: 29/10 5/40 → 3/11 10/40;
  ARM cùng cấu hình D18: 2/11 4/10 → 3/11 8/10), nên báo theo nhiều phiên (review D19).
- **Lệch còn lại của mã độc** (đợt 29/10): strace gần nhất (11–15 / 15 đặc trưng trong nền dataset) nhưng ít việc hơn
  (`sendto` 0,4–0,6 dataset, `recvfrom` gấp 1,5–3); sar gói nhận / gửi ~½ dataset; pcap SYN quá nhiều, RST / ACK thấp ở
  MIPS / MIPSEL nhưng ACK cao ở ARM / x86, ICMP / TTL thấp; **x86 DNS 0,165 vs 0,002**.
- **Lành tính** (cùng 10 chương trình / chip ở cô lập, INetSim, Phần I, so cả lớp Benign): strace `sendto` / `socket` /
  `close` lệch 0,55–0,77, sar bộ nhớ / tải 0,7–0,97 ở cả 3 điều kiện → do chương trình LLM; có mạng thì pcap xa thêm
  (0,26–0,33 → 0,35–0,45).

Bảng từng đặc trưng: `emu/sandbox/experiments/benign_part1_20261029/README.md` mục "Nhận xét so dataset".

## 5. Còn làm

1. ✅ K⁗: MIPS ICMP unreachable 0,003 → 0,05 (mặc định repo đã đổi).
2. ✅ MIPSEL, x86 (27/10); bộ 160 phân tầng (28/10); x86 giữ 1 máy.
3. ✅ Máy hàng xóm ARM / MIPS / MIPSEL, x86 không (D17); đợt lành tính + mã độc cùng cấu hình (29/10).
4. ✅ Điều tra theo đầu ra E9 + 3 lượt chỉnh (DNS AAAA, quảng bá, x86 3 máy) → D18: DNS6 mọi chip, hàng xóm chỉ
   MIPS / MIPSEL, x86 1 máy.
5. Chỉnh responder theo chip (mỗi lượt 1 thay đổi): RST / ACK cho MIPS / MIPSEL, SYN-ACK cho ARM / x86, ICMP; tìm nguyên
   nhân DNS x86 (✅ NTP do REFUSED AAAA, D18; ✅ ntpd hỏi DNS ra mạng theo lệnh `resolv.conf`, tắt `sysntpd`, D20).
6. Giả C2 cho họ hiếm (dịch ngược có mục tiêu giao thức C2) — ưu tiên thấp.
7. ✅ Bộ 300 + 40 lành tính theo D18 / D20 (2/11). ✅ Mặc định repo đã đổi sang D18 / D20 (6/12, khớp `run.json` 2/11 và 3/11:
   MIPSEL rst 0.03, x86 unreach 0.15, hàng xóm MIPS / MIPSEL, `DNS_AAAA=nodata`, `NTP_OFF="x86"`, ARM 2 máy, x86 1 máy).
   ✅ Kiểm lại trên bộ 400 khác hash (7/12, mục 4c). Còn: chạy hết hàng đợi (không bắt buộc, mục đích so phân phối đã đủ).
8. Đo nhiễu chạy lại lúc máy chủ rảnh (cùng hash, cùng cấu hình) cho cả E9 và KS. Đã có nhiễu giữa 2 phiên cùng chậm
   (31/10 chiều và đêm 31/10 → 1/11): E9 sar 0,2–1,0, KS sar 0,004 (`ntp_x86_20261030` mục 5). Phiên chậm do Ubuntu chạy tiếp
   từ trạng thái tạm dừng (mục 4c); đo lại sau khi bật mới. 2/11 (bật mới): MIPS khác lượt DNS6 29/10 cỡ 2–3 ở sar /
   pcap (KS thì ngang) → quyết định ở MIPS cần thấy qua 2 phiên và cả 2 thước.
9. Kiểm lại quyết định so giữa các lượt khác tốc độ: quảng bá (MIPS boot 59–86 s) có xấu vì chép quảng bá hay vì máy
   chậm; DNS6 (30–35 s) có tốt lên một phần nhờ máy nhanh hơn lượt mốc (38 s).
