# PHỤ LỤC (bản nháp đợt 4c, 21/12/2026)

> Sinh bằng `docs/review/scripts/tamhv14_phu_luc_bao_cao.py` (bảng số đọc từ tệp kết quả). Danh mục theo bước 11 đã
> duyệt (`docs/review/tamhv14_phu_luc.md`). Nội dung đưa vào docx nằm sau dấu `<!-- NỘI DUNG -->`.

<!-- NỘI DUNG -->

Các phụ lục dưới đây cung cấp mã nguồn, cấu hình, bảng chi tiết và lệnh tái lập cho các kết quả trong báo cáo. Mọi lệnh
chạy từ thư mục gốc của kho mã nguồn `https://github.com/Mrgintamago/Squad_3_IOT`. Đường dẫn và số dòng mã nguồn đúng ở
phiên bản mã nguồn nộp kèm báo cáo. Mã nguồn chia hai phần: pipeline của đồ án (`src/`, `emu/sandbox/`) và các script
kiểm tra, tổng hợp cho báo cáo (`docs/review/scripts/`, tiền tố `tamhv14_`); phần sau chỉ đọc dữ liệu, mô hình đã lưu và
kết quả có sẵn, không thay đổi dữ liệu, phép chia hay mô hình của pipeline.

## Phụ lục A. Mã nguồn, môi trường và cách tái lập

**Môi trường.** Python 3.13; các thư viện chính được ghim phiên bản trong `src/requirements.txt`: pandas 3.0.5, numpy
2.5.3, scikit-learn 1.9.1, xgboost 3.4.1, lightgbm 4.7.0, shap 0.54.1, duckdb 1.5.6, pyarrow 26.0.0. Dữ liệu là 12 tệp
parquet của bộ dữ liệu, đặt sẵn trong `dataset/<kiến trúc>/{strace,sar,pcap}.parquet`.

*Bảng A.1: Thư mục mã nguồn*

| Thư mục, tệp | Vai trò |
|---|---|
| `src/offline/features.py` | Tiền xử lý: dựng bảng đặc trưng một dòng mỗi Hash (mục 2.1.3) |
| `src/offline/data.py`, `splits.py` | Căn chỉnh ba nguồn, lọc bài toán, chia dữ liệu 64/16/20 |
| `src/offline/zoo.py`, `metrics.py` | Sáu mô hình; chỉ số và khoảng tin cậy |
| `src/offline/exp_*.py` | Các thử nghiệm ngoại tuyến (mỗi tệp một thử nghiệm) |
| `src/run_offline.py` | Chạy các thử nghiệm ngoại tuyến theo thứ tự |
| `src/realtime/` | Máy biên: tính đặc trưng theo luồng, luật báo động, phát lại |
| `emu/sandbox/` | Sandbox bốn kiến trúc và bộ thu thập (Phụ lục B) |
| `docs/review/scripts/` | Script kiểm tra và tổng hợp số liệu cho báo cáo (Phụ lục F–K) |

**Lệnh chung.**

> `pip install -r src/requirements.txt`

> `python src/run_offline.py` (các bước mặc định; `--steps <tên>` để chạy một bước, ví dụ `--steps select`)

> `cd src && python -m offline.exp_shortcut` (thử nghiệm cấu hình trực tuyến, lưu bộ mô hình `bo100_nosar`)

*Bảng A.2: Nguồn của các bảng và hình trong báo cáo*

| Bảng, hình | Script | Tệp kết quả |
|---|---|---|
| Bảng 1.3 | `src/offline/exp_audit.py` | `outputs/results/offline/audit/1_counts_full.csv` |
| Bảng 2.2 | `src/offline/features.py`, `data.py`, `splits.py` | `outputs/results/offline/split_offline.json` |
| Bảng 2.3 | `docs/review/scripts/tamhv14_domain.py` | `docs/review/tamhv14_domain/` |
| Bảng 2.4–2.6 | `tamhv14_rename_table.py` | `docs/review/tamhv14_rename/` |
| Bảng 2.8, 2.9 | `tamhv14_crossarch_consistency.py` | `docs/review/tamhv14_crossarch/` |
| Bảng 2.10, 2.11 | `tamhv14_rare_families.py` | `docs/review/tamhv14_rare_families/` |
| Bảng 2.12, Hình 2.1, 2.2 | `src/offline/exp_audit.py`; `tamhv14_sar_probe.py` | `outputs/results/offline/audit/`; `docs/review/tamhv14_sar_probe/` |
| Bảng 2.14 | `src/offline/exp_shortcut.py` | `outputs/results/offline/shortcut/alarm_val.csv` |
| Bảng 2.15–2.17, Hình 2.3 | `tamhv14_online.py` | `docs/review/tamhv14_online/` |
| Bảng 2.18, Sơ đồ 2.5 | `src/realtime/live.py` | `outputs/results/sandbox/20261103/live/live_20261103_111349.jsonl` |
| Bảng 2.19 | thử nghiệm hiệu chỉnh sandbox | `emu/sandbox/experiments/dns_aaaa_20261029/`, `ntp_x86_20261030/` |
| Bảng 2.21 | `src/realtime/test_stream_features.py` | `outputs/results/realtime/stream_parity.json` |
| Bảng 3.1, 3.2, Hình 3.1 | `src/offline/exp_benchmark.py` | `outputs/results/offline/benchmark/` |
| Bảng 3.3 | `src/offline/exp_validity3.py` | `outputs/results/offline/validity3/design_2x2.csv` |
| Hình 3.2 | `src/offline/exp_explain.py` | `outputs/results/offline/explain/global_top.csv` |
| Hình 3.3, Phụ lục D | `src/offline/exp_select.py` | `outputs/results/offline/select/` |
| Bảng 3.4 | `src/offline/exp_chooseset.py`, `exp_loaosets.py` | `outputs/results/offline/final_features/`, `loaosets/` |
| Hình 3.4 | `src/offline/exp_early.py` | `outputs/results/offline/early/horizon_family.csv` |
| Bảng 3.5–3.8, Hình 3.5 | `tamhv14_online_results.py` | `docs/review/tamhv14_online_results/` |
| Các hình vẽ lại (Sơ đồ 2.1, 2.4, 2.5, 2.7; Hình 2.3, 3.1–3.5) | `tamhv14_figures.py` | `docs/review/tamhv14_figures/` |

