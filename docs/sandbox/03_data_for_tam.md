# Dữ liệu sandbox cho pipeline mô hình (đọc cho Tâm)

> Sandbox là gì, vì sao làm vậy: [`01_architecture.md`](01_architecture.md). Ngắn gọn: sandbox chạy lại quy trình của CIC
> trên mẫu thật, ra **3 bảng parquet cùng định dạng dataset gốc**. **Phần I** (dữ liệu y dataset) là
> ưu tiên; dữ liệu Phần I **không dùng để huấn luyện**, chỉ làm tập đánh giá ngoài (phát lại 29/10, 2/11, 7/12;
> chạy thật 3/11; số chốt ở báo cáo mục 3.2 và `README.md` mục 2.2) — tài liệu này để Tâm biết dữ liệu ở đâu, dùng thế nào, lệch chỗ nào,
> khi nào cần thì cắm vào. Giống CIC tới đâu và số đo độ giống: [`05_compare_with_cic.md`](05_compare_with_cic.md).

## 1. Định dạng: cùng bố cục với `dataset/`

Sandbox ra **đúng bố cục `dataset/<chip>/{sar,strace,pcap}.parquet`** cho từng tập:

```
~/sandbox_var/features/_<tập>/<chip>/{strace,sar,pcap}.parquet      (Ubuntu)
emu/sandbox/sandbox_pull/<giờ kéo>/features/_<tập>/<chip>/...         (laptop, sau `lab pull`; git bỏ qua)
```

Chip là thư mục chữ thường `arm, mips, mipsel, x86` như dataset; cột nhãn `Hash`, `MalwareFamily`, `Arch` có sẵn trong cả
3 bảng. **Chỉ dùng để đánh giá ngoài** (D16): không trỏ `DATASET_ROOT` vào dữ liệu sandbox (pipeline offline sẽ chia tập
rồi train trên đó). Chấm bằng mô hình đã train như `emu/sandbox/experiments/model_scoring_20261027/score_e9.py`
(`replay.Scorer` + `stream_features` của pipeline sống, bỏ hash test).

| Bảng | Giống dataset ở đâu |
|---|---|
| strace | Cửa sổ trượt 20 syscall, bước 1; cùng danh sách cột `Call_*` theo chip (ARM 131, MIPS 127, MIPSEL 129, x86 132) |
| sar | 1 dòng / giây, cột kiểu `sadf -j` làm phẳng, giải mã bằng sysstat 12.7.9 như dataset (ARM 463, MIPS / MIPSEL 394, x86 411 cột, đúng thứ tự) |
| pcap | Cửa sổ 10 gói, 39 đặc trưng kiểu CICIoT2023 (42 cột) |
| Nhãn | `Hash` = SHA-256 mẫu; họ theo `outputs/results/hash_list.csv`; lành tính tự build và selftest (busybox) = `Benign` |

## 2. Tên tập = điều kiện chạy (không trộn tập, D7)

`_<các thành phần nối bằng +>`:

| Thành phần | Nghĩa |
|---|---|
| `silent` | Mạng im lặng (gateway trả DNS / HTTP, gói khác không ai trả lời) — nền chuẩn từ 27/10 |
| `resp-<6 ký tự>` | Có responder giả Internet trả lời; mỗi bộ tỉ lệ một mã (thông số trong `run.json` → `fake_net.redirect.responder`) |
| `inetsim` | Có mạng giả INetSim (bản cũ, đối chiếu); thiếu cả `silent` lẫn `inetsim` = cô lập |
| `q62` | QEMU 6.2 như CIC (không có = QEMU 8.2 của Ubuntu 24.04, các lượt trước 27/10) |
| `hw<vCPU>x<số máy>` | Phần cứng lúc chạy: `hw4x3` = máy ảo 4 vCPU, 3 máy IoT cùng chip (máy chủ quá tải); `hw8x4` = 8 vCPU, 4 máy |
| `dns6` | DNS AAAA trả NODATA thay vì REFUSED (D18): không còn `sysntpd` hỏi DNS lặp lại; tập trước tối 29/10 không có |
| `ntpoff` / `ntplate` | x86: tắt `sysntpd` trước khi đo (D20) / hoãn tới khi `resolv.conf` về 127.0.0.1 (đã thử, không chọn); tập trước 31/10 không có |
| `nb-<6 ký tự>` | Có máy hàng xóm (D17): gói đi ra của máy cùng chip chạy cùng lúc lọt sang như ở CIC; mã = bộ xác suất (`run.json` → `fake_net.neighbors`) |
| `model-<tên>` (đứng đầu) | Lành tính tự build bằng mô hình `<tên>` (D7); `run.json` `note` = `benign <mô hình>/<chương trình>` |
| `+sealed` (cuối) | Hash test của `split_offline.json`: tập test kín, không phân tích (D16) |
| `selftest` | Busybox kiểm môi trường — không dùng |

