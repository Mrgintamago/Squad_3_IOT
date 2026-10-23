# Quyết định chung của nhóm

> Quyết định ảnh hưởng cả nhóm (data split, feature set, metric, phạm vi). Thêm qua PR, cần 1 người review.
> Mới nhất ở **trên cùng**. Lý do chi tiết để trong journal của người đề xuất.

| # | Ngày | Quyết định | Lý do ngắn | Người đề xuất | Chi tiết |
|---|------|-----------|-----------|---------------|----------|
| D13 | 2026-10-23 | Sandbox chạy trên **1 VM Ubuntu** (4 vCPU, 8 GB): theo đợt từng chip như CIC, tối đa **vCPU − 1 = 3** máy IoT cùng lúc, reset máy sau mỗi mẫu | 4 QEMU trên 4 vCPU (không KVM): boot quá hạn, sar nhảy giây, file pha 2 mất đuôi, realtime trễ (đo 2026-10-22); 3 máy giữ realtime strace ~4 s, sar ~5,5 s | Quang | `emu/sandbox/setup/ram_profile.conf` (`CPU_RESERVE`), `journal/quang.md` |
| D12 | 2026-10-23 | Sandbox **bỏ mẫu họ Unknown** khi xếp hàng (`SKIP_UNKNOWN`) | Khớp `DROP_LABELS` của `src/offline` (17.023 Hash, nhãn khác Unknown) | Quang | `emu/sandbox/cli/sandbox.py` |
| D11 | 2026-10-23 | **Máy biên là VM Ubuntu** chạy sandbox (cùng máy với QEMU), nhận **cả 3 nguồn sống**; `detector.py` trên OpenWrt ARM chỉ pcap (spec 20/10) là thiết kế cũ | Ubuntu đủ thư viện (LightGBM, SHAP) và thấy cả strace/sar; OpenWrt ARM 1 vCPU, Python 3.6 không kịp strace | Quang, Tâm | `emu/sandbox/README.md` mục 2, 7.1; `research_notes/Tâm/kien_truc_pipeline_thoi_gian_thuc.md` mục 6.4, 8 |
| D10 | 2026-10-22 | Sandbox → máy biên: **NDJSON v1** (mục 9 của Tâm); sar gửi bản ghi **đã giải mã** (tên cột dataset), pcap gửi **cửa sổ 10 gói tính sẵn**; mốc 0 của TTD = giờ Ubuntu lúc gửi lệnh `strace ./exec` (`t_exec_host`) | Máy biên không cần `sadf`, không viết lại pcap2csv; đồng hồ máy IoT trôi −3…+14 s khi nhiều QEMU chạy | Quang (cần Tâm duyệt) | `emu/sandbox/cli/edge_ndjson.py`, README sandbox mục 7.1 |
| D9 | 2026-10-22 | Realtime mặc định **đọc RAM QEMU** (không đổi gì trong máy IoT); forwarder `tail \| nc` trong máy chỉ là tuỳ chọn đo | Không lệch sar, không chậm chương trình; agent làm chương trình nặng chậm 7–20 % và lệch ~30 cột mạng sar | Quang | `emu/sandbox/README.md` mục 7.1, `convert/sar_agent.py` |
| D8 | 2026-10-22 | sar giải mã bằng **sadf 12.7.9 trên Ubuntu**, không dùng sysstat trong máy IoT | sysstat trong máy (11.6.0 / 12.7.5) thiếu `memory.shared`, gọi `retrseg` là `retrans`; 12.7.9 ra đúng tập và thứ tự cột dataset cả 4 chip | Quang | `emu/sandbox/setup/build_sadf.sh` |
| D7 | 2026-10-22 | Dữ liệu sandbox khác điều kiện để **tập riêng, không trộn**: mạng giả INetSim, forwarder trong máy, lành tính không do GPT-4.1-mini (`_model-<tên>`), selftest | Mỗi điều kiện đổi phân phối đặc trưng; trộn thì không biết lệch từ đâu | Quang | `emu/sandbox/convert/runs.py` |
| D6 | 2026-10-21 | Feature selection chỉ trên train (CV) + chọn K trên validation; test mở 1 lần | Chọn feature bằng SHAP/permutation trên test là data leakage | Tâm | `src/offline/exp_select.py` |
| D5 | 2026-10-20 | Không dùng điểm cao của bài toán binary / Mirai-vs-Benign làm bằng chứng phát hiện hành vi | Benign thu 01/2026, malware thu 2025 → shortcut theo đợt thu thập (2 giây SAR đầu đã đạt TPR 100%) | Tâm | `outputs/results/offline/audit/`, `early/` |
| D4 | 2026-10-20 | Pipeline offline chia train/val/test 64/16/20 theo Hash, cố định `split_offline.json` | Mọi thí nghiệm so được với nhau, không Hash nào ở 2 phía | Tâm | `src/offline/splits.py` |
| D3 | 2026-10-20 | Demo tách B1 host-assisted và B2 chỉ PCAP | Gateway thụ động không thấy strace/SAR | Quang | `journal/quang.md` |
| D2 | 2026-10-20 | Chia theo Hash một lần, ghi `split.json` + `split_id`, LSTM dùng chung | So sánh mô hình công bằng (T3) | Quang | `journal/quang.md` |
| D1 | 2026-10-20 | Fit preprocessing (mean NaN, NZV, labels) chỉ trên train → `feature_contract.json` | Tránh leakage, C và Python dùng chung contract | Quang | `journal/quang.md` |