## Phụ lục B. Sandbox và pipeline trực tuyến

Sandbox dựng lại môi trường thu dữ liệu của bộ dữ liệu: bốn loại máy IoT giả lập bằng QEMU và OpenWrt, cùng một máy
biên chấm điểm (mục 2.2.4). Mã điều khiển máy ảo lấy nguyên từ kho sandbox của tác giả bộ dữ liệu [32] (commit
`0ce8796`); các thay đổi được ghi trong `emu/sandbox/worker/CHANGES.md`.

*Bảng B.1: Thành phần của sandbox và pipeline trực tuyến*

| Thành phần | Tệp |
|---|---|
| Cài môi trường trong Ubuntu (một lệnh) | `emu/sandbox/lab.sh install` |
| QEMU 6.2 và tshark 3.6 ghim theo Ubuntu 22.04, kiểm tra SHA-256 | `emu/sandbox/setup/jammy_qemu.sh`, `jammy_packages.txt`, `jammy_qemu_sha256.txt` |
| Biến môi trường, cấu hình | `emu/sandbox/setup/sandbox_env.sh`, `sandbox.conf.example`, `ram_profile.conf` |
| Mạng cô lập, DNS giả, bộ phản hồi giả lập | `emu/sandbox/net/sandbox_net.sh`, `responder.conf` |
| Chạy mẫu, thu strace, sar, pcap | `emu/sandbox/cli/sandbox.py`, `sandbox_worker.sh`, `rt_collect.py`, `realtime.py` |
| Chuyển nhật ký thô thành bảng như bộ dữ liệu | `emu/sandbox/convert/strace_windows.py`, `pcap_windows.py`, `sar_table.py` |
| Gửi sự kiện NDJSON tới máy biên | `emu/sandbox/cli/edge_ndjson.py` (Phụ lục L) |
| Máy biên: nhận sự kiện, chấm, báo động | `src/realtime/live.py`, `stream_features.py`, `stream_policy.py` |

Hướng dẫn dựng môi trường từ đầu (VMware, Ubuntu, kết nối máy tính xách tay) ở `docs/sandbox/02_install.md` và
`emu/sandbox/README.md` mục 10; mục 10.11 của tệp này liệt kê các yếu tố được ghim để tái lập và các yếu tố không tái lập
tuyệt đối được (tốc độ CPU giả lập). Mỗi lần chạy ghi một tệp `run.json` (phiên bản mã, SHA-256 ảnh hệ điều hành, phiên
bản QEMU, tshark, cấu hình); bản lưu trong kho ở `outputs/results/sandbox/<đợt>/run_json/`.

> `bash emu/sandbox/lab.sh install`

> `python src/realtime/live.py --task mirai --model-dir outputs/models/shortcut/bo100_nosar --listen 127.0.0.1:9900`

> `zcat outputs/results/sandbox/20261103/live/<thư mục>/<lần chạy>.edge.ndjson.gz | python src/realtime/live.py --task mirai --model-dir outputs/models/shortcut/bo100_nosar`

Lệnh thứ hai chạy máy biên nhận dữ liệu từ sandbox; lệnh thứ ba chấm lại một lần chạy từ luồng NDJSON đã lưu.

## Phụ lục C. Cấu hình thí nghiệm

*Bảng C.1: Chia dữ liệu và chỉ số*

| Tham số | Giá trị | Vị trí trong mã |
|---|---|---|
| Seed | 42 | `src/config.py` dòng 214 |
| Tách tập kiểm thử / tập kiểm định | 20% / 20% phần còn lại → 64/16/20, phân tầng theo nhãn, theo Hash | `src/config.py` dòng 95, 215; `src/offline/splits.py` dòng 68–78 |
| Mã định danh phép chia | 12c71c5d | `outputs/results/offline/split_offline.json` |
| Số Hash tối thiểu để một họ là một lớp | 10 | `src/config.py` dòng 216 |
| Bootstrap cho khoảng tin cậy 95% | 1.000 lần, theo Hash | `src/config.py` dòng 218 |