**Tập nên dùng (Phần I):** hiệu chỉnh xong 31/10 (D18, D20); đã chạy theo cấu hình này: bộ 300 (2/11), chạy thật
(3/11), bộ 400 (7/12, `emu/sandbox/experiments/set400_20261207/`). Cấu hình chốt:
- MIPS / MIPSEL `_silent+resp-<mã>+nb-<mã>+dns6+q62+hw8x3` (im lặng + responder + hàng xóm + DNS6, QEMU 6.2);
- ARM `_silent+resp-<mã>+dns6+q62+hw8x2` (không hàng xóm);
- x86 `_silent+resp-<mã>+dns6+ntpoff+q62+hw8x1` (1 máy, tắt `sysntpd`). D20 đã chạy lại cùng phiên 31/10 và vẫn đúng chiều.

**Lượt chạy lúc máy IoT chậm (31/10 12:00–16:50 và 31/10 23:07 → 1/11 03:33, 44 hash x86):** tập x86 `+dns6` và
`+dns6+ntpoff` trên Ubuntu giữ lượt mới nhất mỗi hash. 44 hash này đã chạy lại trong bộ 300 ngày 2/11 (Ubuntu bật mới,
boot 38–48 s), nên lượt mới nhất giờ là 2/11 (`experiments/ntp_x86_20261030/` mục 4–5, `set300_d18_20261102/`).

**Bản xuất hiện hành: 2/11** (`outputs/results/sandbox/20261102/`, cấu hình D18 / D20, bộ 300 + 40 lành tính cùng khung
giờ, Ubuntu bật mới). So với 29/10 cùng hash: sar MIPS 10,23 → 4,30, MIPSEL 8,71 → 4,65, x86 16,15 → 4,93. Bản 29/10
(`20261029/`, D17, chưa `dns6`) giữ lại để so. Lưu ý khi đọc báo nhầm lành tính: Benign dataset mang dấu NTP hỏng (pcap `DNS`
2–3× mã độc, x86 `kernel_file_nr` 256 vs 224). Sandbox `dns6` không có dấu này, nên lành tính sandbox bị gọi Mirai
nhiều hơn (`emu/sandbox/experiments/dns_aaaa_20261029/` mục 3). Tập
`_inetsim+hw8x4` (26/10) là bản cũ: INetSim làm lệch strace so với dataset (RST / ACK giả, thiếu `sendto`) → chỉ đối chiếu.
Độ giống dataset từng đặc trưng: [`05_compare_with_cic.md`](05_compare_with_cic.md).

Tập cô lập (`_hw4x3`, đợt đêm 25/10) chỉ để tham khảo: khác bộ hash và chạy lúc máy chủ quá tải.

Bộ mẫu dự kiến cho lượt chính: **300 hash** (75 / chip) đúng tỉ lệ họ của dataset trên từng chip (Mirai 96 %), chỉ
hash dataset có đủ 3 nguồn → so từng hash với dòng dataset được; đánh giá: 16/16 số đo không lệch hơn bộ ngẫu nhiên cùng
tỉ lệ họ (`emu/sandbox/experiments/set300_20261027/`, chờ duyệt). Bộ 45 / chip cũ (26/10, Mirai 37–40 / 45, mỗi họ ≥ 1–2):
`part1_clean_20261026/`.

Dữ liệu cũ (`*_hw4x3*`, `*+rt*` 25–26/10, máy chủ quá tải): giữ để đối chiếu, không dùng làm chính. Tập `+rt` 3/11
(chạy sống, D18 / D20, máy rảnh) là lượt đọc RAM riêng, xuất ở `outputs/results/sandbox/20261103/`, không đè lượt 2/11.

## 3. Mỗi lượt chạy có gì (`runs/<chip>/<sha>/run.json`)

