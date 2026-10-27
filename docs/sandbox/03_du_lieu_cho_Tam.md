# Dữ liệu sandbox cho pipeline mô hình (đọc cho Tâm)

> Sandbox là gì, vì sao làm vậy: [`01_kien_truc.md`](01_kien_truc.md). Ngắn gọn: sandbox chạy lại quy trình của CIC
> trên mẫu thật, ra **3 bảng parquet cùng định dạng dataset gốc**. **Phần I** (dữ liệu y dataset) là
> ưu tiên; dữ liệu Phần I **chưa đưa vào mô hình** — tài liệu này để Tâm biết dữ liệu ở đâu, dùng thế nào, lệch chỗ nào,
> khi nào cần thì cắm vào. Giống CIC tới đâu và số đo độ giống: [`05_so_voi_cic.md`](05_so_voi_cic.md).

## 1. Cắm vào pipeline: cùng bố cục với `dataset/`

`src/config.py` đọc `DATASET_ROOT/<chip>/{sar,strace,pcap}.parquet`. Sandbox ra **đúng bố cục đó** cho từng tập:

```
~/sandbox_var/features/_<tập>/<chip>/{strace,sar,pcap}.parquet      (Ubuntu)
emu/sandbox/sandbox_pull/<giờ kéo>/features/_<tập>/<chip>/...         (laptop, sau `lab pull`; git bỏ qua)
```

→ Muốn chạy pipeline trên 1 tập sandbox: trỏ `DATASET_ROOT` tới `.../features/_<tập>` (chip là thư mục chữ thường
`arm, mips, mipsel, x86` như dataset). Cột nhãn `Hash`, `MalwareFamily`, `Arch` có sẵn trong cả 3 bảng.

| Bảng | Giống dataset ở đâu |
|---|---|
| strace | Cửa sổ trượt 20 syscall, bước 1; cùng danh sách cột `Call_*` theo chip (ARM 131, MIPS 127, MIPSEL 129, x86 132) |
| sar | 1 dòng / giây, cột kiểu `sadf -j` làm phẳng, giải mã bằng sysstat 12.7.9 như dataset (ARM 463, MIPS / MIPSEL 394, x86 411 cột, đúng thứ tự) |
| pcap | Cửa sổ 10 gói, 39 đặc trưng kiểu CICIoT2023 (42 cột) |
| Nhãn | `Hash` = SHA-256 mẫu; họ theo `outputs/results/hash_list.csv`; selftest (busybox) = `Benign` |

## 2. Tên tập = điều kiện chạy (không trộn tập, D7)

`_<các thành phần nối bằng +>`:

| Thành phần | Nghĩa |
|---|---|
| `silent` | Mạng im lặng (gateway trả DNS / HTTP, gói khác không ai trả lời) — nền chuẩn từ 27/10 |
| `resp-<6 ký tự>` | Có responder giả Internet trả lời; mỗi bộ tỉ lệ một mã (thông số trong `run.json` → `fake_net.redirect.responder`) |
| `inetsim` | Có mạng giả INetSim (bản cũ, đối chiếu); thiếu cả `silent` lẫn `inetsim` = cô lập |
| `q62` | QEMU 6.2 như CIC (không có = QEMU 8.2 của Ubuntu 24.04, các lượt trước 27/10) |
| `hw<vCPU>x<số máy>` | Phần cứng lúc chạy: `hw4x3` = máy ảo 4 vCPU, 3 máy IoT cùng chip (máy chủ quá tải); `hw8x4` = 8 vCPU, 4 máy |
| `selftest` | Busybox kiểm môi trường — không dùng |

**Tập nên dùng (Phần I):** đang hiệu chỉnh trên 20 hash (27/10), **chưa có tập lớn để dùng**. Cấu hình sẽ chạy hết:
`_silent+resp-<mã>+q62+hw8x<số máy>` (im lặng + responder, QEMU 6.2, ARM 2 máy / chip khác 3 máy). Tập
`_inetsim+hw8x4` (26/10) là bản cũ: INetSim làm lệch strace so với dataset (RST / ACK giả, thiếu `sendto`) → chỉ đối chiếu.
Độ giống dataset từng đặc trưng: [`05_so_voi_cic.md`](05_so_voi_cic.md).

Tập cô lập (`_hw4x3`, đợt đêm 25/10) chỉ để tham khảo: khác bộ hash và chạy lúc máy chủ quá tải.

Bộ mẫu dự kiến cho lượt chính: **300 hash** (75 / chip) đúng tỉ lệ họ của dataset trên từng chip (Mirai 96 %), chỉ
hash dataset có đủ 3 nguồn → so từng hash với dòng dataset được; đánh giá: 16/16 số đo không lệch hơn bộ ngẫu nhiên cùng
tỉ lệ họ (`emu/sandbox/experiments/bo300_20261027/`, chờ duyệt). Bộ 45 / chip cũ (26/10, Mirai 37–40 / 45, mỗi họ ≥ 1–2):
`part1_clean_20261026/`.

Dữ liệu cũ (`*_hw4x3*`, `*+rt*`, 25–26/10, máy chủ quá tải): giữ để đối chiếu, không dùng làm chính.

## 3. Mỗi lượt chạy có gì (`runs/<chip>/<sha>/run.json`)