*Bảng C.2: Sáu mô hình (`src/offline/zoo.py` dòng 36–60, 76)*

| Mô hình | Tham số | Trọng số lớp | Giá trị thiếu |
|---|---|---|---|
| Đa số | dự đoán lớp nhiều mẫu nhất | không | — |
| Hồi quy logistic | max_iter 2000; chuẩn hóa trung bình 0, độ lệch chuẩn 1 | class_weight balanced | điền trung vị (học trên tập huấn luyện) |
| Cây quyết định | độ sâu tối đa 6 | class_weight balanced | điền trung vị |
| Random Forest | 300 cây, không giới hạn độ sâu | class_weight balanced | điền trung vị |
| XGBoost | 300 cây, độ sâu 8, tốc độ học 0,1, tree_method hist | sample_weight balanced | xử lý trực tiếp |
| LightGBM | 300 cây, độ sâu 8, num_leaves 31, tốc độ học 0,1, deterministic | class_weight balanced | xử lý trực tiếp |

Mọi mô hình dùng random_state 42.

*Bảng C.3: Lựa chọn đặc trưng (`src/offline/exp_select.py` dòng 36–40, 151–155, 272–273)*

| Tham số | Giá trị |
|---|---|
| Lưới K | 5, 10, 20, 30, 50, 100, 200 và toàn bộ đặc trưng |
| Mô hình dùng trong vòng lặp | LightGBM 150 cây, tốc độ học 0,2 |
| Dung sai chọn K\* và cấu hình gọn | 0,01 macro-F1 |
| Số Hash ước lượng thông tin tương hỗ / SHAP / tương quan Spearman | 4.000 / 1.500 / 5.000 |
| Tỉa tương quan | 600 đặc trưng đầu, bỏ khi \\|ρ\\| > 0,95 |
| Cấu hình gọn thử | 50, 100, 300 cây × độ sâu 4, 8 |
| Bootstrap khoảng tin cậy kiểm thử | 500 lần |

*Bảng C.4: Phần trực tuyến*

| Tham số | Giá trị | Vị trí trong mã |
|---|---|---|
| Mô hình mỗi mốc | LightGBM 150 cây, tốc độ học 0,2 | `src/offline/exp_stream.py` dòng 83 |
| Mốc strace | 1, 2, 5, 10, 20, 50, 100, 200, 500, 1.000 dòng; bỏ 119 dòng đầu | `src/config.py`; `src/realtime/stream_policy.py` dòng 42 |
| Mốc pcap | 1, 2, 5, 10, 20, 50 cửa sổ 10 gói | `src/config.py` |
| Tập hiệu chỉnh | Hash lành tính của tập kiểm định (1.491; 1.167 cho mô hình strace) | `src/realtime/stream_policy.py` lớp `Tail` |
| Mức báo nhầm τ | 1% | `src/config.py` dòng 225 |
| Chọn α | ba bước ở mục 1.10 | `src/realtime/stream_policy.py` hàm `alpha_for_rate` |
| Luật quyết định | any | `src/offline/exp_shortcut.py` |

## Phụ lục D. Kết quả lựa chọn đặc trưng

*Bảng D.1: Đường K: macro-F1 trên tập kiểm định theo cách xếp hạng*

| K | Thông tin tương hỗ | Gain | mean\|SHAP\| | Đồng thuận (đã tỉa) |
|---|---|---|---|---|
| 5 | 0,513 | 0,669 | 0,681 | 0,584 |
| 10 | 0,552 | 0,769 | 0,745 | 0,719 |
| 20 | 0,643 | 0,836 | 0,670 | 0,705 |
| 30 | 0,658 | 0,747 | 0,763 | 0,705 |
| 50 | 0,701 | 0,768 | 0,776 | 0,742 |
| 100 | 0,746 | 0,766 | 0,798 | 0,803 |
| 200 | 0,798 | 0,778 | 0,769 | 0,768 |
| 1.558 | 0,766 | 0,766 | 0,766 | 0,766 |

Nguồn: `outputs/results/offline/select/k_curve.csv`.

*Bảng D.2: Cấu hình gọn trên 100 đặc trưng (tập kiểm định)*

| Cấu hình (100 đặc trưng) | Macro-F1 kiểm định | Kích thước (KB) | Độ trễ p50 (ms) |
|---|---|---|---|
| 50 cây, sâu 4 | 0,810 | 394 | 1,14 |
| 50 cây, sâu 8 | 0,806 | 857 | 1,09 |
| 100 cây, sâu 4 | 0,802 | 773 | 1,05 |
| 100 cây, sâu 8 | 0,764 | 1.664 | 1,09 |
| 300 cây, sâu 4 | 0,754 | 1.737 | 1,14 |
| 300 cây, sâu 8 | 0,770 | 2.207 | 1,11 |