| Trường | Dùng để |
|---|---|
| `kind` (`sample` / `benign` / `selftest`), `note` (lành tính: `benign <mô hình>/<chương trình>`), `status`, `chip`, `slot` | Lọc |
| `fake_net` (gồm `redirect.responder`) | Điều kiện mạng (đã thể hiện trong tên tập) |
| `provenance` | bản code (`code_sync` + `code_sha256`; `repo_commit` là repo cũ trên Ubuntu, đừng dùng), hash worker / image, QEMU, tshark, `vcpu`, `mem_total_mb`, `pip_freeze` |
| `dispatch`, `concurrent_at_start`, `host_at_start` | Số máy cùng lúc, máy nào chạy cùng, tải máy chủ (load / vCPU, RAM trống) lúc mẫu bắt đầu |
| `convert` | Tập, nhãn, số syscall / cửa sổ, số dòng sar, `sar.error` nếu sar hỏng |
| `strace_nul_tail_bytes`, `guest_damaged`, `recovered_from_disk` | Chất lượng |
| `t_exec_host` | Giờ Ubuntu (epoch) lúc worker gửi lệnh `strace ./exec` = mốc 0 của thời gian phát hiện (từ 28/10) |

Chạy lại cùng hash cùng tập: convert giữ **lượt mới nhất**.

## 4. Chỗ lệch đã biết (audit 26/10: `emu/sandbox/experiments/audit_20261026/`)

| Lệch | Mức | Xử lý |
|---|---|---|
| sar hỏng trang cuối (`sar.out`) | 14 lượt / ~1.000 | Lượt đó có strace + pcap, không có sar (như hash `in_sar = 0` của dataset) |
| Mất đuôi strace | 4 lượt (máy chủ quá tải) | Cờ `strace_nul_tail_bytes` |
| sar < 100 dòng / 120 s | ~7 %, nhiều nhất MIPSEL | Dataset CIC cũng thiếu ~20 dòng ở MIPS / MIPSEL |
| pcap ít hơn dataset | Im lặng + responder: MIPS ~47 % số cửa sổ dataset (INetSim cũ 30–55 %) | Không có Internet thật: thiếu gói Internet gửi về (ICMP, gói không phải trả lời) và C2 (họ hiếm không quét) |
| ARM sar định dạng cũ (sysstat 11.6.0 trong máy) | Mọi lượt ARM | Đã nâng bằng `sadf -c` rồi giải mã 12.7.9 |
| Tốc độ CPU giả lập | Không tái lập tuyệt đối CIC | Ghi vCPU / số máy / tải trong `run.json`; chọn cấu hình không quá tải |

## 5. Kết quả đã thấy (để Tâm biết trước, chưa phải kết luận mô hình)

- **Mô hình E9 chấm thử** (27/10, 33 hash không thuộc test, chỉ để đo, không train): `malfam` đoán cùng họ với dataset
  strace 93–100 %, sar 68–86 %, pcap 71–91 % (malfam không có lớp Benign nên không đo được "nhận ra mã độc"); `mirai` gọi đúng Mirai trên
  sandbox strace 100 %, sar 81–100 %, pcap 82–96 % (dataset 100 %); bộ 160 (132 hash không thuộc test) strace 100 %,
  sar 85–100 %, pcap 78–89 % (dataset 94–100 %) (`emu/sandbox/experiments/model_scoring_20261027/`).
- Chi tiết, số liệu và cách đo: [`05_compare_with_cic.md`](05_compare_with_cic.md). Tóm tắt (27/10, 20 hash ARM + MIPS): syscall
  (strace) đã khớp dataset ở mức nhiễu chạy lại; sar mạng và pcap còn lệch (phía Internet trả lời). INetSim (bản cũ) lệch
  strace nhiều hơn im lặng / cô lập. Hiệu chỉnh tiếp 28–31/10 (MIPSEL, x86, máy hàng xóm, DNS6, `sysntpd`, D17–D20):
  `05_compare_with_cic.md` mục 4c.

## 6. Lưu ý khi dùng cho mô hình