| Trường | Dùng để |
|---|---|
| `kind` (`sample` / `selftest`), `status`, `chip`, `slot` | Lọc |
| `fake_net` (gồm `redirect.responder`) | Điều kiện mạng (đã thể hiện trong tên tập) |
| `provenance` | bản code (`code_sync` + `code_sha256`; `repo_commit` là repo cũ trên Ubuntu, đừng dùng), hash worker / image, QEMU, tshark, `vcpu`, `mem_total_mb`, `pip_freeze` |
| `dispatch`, `concurrent_at_start`, `host_at_start` | Số máy cùng lúc, máy nào chạy cùng, tải máy chủ (load / vCPU, RAM trống) lúc mẫu bắt đầu |
| `convert` | Tập, nhãn, số syscall / cửa sổ, số dòng sar, `sar.error` nếu sar hỏng |
| `strace_nul_tail_bytes`, `guest_damaged`, `recovered_from_disk` | Chất lượng |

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

- **Mô hình E9 chấm thử** (27/10, 40 hash, chỉ để đo, không train): `malfam` đoán cùng họ với dataset strace 93–100 %,
  sar 71–85 %, pcap 71–91 % (malfam không có lớp Benign nên không đo được "nhận ra mã độc"); `mirai` gọi đúng Mirai trên
  sandbox strace 100 %, sar 84–100 %, pcap 75–97 % (dataset 97–100 %) (`emu/sandbox/experiments/cham_mo_hinh_20261027/`).
- Chi tiết, số liệu và cách đo: [`05_so_voi_cic.md`](05_so_voi_cic.md). Tóm tắt (27/10, 20 hash ARM + MIPS): syscall
  (strace) đã khớp dataset ở mức nhiễu chạy lại; sar mạng và pcap còn lệch (phía Internet trả lời). INetSim (bản cũ) lệch
  strace nhiều hơn im lặng / cô lập. MIPSEL / x86 chưa hiệu chỉnh.

## 6. Lưu ý khi dùng cho mô hình

| Điểm | Vì sao quan trọng | Gợi ý |
|---|---|---|
| **Phần I (từ 27/10) chỉ chạy mã độc** | Lượt mới không đo được báo nhầm. Lành tính tự build chạy 25–26/10 (cô lập, INetSim): **E9 báo động 100 %** (180/180, 20/20) → báo sai; features còn ở `outputs/results/sandbox/20261027/lanh_tinh/` | FP: dùng lớp Benign của dataset; hoặc các tập lành tính 25–26/10 (cấu hình cũ: QEMU 8.2, chưa responder) |
| **Họ hiếm gần như im lặng** (Gafgyt, DarkNexus, Agent… ~4 % dataset) | Các họ này chỉ quét khi C2 ra lệnh; ở CIC C2 còn sống, ở sandbox không có C2 → vài cửa sổ pcap UDP lúc khởi động, ít syscall, trông như lành tính dù nhãn là mã độc | Báo kết quả tách theo họ; đừng kết luận mô hình kém nếu chỉ trượt ở họ hiếm |
| **Mẫu "chết"** cả ở dataset lẫn sandbox (ARM 42 % hash dataset có ≤ 2 cửa sổ pcap hoặc ≤ 20 cửa sổ strace) | Không có hành vi để phát hiện; giống dataset nên giữ | Cân nhắc lọc như khi làm với dataset |
| **ARM rất ít syscall** (trung vị ~34 cửa sổ strace / mẫu, dataset cũng vậy) | Đúng như dataset, không phải lỗi sandbox | — |
| **Chạy lại cùng mẫu lệch nhau ~15–30 %** số syscall (mã độc quét IP ngẫu nhiên) | Không so từng mẫu với dataset theo giá trị | So phân phối (KS-D) như `05_so_voi_cic.md` |
| Mẫu phá máy IoT (cờ `strace_nul_tail_bytes`, sar hỏng) | strace bị cụt đuôi | Lọc theo cờ trong `run.json` nếu cần |
| Phía mạng còn lệch: pcap thiếu gói Internet gửi về (ICMP ~0,3 % vs dataset ~7 % cửa sổ MIPS), sar mạng nhận ít hơn | Đặc trưng pcap / sar mạng lệch dataset hơn strace | Mô hình dựa nhiều vào pcap thì kỳ vọng lệch nhiều hơn |

**Khi nào có dữ liệu dùng được:** hiện chỉ có 20 hash (10 ARM + 10 MIPS) chạy ở nhiều cấu hình để hiệu chỉnh — không dùng
cho mô hình. Sau khi khớp: lượt chính trên bộ 300 hash, rồi cả hàng đợi; tập ra tên `_silent+resp-<mã>+q62+hw8x<số máy>`.
Lấy về laptop: `lab.ps1 pull` / `lab.sh pull` → `emu/sandbox/sandbox_pull/<giờ>/features/`.

## 7. Câu hỏi cho Tâm

1. Pipeline cần thêm cột / tệp gì ngoài 3 bảng (vd thời điểm tuyệt đối, tên lượt) để huấn luyện lại theo miền?
2. Gộp các tập thế nào khi huấn luyện lại: theo điều kiện mạng riêng, hay trộn có cột miền?