Nguồn: `outputs/results/offline/select/compact.csv`.

*Bảng D.3: Lời gọi hệ thống, bộ đếm sar và trường pcap cần thu cho bộ K\* = 100*

| Nguồn | Số | Lời gọi / bộ đếm / trường cần thu |
|---|---|---|
| strace | 29 | brk, cacheflush, close, execve, exit, exit_group, fcntl, fstat, getsockname, ioctl, mmap, mprotect, munmap, open, prctl, read, readlink, select, send, sendto, set_thread_area, set_tid_address, setsid, sigaction, sigprocmask, time, times, wait4, writev |
| sar | 29 | cpu_load_0_idle, cpu_load_0_iowait, cpu_load_0_sys, cpu_load_0_usr, disk_0_avgqu_sz, disk_0_await, disk_0_rd_sec, filesystems_0_MBfsused, interrupts_0_all, interrupts_6_CPU0, interrupts_6_all, kernel_file_nr, memory_active, memory_buffers, memory_commit, memory_commit_percent, memory_kstack, memory_pgtbl, network_net_dev_1_rxkB, network_net_dev_1_rxpck, network_net_dev_1_txpck, network_net_etcp_retrseg, network_net_ip6_imcpck6, network_net_sock6_udp6sck, network_net_sock_tcpsck, network_softnet_1_total, process_and_context_switch_proc, queue_runq_sz, serial_0_xmtin |
| pcap | 15 | Header_Length, IAT, IPv, Max, Min, Number, Rate, Std, TCP, Telnet, Time_To_Live, Tot_sum, UDP, ack_flag_number, syn_flag_number |

Nguồn: `outputs/results/offline/select/selected_features.json` (100 đặc trưng). Các tệp khác: `rankings.csv` (thứ hạng
theo từng tiêu chí), `stability.csv` (Nogueira, Jaccard), `test.csv` (kiểm thử một lần), `length_flags.csv` (tương quan
với số dòng). Tái lập: `python src/run_offline.py --steps select`; bảng 2 × 2 (Bảng 3.3): `--steps validity3`.

## Phụ lục E. Xử lý giá trị thiếu và vô cực

Không có bước nào loại dòng vì giá trị thiếu. Giá trị thiếu được xử lý ở sáu chỗ (Bảng E.1).

*Bảng E.1: Các chỗ xử lý giá trị thiếu và vô cực trong mã nguồn*

| # | Vị trí | Việc làm | Lý do |
|---|---|---|---|
| 1 | `src/offline/features.py` dòng 91–96 (`_aggs`) | sar, pcap: ô vô cực hoặc NaN được coi là thiếu trước khi tính mean, std, max | ví dụ cột pcap Rate bằng vô cực khi chia cho 0 |
| 2 | `src/offline/features.py` dòng 206–208 và 304–305 | strace: lời gọi không có cột ở một kiến trúc được điền 0 (bảng cả lần chạy và bảng theo mốc) | không có cột nghĩa là lời gọi không xảy ra |
| 3 | `src/offline/data.py` dòng 51–56 (`aligned`) | loại Hash thiếu một trong ba nguồn hoặc nhãn Unknown | so sánh ba nguồn trên cùng tập mẫu (mục 2.1.6) |
| 4 | `src/offline/exp_select.py` dòng 43–46 (`_informative`) | bỏ đặc trưng toàn thiếu hoặc hằng không có giá trị thiếu; giữ đặc trưng hằng có giá trị thiếu | cây tách được theo có / không có giá trị |
| 5 | `src/offline/exp_select.py` dòng 80 và 97 | điền trung vị chỉ để tính thông tin tương hỗ và tương quan Spearman | hai phép đo không nhận giá trị thiếu; dữ liệu huấn luyện không đổi |
| 6 | `src/offline/zoo.py` dòng 39–50 | hồi quy logistic, cây quyết định, Random Forest: điền trung vị học trên tập huấn luyện; XGBoost, LightGBM giữ giá trị thiếu | hai thư viện tăng cường gradient xử lý giá trị thiếu trong thuật toán |

Bộ đếm sar không có ở một kiến trúc không được điền 0 như strace: cột không có nghĩa là bộ đếm không tồn tại trên phần
cứng giả lập, không phải giá trị 0 (mục 2.1.5).

## Phụ lục F. Miền giá trị và phân bố của các cột

Script `docs/review/scripts/tamhv14_domain.py` đọc 12 tệp parquet và ghi cho mỗi cột (theo nguồn và kiến trúc): kiểu dữ
liệu, số ô thiếu, NaN, vô cực, nhỏ nhất, lớn nhất, phân vị 1 / 50 / 99, tỉ lệ ô bằng 0, số Hash có giá trị khác 0, phân
bố theo nhóm nhãn, và mô tả của tác giả trong `description.xlsx`. Đầu ra ở `docs/review/tamhv14_domain/`
(`tamhv14_columns.csv`: 2.325 cột; `tamhv14_distribution.csv`; `tamhv14_sparse_columns.csv`; `tamhv14_truncated_23.csv`).