| Điểm | Vì sao quan trọng | Gợi ý |
|---|---|---|
| **Lành tính Phần I: 1 đợt nhỏ (29/10)** | 10 chương trình claude-haiku-5-5 / chip, cùng khung giờ với 10–20 mã độc / chip, cùng hash với lượt cô lập / INetSim 25–26/10 (ELF build lại trùng sha256). strace / sar của lành tính cách Benign dataset như nhau ở cả 3 điều kiện → lệch do chương trình LLM, không do môi trường (`benign_part1_20261029/`). x86 chạy lại 13:56–14:56 đúng cấu hình chốt (1 máy, không hàng xóm); lượt x86 3 máy + hàng xóm buổi sáng chỉ để đối chiếu. Xuất: `outputs/results/sandbox/20261029/` (8 thư mục, 80 lượt, cấu hình chốt). Lành tính tự build chạy 25–26/10 (cô lập, INetSim) — E9 `mirai`, luật "nguồn nào trước" (Tâm đo lại 28/10): **báo động 331 / 367 (90 %)**, cô lập 190 / 192 (99 %), INetSim 141 / 175 (81 %); lành tính validation CIC 14 / 1.491 (0,94 %). "100 %" (180 / 180, 20 / 20) chỉ đúng với đợt 25/10; features còn ở `outputs/results/sandbox/20261027/benign/` | FP: dùng lớp Benign của dataset; hoặc các tập lành tính 25–26/10 (cấu hình cũ: QEMU 8.2, chưa responder) |
| **Họ hiếm gần như im lặng** (Gafgyt, DarkNexus, Agent… ~4 % dataset) | Các họ này chỉ quét khi C2 ra lệnh; ở CIC C2 còn sống, ở sandbox không có C2 → vài cửa sổ pcap UDP lúc khởi động, ít syscall, trông như lành tính dù nhãn là mã độc | Báo kết quả tách theo họ; đừng kết luận mô hình kém nếu chỉ trượt ở họ hiếm |
| **Mẫu "chết"** cả ở dataset lẫn sandbox (ARM 42 % hash dataset có ≤ 2 cửa sổ pcap hoặc ≤ 20 cửa sổ strace) | Không có hành vi để phát hiện; giống dataset nên giữ | Cân nhắc lọc như khi làm với dataset |
| **ARM rất ít syscall** (trung vị ~34 cửa sổ strace / mẫu, dataset cũng vậy) | Đúng như dataset, không phải lỗi sandbox | — |
| **Chạy lại cùng mẫu lệch nhau ~15–30 %** số syscall (mã độc quét IP ngẫu nhiên) | Không so từng mẫu với dataset theo giá trị | So phân phối (KS-D) như `05_compare_with_cic.md` |
| **Lượt chạy lúc máy IoT chậm** (Ubuntu chạy tiếp từ trạng thái tạm dừng của VMware; laptop chạy việc nặng) | Mã độc gửi ít gói hơn, `ldavg` cao. x86 31/10: sar xa dataset 11 → 20 (\|Δlogit\| E9), lệch hơn mọi thay đổi cấu hình | Boot = `t_exec_host` − `started` (`run.json`); so với lượt cùng chip, cùng số máy (x86 1 máy rảnh 37–42 s). Không dùng `host_during.busy_pct`: đo trong Ubuntu, không thấy laptop bận. Lọc hoặc báo riêng |
| Mẫu phá máy IoT (cờ `strace_nul_tail_bytes`, sar hỏng) | strace bị cụt đuôi | Lọc theo cờ trong `run.json` nếu cần |
| Phía mạng còn lệch: pcap thiếu gói Internet gửi về (ICMP ~0,3 % vs dataset ~7 % cửa sổ MIPS), sar mạng nhận ít hơn | Đặc trưng pcap / sar mạng lệch dataset hơn strace | Mô hình dựa nhiều vào pcap thì kỳ vọng lệch nhiều hơn |

**Khi nào có dữ liệu dùng được:** hiện có bộ 160 / 165 hash chạy ở vài cấu hình để hiệu chỉnh , đợt lành tính + mã độc 29/10 (`outputs/results/sandbox/20261029/`, D17) và bộ 300 + 40 lành tính 2/11
(`outputs/results/sandbox/20261102/`, D18 / D20), đợt chạy sống 3/11 (`outputs/results/sandbox/20261103/`, bộ 29/10 + `live/`
có `edge.ndjson` giờ Ubuntu) — chỉ đánh giá ngoài (D16). Còn lại: cả hàng đợi; tập ra tên như mục 2 (D18).
Lấy về laptop: `lab.ps1 pull` / `lab.sh pull` → `emu/sandbox/sandbox_pull/<giờ>/features/`.

## 7. Câu hỏi cho Tâm (đã trả lời 28/10 → D16)

