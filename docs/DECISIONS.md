# Quyết định chung của nhóm

> Quyết định ảnh hưởng cả nhóm (data split, feature set, metric, phạm vi). Thêm qua PR, cần 1 người review.
> Mới nhất ở **trên cùng**. Lý do chi tiết để trong journal của người đề xuất.

| # | Ngày | Quyết định | Lý do ngắn | Người đề xuất | Chi tiết |
|---|------|-----------|-----------|---------------|----------|
| D6 | 2026-10-21 | Feature selection chỉ trên train (CV) + chọn K trên validation; test mở 1 lần | Chọn feature bằng SHAP/permutation trên test là data leakage | zantumm | `src/offline/exp_select.py` |
| D5 | 2026-10-20 | Không dùng điểm cao của bài toán binary / Mirai-vs-Benign làm bằng chứng phát hiện hành vi | Benign thu 01/2026, malware thu 2025 → shortcut theo đợt thu thập (2 giây SAR đầu đã đạt TPR 100%) | zantumm | `outputs/results/offline/audit/`, `early/` |
| D4 | 2026-10-20 | Pipeline offline chia train/val/test 64/16/20 theo Hash, cố định `split_offline.json` | Mọi thí nghiệm so được với nhau, không Hash nào ở 2 phía | zantumm | `src/offline/splits.py` |
| D3 | 2026-10-20 | Demo tách B1 host-assisted và B2 chỉ PCAP | Gateway thụ động không thấy strace/SAR | Quang | `journal/quang.md` |
| D2 | 2026-10-20 | Chia theo Hash một lần, ghi `split.json` + `split_id`, LSTM dùng chung | So sánh mô hình công bằng (T3) | Quang | `journal/quang.md` |
| D1 | 2026-10-20 | Fit preprocessing (mean NaN, NZV, labels) chỉ trên train → `feature_contract.json` | Tránh leakage, C và Python dùng chung contract | Quang | `journal/quang.md` |