*Bảng F.1: Số cột theo nguồn và kiến trúc (cột số / cột chuỗi, chưa tính ba cột chung)*

| Nguồn | ARM | MIPS | MIPSEL | x86 |
|---|---|---|---|---|
| strace | 131 / 0 | 127 / 0 | 129 / 0 | 132 / 0 |
| sar | 444 / 16 | 374 / 17 | 374 / 17 | 375 / 33 |
| pcap | 39 / 0 | 39 / 0 | 39 / 0 | 39 / 0 |

*Bảng F.2: 23 cột strace bị cắt cụt tên (24 cặp cột – kiến trúc)*

| Cột | Kiến trúc | Miền giá trị | Số dòng khác 0 | Hash: nhãn | Số dòng của Hash | Tên đầy đủ có thể |
|---|---|---|---|---|---|---|
| `Call_cloc` | ARM | {0, 1} | 1 | 73ae75f7: Benign | 3.879 | clock_gettime |
| `Call_g` | ARM | {0, 1} | 1 | 71ba2e9b: Mirai | 3.236 | 14 ứng viên |
| `Call_ge` | ARM | {0, 1} | 2 | 5baaa1df: Mirai; 15719089: Mirai | 3.220; 3.106 | 14 ứng viên |
| `Call_get` | ARM | {0, 1} | 2 | 54640feb: Mirai; 0ad3d4a0: Mirai | 3.105; 3.403 | 14 ứng viên |
| `Call_gett` | ARM | {0, 1} | 2 | ea812e83: Mirai; f395406e: Mirai | 2.439; 6.383 | gettid, gettimeofday |
| `Call_getti` | ARM | {0, 1} | 1 | 2711b285: Mirai | 4.732 | gettid, gettimeofday |
| `Call_gettime` | ARM | {0, 1} | 1 | b06692c1: Mirai | 45.349 | gettimeofday |
| `Call_na` | ARM | {0, 1} | 1 | b1a3a339: Mirai | 157 | nanosleep |
| `Call_readlin` | ARM | {0, 1} | 1 | a13c6c32: Mirai | 2.952 | readlink |
| `Call_rt_` | ARM | {0, 1} | 1 | 7ba04865: Mirai | 3.150 | rt_sigaction, rt_sigprocmask, rt_sigreturn |
| `Call_rt_sigact` | ARM | {0, 1} | 1 | b41f4a2e: Mirai | 244 | rt_sigaction |
| `Call_socke` | ARM | {0, 1} | 1 | 5d17639f: Mirai | 3.059 | socket |
| `Call_rt_si` | MIPS | {0, 1} | 1 | d153a697: DarkNexus | 324 | 4 ứng viên |
| `Call_setso` | MIPS | {0, 1} | 1 | 1d944984: Benign | 308 | setsockopt |
| `Call_wri` | MIPS | {0, 1} | 1 | 4bbe96b9: Mirai | 602 | write, writev |
| `Call_fc` | x86 | {0, 1} | 1 | ee1a5f58: Mirai | 2.635 | fcntl, fcntl64 |
| `Call_g` | x86 | {0, 1} | 1 | 610d50e1: DarkNexus | 36.450 | 14 ứng viên |
| `Call_getd` | x86 | {0, 1} | 1 | 54bb2281: Mirai | 1.622 | getdents, getdents64 |
| `Call_ioct` | x86 | {0, 1} | 1 | 5036306b: Mirai | 112.261 | ioctl |
| `Call_r` | x86 | {0, 1} | 1 | 0aecb650: Mirai | 7.118 | 13 ứng viên |
| `Call_re` | x86 | {0, 1} | 1 | 732e8dac: Mirai | 4.317 | 8 ứng viên |
| `Call_rt_sig` | x86 | {0, 1} | 1 | 109bfa41: Mirai | 4.735 | 4 ứng viên |
| `Call_s` | x86 | {0, 1} | 1 | b70380af: Mirai | 1.375 | 25 ứng viên |
| `Call_tim` | x86 | {0, 1} | 2 | 04623ccf: Mirai; 4b4f335d: Mirai | 4.526; 3.400 | time, times |

Nguồn: `docs/review/tamhv14_domain/tamhv14_truncated_23.csv`. Mọi giá trị khác 0 nằm ở dòng cuối của Hash tương ứng.
Tái lập: `python docs/review/scripts/tamhv14_domain.py`.

## Phụ lục G. Chuẩn hóa tên cột lời gọi hệ thống

Hai quy tắc (mục 2.1.4): (1) cắt theo mẫu: bỏ dấu `_` ở đầu, tiền tố `rt_`, hậu tố `_time64`, hậu tố `32`, `64`; (2) tra
bảng bí danh trong `src/offline/features.py` (`_ALIASES`, hàm `semantic_name`). Trong 181 tên gốc của bốn kiến trúc,
23 tên bị bỏ (cắt cụt), 121 tên giữ nguyên và 37 tên được đổi (Bảng G.1).