1. *Pipeline cần thêm cột / tệp gì ngoài 3 bảng?*
   - Mỗi lần chạy 1 thư mục (hoặc cột lượt + điều kiện) → **giữ thư mục** `outputs/results/sandbox/<ngày>/runs/<lần chạy>/`,
     bảng giữ đúng cột dataset; (thư mục, `Hash`) → lượt qua `runs.csv`.
   - Cờ chất lượng trong `runs.csv` → **đã thêm**, điền từ `run.json` (`status`, `guest_damaged`, `recovered_from_disk`,
     `strace_cut_byte`, `sar_error`, `strace_windows`, `sar_rows`, `pcap_windows`, `quality`).
   - `t_exec_host` → **đã thêm** vào `run.json` và cột `t_exec_host` của `runs.csv` cho các lượt chạy từ bản code
     28/10 trở đi; lượt cũ để trống (file mốc của worker bị xoá cùng `data/<sha>` sau mỗi lượt, không lấy lại được).
   - Giờ từng dòng (để đo độ trễ thật của hệ thống phát hiện — dataset CIC không có: chỉ công bố parquet đã xử lý,
     strace không có giờ, pcap chỉ có `IAT`) → **đã thêm** file đi kèm `{strace,sar,pcap}_time.parquet`, mỗi dòng ứng đúng
     1 dòng của bảng đặc trưng, bảng đặc trưng giữ nguyên:

     | File | Cột | Mốc 0 / đồng hồ |
     |---|---|---|
     | `strace_time` | `Hash`, `t` = giây tới syscall cuối cửa sổ | Syscall đầu (`execve ./exec`), giờ `-tt` của máy IoT |
     | `sar_time` | `Hash`, `t` = giây tới dòng sar | Như strace (cùng đồng hồ máy IoT; sar bật trước strace ~1 s) |
     | `pcap_time` | `Hash`, `t` = giây tới gói cuối cửa sổ, `t_host` = epoch gói cuối | `t_exec_host` (tshark trên Ubuntu, cùng đồng hồ); lượt chưa có `t_exec_host` thì `t` trống, còn `t_host` |

     Syscall đầu ≈ `t_exec_host` + độ trễ gửi lệnh vào máy IoT (chưa đo, cỡ dưới 1 s). Có cho mọi lượt từ 27/10 (còn log
     thô); `convert/runs.py` `write_times`.
   - Bỏ hướng dẫn `DATASET_ROOT` → **đã bỏ** (mục 1).
2. *Gộp các tập thế nào?* Mỗi điều kiện 1 tập; **chưa train trên sandbox** (Phần I chỉ có mã độc → cột miền trùng nhãn);
   sandbox chỉ là tập đánh giá ngoài, **không phân tích hash test** (không so phân phối, không chấm, không gửi kết quả)
   → bộ 300 chọn lại không có hash test; hash test chạy riêng làm tập test kín (`hashes300_sealed_test.txt`, tập
   `+sealed`) cho E9 huấn luyện lại; `analyze.sh` bỏ hash test ở `index.jsonl` (mọi phân tích), bản xuất không có.

## 8. Đề xuất / yêu cầu của Tâm (tin nhắn 2/11, nhánh `dev`) và trạng thái