*Bảng G.1: Các tên lời gọi hệ thống được đổi khi chuẩn hóa*

| Tên gốc | Tên chung | Có ở kiến trúc | Quy tắc | Căn cứ |
|---|---|---|---|---|
| `chown32` | `chown` | ARM, x86 | bỏ "32" | chown(2) |
| `geteuid32` | `geteuid` | ARM, x86 | bỏ "32" | getuid(2) |
| `getgid32` | `getgid` | ARM, x86 | bỏ "32" | getgid(2) |
| `getuid32` | `getuid` | ARM, x86 | bỏ "32" | getuid(2) |
| `setgid32` | `setgid` | ARM, x86 | bỏ "32" | setgid(2) |
| `setresuid32` | `setresuid` | ARM, x86 | bỏ "32" | setresuid(2) |
| `setuid32` | `setuid` | ARM, x86 | bỏ "32" | setuid(2) |
| `_llseek` | `lseek` | ARM, MIPS, MIPSEL, x86 | bỏ "_" đầu; bí danh llseek -> lseek | llseek(2) |
| `clock_gettime64` | `clock_gettime` | MIPS, MIPSEL, x86 | bỏ "64" | glibc sysdeps/unix/sysv/linux/clock_gettime.c; description.xlsx |
| `clock_nanosleep_time64` | `clock_nanosleep` | MIPS, MIPSEL, x86 | bỏ "_time64" | glibc sysdeps/unix/sysv/linux/clock_nanosleep.c; description.xlsx |
| `fcntl64` | `fcntl` | ARM, MIPS, MIPSEL, x86 | bỏ "64" | fcntl(2) |
| `fstat64` | `fstat` | ARM, MIPSEL, x86 | bỏ "64" | stat(2) |
| `ftruncate64` | `ftruncate` | MIPS, MIPSEL, x86 | bỏ "64" | truncate(2) |
| `getdents64` | `getdents` | ARM, MIPS, MIPSEL, x86 | bỏ "64" | getdents(2) |
| `lstat64` | `lstat` | ARM | bỏ "64" | stat(2) |
| `mmap2` | `mmap` | ARM, MIPS, MIPSEL, x86 | bí danh mmap2 -> mmap | mmap2(2) |
| `sendfile64` | `sendfile` | ARM, MIPS, MIPSEL, x86 | bỏ "64" | sendfile(2) |
| `stat64` | `stat` | ARM | bỏ "64" | stat(2) |
| `statfs64` | `statfs` | ARM, MIPS, MIPSEL, x86 | bỏ "64" | statfs(2) |
| `truncate64` | `truncate` | x86 | bỏ "64" | truncate(2) |
| `epoll_pwait` | `epoll_wait` | ARM, MIPS, MIPSEL, x86 | bí danh epoll_pwait -> epoll_wait | epoll_wait(2); description.xlsx |
| `fstatat64` | `fstat` | ARM | bỏ "64"; bí danh fstatat -> fstat | glibc sysdeps/unix/sysv/linux/fstat64.c; stat(2); description.xlsx |
| `inotify_init1` | `inotify_init` | MIPSEL | bí danh inotify_init1 -> inotify_init | inotify_init(2); description.xlsx |
| `openat` | `open` | ARM | bí danh openat -> open | open(2); description.xlsx |
| `pipe2` | `pipe` | ARM, MIPS, MIPSEL, x86 | bí danh pipe2 -> pipe | pipe(2); description.xlsx |
| `umount2` | `umount` | ARM, MIPS, MIPSEL | bí danh umount2 -> umount | umount(2); description.xlsx |
| `unlinkat` | `unlink` | ARM | bí danh unlinkat -> unlink | unlink(2); description.xlsx |
| `_newselect` | `select` | ARM, MIPS, MIPSEL, x86 | bỏ "_" đầu; bí danh newselect -> select | syscalls(2) |
| `pread64` | `pread` | MIPSEL, x86 | bỏ "64" | pread(2) |
| `prlimit64` | `prlimit` | MIPS, MIPSEL, x86 | bỏ "64" | getrlimit(2) |
| `pwrite64` | `pwrite` | x86 | bỏ "64" | pread(2) |
| `ugetrlimit` | `getrlimit` | ARM, x86 | bí danh ugetrlimit -> getrlimit | syscalls(2) |
| `set_tls` | `set_thread_area` | ARM | bí danh set_tls -> set_thread_area | syscalls(2); glibc TLS_INIT_TP: arm/tls.h; description.xlsx |
| `rt_sigaction` | `sigaction` | ARM, MIPS, MIPSEL, x86 | bỏ "rt_" | sigaction(2) |
| `rt_sigprocmask` | `sigprocmask` | ARM, MIPS, MIPSEL, x86 | bỏ "rt_" | sigprocmask(2) |
| `rt_sigreturn` | `sigreturn` | ARM, MIPS, MIPSEL, x86 | bỏ "rt_" | sigreturn(2) |
| `rt_sigsuspend` | `sigsuspend` | MIPS, MIPSEL, x86 | bỏ "rt_" | sigsuspend(2) |

Nguồn: `docs/review/tamhv14_rename/tamhv14_names.csv` (đủ 181 tên); câu trích nguyên văn của từng căn cứ ở
`tamhv14_sources.csv`; dạng so sánh trước – sau ở `tamhv14_rename_diff.txt`. Căn cứ man-pages đọc ở phiên bản mã nguồn
commit `ae6b2218`, glibc ở commit `04e750e7`. Tái lập: `python docs/review/scripts/tamhv14_rename_table.py`.

## Phụ lục H. Họ dưới 10 mẫu

Script `docs/review/scripts/tamhv14_rare_families.py` (đầu ra `docs/review/tamhv14_rare_families/`) tái lập Bảng 2.10,
2.11 và thử nghiệm gộp ba họ Tsunami, Agent, Rudedevil thành một lớp "hiếm" (bài toán 6 lớp):

- Học trên tập huấn luyện (5 Hash hiếm), chấm tập kiểm thử (không có Hash hiếm): 0
  Hash kiểm thử bị đoán là lớp hiếm; macro-F1 của 5 lớp lớn 0,7951 →
  0,8423, nhưng chỉ do 6 Hash đổi dự đoán;
  khoảng tin cậy 95% của chênh lệch (bootstrap ghép cặp 1.000 lần) là [-0,006; 0,106], chứa 0.
- Bỏ lần lượt từng Hash hiếm ra khỏi tập học: 0/6 Hash được đoán đúng lớp hiếm.

Tái lập: `python docs/review/scripts/tamhv14_rare_families.py`.

## Phụ lục I. Hợp cột bốn kiến trúc

Script `docs/review/scripts/tamhv14_crossarch_consistency.py` (đầu ra `docs/review/tamhv14_crossarch/`) kiểm hai điều
kiện Đ1, Đ2 (mục 2.1.5) cho từng cột: `tamhv14_sets.csv` (Bảng 2.8), `tamhv14_sar_identity.csv` (thiết bị ứng với mỗi
chỉ số, đủ các nhóm), `tamhv14_sar_columns.csv` (phân loại từng cột sar), `tamhv14_domain_cross.csv` (khoảng giá trị
giữa các kiến trúc), `tamhv14_model_usage.csv` (đặc trưng sar trong bộ K\* và trong 50 đặc trưng SHAP cao nhất).

Bảng I.1 kiểm tra việc ghép sai thiết bị có phải nguồn gốc của dấu vết môi trường trong sar hay không, bằng cùng các đầu
dò của thử nghiệm kiểm tra dữ liệu (LightGBM, học trên tập huấn luyện, chấm tập kiểm thử), chỉ đổi tập cột sar.

*Bảng I.1: Đầu dò trên các tập cột sar*

| Đầu dò (macro-F1 kiểm thử) | Toàn bộ sar (1.500 đặc trưng) | Giao cột (939 đặc trưng) | Đ1 (738 đặc trưng) | Đ1 + Đ2 (642 đặc trưng) | Chỉ cột lệch (201 đặc trưng) |
|---|---|---|---|---|---|
| Đoán kiến trúc | 1,0000 | 1,0000 | 1,0000 | 0,9570 | 0,9041 |
| Lành tính / Mirai, toàn bộ dữ liệu | 0,9985 | 0,9988 | 0,9985 | 0,9939 | 0,9775 |
| Lành tính / Mirai, 1 giây sar đầu | 0,9961 | 0,9961 | 0,9951 | 0,9906 | 0,8985 |
| Tháng thu, mã độc ARM | 0,5325 | 0,5317 | 0,5347 | 0,5626 | 0,5520 |

Nguồn: `docs/review/tamhv14_sar_probe/tamhv14_probe.csv`. Đ1: bỏ cột theo chỉ số khác thiết bị và cột định danh; Đ1 + Đ2:
bỏ thêm cột có khoảng giá trị rời nhau giữa các kiến trúc. Tái lập:
`python docs/review/scripts/tamhv14_crossarch_consistency.py`, `python docs/review/scripts/tamhv14_sar_probe.py`.

## Phụ lục J. Phát hiện trực tuyến: mô hình theo mốc và ngưỡng α

Script `docs/review/scripts/tamhv14_online.py` nạp bộ mô hình đã lưu (`outputs/models/shortcut/bo100_nosar/bundle_mirai.pkl`),
chấm lại 2.670 Hash Benign và Mirai của tập kiểm định bằng đúng mã của máy biên, tính b, r, r_min, chọn lại α và kiểm tra
r ≤ α tương đương p > t_h (35.117/35.117 lần chấm). Đầu ra ở `docs/review/tamhv14_online/`.

*Bảng J.1: 16 mô hình theo mốc của cấu hình bo100_nosar*