| # | Ý của Tâm | Trạng thái |
|---|---|---|
| 1 | **Đổi tên thư mục trong `outputs/results/sandbox/` thì báo Tâm trước.** Đổi tên 20261027 (`8676dc8`) làm E10 / E11 dừng, 4 test sandbox bị bỏ qua mà không báo lỗi (Tâm sửa ở `ccefcd5`) | Quy tắc từ nay |
| 2 | **Kết quả 29/10** (E11, chỉ train + val; `outputs/results/offline/shortcut/summary.json`, khoá `sb1029_*`): báo nhầm lành tính E9 39/40; sar bỏ nhóm trạng thái 15/40, bỏ thêm disk 16/40; strace bỏ 100 syscall đầu + pcap, không sar **5/40**; cả 4 luật bắt Mirai 36/36. Bỏ disk không giúp: AUC sar val CIC vẫn 0,998, dấu vết đợt thu rải nhiều cột sar. strace bắt Mirai ở ~20 syscall đầu = kiểu build | Ghi nhận; cách đếm gần đúng của mình khớp (39/40, 5/40) |
| 3 | **Thước thứ 2 cho hiệu chỉnh:** E9 dựa nhiều vào lối tắt (syscall khởi động, sar đĩa / filesystem, dấu NTP); chỉnh sandbox theo E9 có thể chép lại dấu vết đợt thu CIC → đo thêm bằng `outputs/models/shortcut/bo100_nosar/bundle_mirai.pkl` (`strace_start = 119`, không có mô hình sar), giữ thay đổi làm số này tốt lên | ✅ `experiments/ruler_nosar_20261102/`: D18 / D20 vẫn đứng; D21 từ nay báo cả 2 thước + KS |
| 4 | **Lành tính:** sinh lại giống CIC (GPT-4.1-mini, in console, chủ yếu UDP / DHCP). Chưa có bộ đó thì không tách được "khác chương trình" với "khác máy" | Chưa làm (lành tính để sau mã độc) |
| 5 | **Review D19** (`823dab8`): luật báo động bài `mirai` dùng strace sau khởi động + pcap, không sar; sar chỉ cho bài họ và giải thích. Cần 1 người review | ✅ Quang đồng ý (3/11), kèm 3 điều kiện báo cáo ở dòng D19 của `DECISIONS.md` |
| 6 | **Xuất lượt cấu hình D18** (ARM không hàng xóm), lành tính + mã độc cùng khung giờ, để Tâm chấm lại giả thuyết ARM (4/10 báo nhầm do hàng xóm D17) | ✅ `outputs/results/sandbox/20261102/`. Chấm gần đúng: ARM 4/10 → 4/10 (không sar), 10/10 → 10/10 (E9) → không ủng hộ; chờ Tâm chấm bằng E11 |
| 7 | **Chạy sống** (tin 3/11): `live.py --task mirai --model-dir outputs/models/shortcut/bo100_nosar` trên 1 đợt D18, lành tính + mã độc cùng khung giờ, `read = ram`; giữ `edge.ndjson` (giờ `t_host`) | ✅ `experiments/live_nosar_20261103/`, bản xuất `outputs/results/sandbox/20261103/` (`live/`): lành tính 10/40, Mirai 36/37 (trung vị 4,8 s); khớp phát lại 80/80. `exp_sandbox_live.py` bỏ sót thư mục `arm_benign` (nhận theo `_benign_`; Tâm sửa 4/11 bằng `cfg.sandbox_run_kind`, đã có trên `main`). Theo hash (E13 phần B) qua 3 phiên 29/10 / 2/11 / 3/11 (5 / 9 / 10 trên 40): chỉ 3 chương trình bị báo cả 3 lần, 9 chỉ 1 lần → một phần do chương trình, phần lớn đổi theo phiên (`figures_20261104/`) |

## 9. Bàn giao D22 của Thuyên (README mục 8.1, 1/12) và trạng thái

| # | Việc giao cho Quang | Trạng thái |
|---|---|---|
| 1 | Chạy bộ C (40 strace + 22 pcap) và F (276 cột strace dùng chung) trên sandbox, báo tỉ lệ báo nhầm lành tính; chia lượt theo Hash thành 2 nửa | ✅ `outputs/results/offline/fset_sandbox/` (`src/offline/exp_fset_sandbox.py`): chấm qua đường chạy sống, 3 đợt, kèm biến thể bỏ 100 syscall đầu và mốc `bo100_nosar`. Không bộ nào hơn mốc; D23 giữ `bo100_nosar` (đã chốt, D24) |
| 2 | Kiểm luồng strace sống sinh được các cột strace dùng chung của F với tên lời gọi chuẩn hoá như dataset | ✅ `src/realtime/check_live_fcols.py`: 276/276 cột ở cả 4 chip, tập lời gọi trùng pha 2 (20 lượt / chip đợt 3/11) |
| 3 | Thu đủ 3 nguồn strace, sar, pcap dạng thô | ✅ Như cũ (D14), không đổi |
| 4 | Không đưa cột SAR môi trường vào bundle | ✅ Bundle chạy sống không dùng sar (D19) |

Bundle C / F dựng để chấm ở `outputs/models/fset_sandbox/` (không lên git), cùng dạng `bo100_nosar` nên `live.py --model-dir`
nạp được. Chọn bộ trên sandbox là ngoại lệ có kiểm soát của D16 (nửa "giữ lại" chưa dùng).

Tài liệu bàn giao cho Thuyên (kết quả, số để sửa README 8 / BCDK, lưu ý D23): `docs/sandbox/06_handoff_thuyen.md`.