| Mô hình | Nguồn | Mốc | Số đặc trưng | n (tập hiệu chỉnh) | t_h |
|---|---|---|---|---|---|
| pcap-1 | pcap | 1 | 117 | 1.491 | 0,9999 |
| pcap-2 | pcap | 2 | 117 | 1.491 | 0,9971 |
| pcap-5 | pcap | 5 | 117 | 1.491 | 0,9909 |
| pcap-10 | pcap | 10 | 117 | 1.491 | 0,9980 |
| pcap-20 | pcap | 20 | 117 | 1.491 | 0,9936 |
| pcap-50 | pcap | 50 | 117 | 1.491 | 0,9988 |
| strace-1 | strace | 1 | 399 | 1.167 | 0,9996 |
| strace-2 | strace | 2 | 399 | 1.167 | 0,9991 |
| strace-5 | strace | 5 | 399 | 1.167 | 0,9991 |
| strace-10 | strace | 10 | 399 | 1.167 | 0,9997 |
| strace-20 | strace | 20 | 399 | 1.167 | 0,9995 |
| strace-50 | strace | 50 | 399 | 1.167 | 0,9999 |
| strace-100 | strace | 100 | 399 | 1.167 | 0,9997 |
| strace-200 | strace | 200 | 399 | 1.167 | 0,9989 |
| strace-500 | strace | 500 | 399 | 1.167 | 0,0142 |
| strace-1000 | strace | 1.000 | 399 | 1.167 | 0,0041 |

*Bảng J.2: Ngưỡng α theo mức báo nhầm τ (tập kiểm định)*

| τ | k | α | b tối đa được báo (pcap / strace) | Báo nhầm | Phát hiện |
|---|---|---|---|---|---|
| 1% | 14 | 0,00134 | 0 / 0 | 10/1.491 | 1.076/1.179 |
| 2% | 29 | 0,00335 | 3 / 2 | 28/1.491 | 1.096/1.179 |
| 5% | 74 | 0,00685 | 9 / 6 | 72/1.491 | 1.108/1.179 |

Nguồn: `tamhv14_models.csv`, `tamhv14_alpha_by_target.csv`. Tái lập: `python docs/review/scripts/tamhv14_online.py`.

## Phụ lục K. Kết quả trực tuyến

Script `docs/review/scripts/tamhv14_online_results.py` tính lại Bảng 3.5–3.8 từ nhật ký máy biên, 80 luồng NDJSON gốc của
lần chạy thật 03/11 và kết quả phát lại các đợt sandbox. Đầu ra ở `docs/review/tamhv14_online_results/`.

*Bảng K.1: Phát lại và chạy thật theo kiến trúc (cấu hình bo100_nosar, luật any)*

| Đợt | Chỉ số | ARM | MIPS | MIPSEL | x86 | Tổng |
|---|---|---|---|---|---|---|
| 29/10 | Báo nhầm, lành tính | 4/10 | 0/10 | 0/10 | 1/10 | 5/40 |
| 29/10 | Phát hiện, Mirai | 10/10 | 9/9 | 9/9 | 9/9 | 37/37 |
| 02/11 | Báo nhầm, lành tính | 4/10 | 1/10 | 2/10 | 2/10 | 9/40 |
| 02/11 | Phát hiện, Mirai | 67/72 | 72/72 | 72/72 | 70/72 | 281/288 |
| 03/11 | Báo nhầm, lành tính | 8/10 | 0/10 | 0/10 | 2/10 | 10/40 |
| 03/11 | Phát hiện, Mirai | 9/10 | 9/9 | 9/9 | 9/9 | 36/37 |

Nguồn: `docs/review/tamhv14_online_results/tamhv14_replay.csv`. Tái lập kết quả phát lại một đợt:
`python src/realtime/exp_sandbox_live.py --batch outputs/results/sandbox/<đợt>/runs --model-dir outputs/models/shortcut/bo100_nosar`;
tổng hợp: `python docs/review/scripts/tamhv14_online_results.py`.

## Phụ lục L. Định dạng luồng sự kiện NDJSON

Định nghĩa ở `emu/sandbox/cli/edge_ndjson.py`. Mỗi sự kiện là một dòng JSON, luôn có các trường `v`, `type`, `chip`,
`slot`, `run_id` và `t_host` (giờ của máy Ubuntu).

*Bảng L.1: Các loại sự kiện và trường riêng*

| type | Trường riêng |
|---|---|
| run_start | `sha256`, `run_kind`, `cfg`, `t_exec_host`: thời điểm gửi lệnh chạy mẫu, là mốc 0 của thời gian phát hiện |
| strace | `seq`, `line` (dòng nguyên văn của `strace -f -tt -T -y -yy`), `t_guest` |
| sar | `seq`, `t_guest`, `row` (một dòng sar đã giải mã, đúng tên cột của bộ dữ liệu) |
| pcap_window | `seq`, `row` (39 đặc trưng của cửa sổ 10 gói), `t_pkt_last` |
| heartbeat | số sự kiện đã phát, `dropped` |
| run_end | `reason`, tổng số sự kiện, `verified` |

Thời gian phát hiện được tính bằng `t_host` − `t_exec_host`, không dùng giờ của máy IoT, vì đồng hồ máy giả lập trôi từ −3
đến +14 giây trong một lần chạy khi nhiều máy chạy cùng lúc.
