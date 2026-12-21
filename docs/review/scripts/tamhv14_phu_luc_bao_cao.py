"""
Sinh nội dung phần PHỤ LỤC của báo cáo (docs/review/phu_luc_ban_chot.md) từ phần lời viết sẵn và các tệp kết quả trong
repo, để mọi bảng số trong phụ lục khớp dữ liệu. Danh mục và lệnh tái lập dựa trên docs/review/tamhv14_phu_luc.md
(bước 11 đã duyệt), viết lại theo văn phong báo cáo.

Thuộc phần rà soát báo cáo (docs/review), không phải pipeline.

Chạy (từ gốc repo):  python docs/review/scripts/tamhv14_phu_luc_bao_cao.py
"""
import json
import os
import re

import pandas as pd

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))
R = lambda *p: os.path.join(ROOT, *p)  # noqa: E731
OUT = R("docs", "review", "phu_luc_ban_chot.md")


def vn(x, nd=3):
    s = f"{x:,.{nd}f}"
    return s.replace(",", "§").replace(".", ",").replace("§", ".")


def vi(x):
    return f"{int(x):,}".replace(",", ".")


def table(header, rows):
    out = ["| " + " | ".join(header) + " |", "|" + "---|" * len(header)]
    out += ["| " + " | ".join(str(c).replace("|", "\\|") for c in r) + " |" for r in rows]
    return "\n".join(out)


def src_label(code):
    s = pd.read_csv(R("docs", "review", "tamhv14_rename", "tamhv14_sources.csv")).set_index("ma")
    parts = []
    for c in [x.strip() for x in code.split(";")]:
        if c == "D1":
            parts.append("description.xlsx")
        elif c in s.index:
            parts.append(str(s.at[c, "tai_lieu"]).split(" dòng")[0])
        else:
            parts.append(c)
    return "; ".join(dict.fromkeys(parts))


def bang_ten_doi():
    n = pd.read_csv(R("docs", "review", "tamhv14_rename", "tamhv14_names.csv"))
    d = n[n.xu_ly == "đổi tên"].sort_values(["nhom", "ten_goi_goc"])
    arch = lambda r: ", ".join(a for a in ("ARM", "MIPS", "MIPSEL", "x86") if r[a] == 1)  # noqa: E731
    rows = [(f"`{r.ten_goi_goc}`", f"`{r.ten_chung}`", arch(r), r.quy_tac, src_label(r.can_cu)) for _, r in d.iterrows()]
    return table(["Tên gốc", "Tên chung", "Có ở kiến trúc", "Quy tắc", "Căn cứ"], rows), len(rows)


def bang_cat_cut():
    t = pd.read_csv(R("docs", "review", "tamhv14_domain", "tamhv14_truncated_23.csv"))
    rows = []
    for _, r in t.iterrows():
        cand = r.candidate_full_names if r.n_candidates <= 3 else f"{int(r.n_candidates)} ứng viên"
        lab = re.sub(r";\s*", "; ", str(r.labels)).replace(":", ": ")
        lens = "; ".join(vi(x) for x in re.split(r";\s*", str(r.record_length)))
        rows.append((f"`{r.column}`", r.arch, "{0, 1}", int(r.n_rows_nonzero), lab, lens, cand))
    return table(["Cột", "Kiến trúc", "Miền giá trị", "Số dòng khác 0", "Hash: nhãn", "Số dòng của Hash", "Tên đầy đủ có thể"],
                 rows)


def bang_cot_theo_nguon():
    s = json.load(open(R("docs", "review", "tamhv14_domain", "tamhv14_summary.json"), encoding="utf-8"))["n_columns"]
    rows = []
    for src in ("strace", "sar", "pcap"):
        rows.append([src] + [f"{s[f'{src}/{a}']['số']} / {s[f'{src}/{a}']['chuỗi']}" for a in ("ARM", "MIPS", "MIPSEL", "x86")])
    return table(["Nguồn", "ARM", "MIPS", "MIPSEL", "x86"], rows)


def bang_duong_k():
    k = pd.read_csv(R("outputs", "results", "offline", "select", "k_curve.csv"))
    p = k.pivot(index="K", columns="ranking", values="val_macro_f1")
    rows = [(vi(K), vn(p.at[K, "mi"]), vn(p.at[K, "gain"]), vn(p.at[K, "shap"]), vn(p.at[K, "dong_thuan_da_tia"]))
            for K in p.index]
    return table(["K", "Thông tin tương hỗ", "Gain", "mean\\|SHAP\\|", "Đồng thuận (đã tỉa)"], rows)


def bang_cau_hinh_gon():
    c = pd.read_csv(R("outputs", "results", "offline", "select", "compact.csv"))
    rows = [(r.config, vn(r.val_macro_f1), vi(round(r.size_kb)), vn(r.lat_p50_ms, 2)) for r in c.itertuples()]
    return table(["Cấu hình (100 đặc trưng)", "Macro-F1 kiểm định", "Kích thước (KB)", "Độ trễ p50 (ms)"], rows)


def bang_dac_trung_k():
    f = json.load(open(R("outputs", "results", "offline", "select", "selected_features.json")))["selected_features"]
    base = lambda p: sorted({x.rsplit("_", 1)[0][len(p) + 1:] for x in f if x.startswith(p + "_")})  # noqa: E731
    st = [x.replace("sem_", "") for x in base("strace")]
    return table(["Nguồn", "Số", "Lời gọi / bộ đếm / trường cần thu"],
                 [("strace", len(st), ", ".join(st)), ("sar", len(base("sar")), ", ".join(base("sar"))),
                  ("pcap", len(base("pcap")), ", ".join(base("pcap")))])


def bang_sar_probe():
    p = pd.read_csv(R("docs", "review", "tamhv14_sar_probe", "tamhv14_probe.csv"))
    name = {"kien_truc": "Đoán kiến trúc", "mirai_ca_lan": "Lành tính / Mirai, toàn bộ dữ liệu",
            "mirai_1_giay": "Lành tính / Mirai, 1 giây sar đầu", "thang_ARM": "Tháng thu, mã độc ARM"}
    sets = ["toan_bo", "giao", "D1", "D1_D2", "lech"]
    rows = []
    for d, lab in name.items():
        g = p[p.dau_do == d].set_index("tap")
        rows.append([lab] + [vn(g.at[s, "macro_f1"], 4) for s in sets])
    nf = p[p.dau_do == "kien_truc"].set_index("tap").n_features
    head = ["Đầu dò (macro-F1 kiểm thử)"] + [f"{t} ({vi(nf[s])} đặc trưng)" for t, s in
                                              zip(["Toàn bộ sar", "Giao cột", "Đ1", "Đ1 + Đ2", "Chỉ cột lệch"], sets)]
    return table(head, rows)


def bang_mo_hinh():
    m = pd.read_csv(R("docs", "review", "tamhv14_online", "tamhv14_models.csv"))
    rows = [(r.model, r.source, vi(r.h), vi(r.n_features), vi(r.n_calibration), vn(r.t_max_benign_p, 4)) for r in m.itertuples()]
    return table(["Mô hình", "Nguồn", "Mốc", "Số đặc trưng", "n (tập hiệu chỉnh)", "t_h"], rows)


def bang_tau():
    a = pd.read_csv(R("docs", "review", "tamhv14_online", "tamhv14_alpha_by_target.csv"))
    rows = [(f"{vn(100 * r.tau, 0)}%", vi(r.k), vn(r.alpha, 5), f"{r.b_allowed_pcap} / {r.b_allowed_strace}",
             f"{vi(r.false_alarm)}/{vi(r.n_benign)}", f"{vi(r.detected)}/{vi(r.n_mirai)}") for r in a.itertuples()]
    return table(["τ", "k", "α", "b tối đa được báo (pcap / strace)", "Báo nhầm", "Phát hiện"], rows)


def bang_phat_lai():
    r = pd.read_csv(R("docs", "review", "tamhv14_online_results", "tamhv14_replay.csv"))
    rows = []
    for day, lab in (("20261029", "29/10"), ("20261102", "02/11"), ("20261103", "03/11")):
        g = r[r.day.astype(str) == day]
        cell = lambda kind, chip: (lambda x: f"{x.alarm_any.iloc[0]}/{x.n.iloc[0]}" if len(x) else "—")(  # noqa: E731
            g[(g.kind == kind) & (g.chip == chip)])
        for kind, kl in (("benign", "Báo nhầm, lành tính"), ("malware", "Phát hiện, Mirai")):
            rows.append([lab, kl] + [cell(kind, c) for c in ("ARM", "MIPS", "MIPSEL", "x86", "tất cả")])
    return table(["Đợt", "Chỉ số", "ARM", "MIPS", "MIPSEL", "x86", "Tổng"], rows)


def main():
    ten_doi, n_doi = bang_ten_doi()
    rc = json.load(open(R("docs", "review", "tamhv14_rare_families", "tamhv14_summary.json"), encoding="utf-8"))
    ci = rc["family6_tru_family5_macro_f1_ci95_bootstrap"]
    md = f"""# PHỤ LỤC (bản nháp đợt 4c, 21/12/2026)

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
parquet của bộ dữ liệu, đặt sẵn trong `dataset/<kiến trúc>/{{strace,sar,pcap}}.parquet`.

*Bảng A.1: Thư mục mã nguồn*

{table(["Thư mục, tệp", "Vai trò"], [
    ("`src/offline/features.py`", "Tiền xử lý: dựng bảng đặc trưng một dòng mỗi Hash (mục 2.1.3)"),
    ("`src/offline/data.py`, `splits.py`", "Căn chỉnh ba nguồn, lọc bài toán, chia dữ liệu 64/16/20"),
    ("`src/offline/zoo.py`, `metrics.py`", "Sáu mô hình; chỉ số và khoảng tin cậy"),
    ("`src/offline/exp_*.py`", "Các thử nghiệm ngoại tuyến (mỗi tệp một thử nghiệm)"),
    ("`src/run_offline.py`", "Chạy các thử nghiệm ngoại tuyến theo thứ tự"),
    ("`src/realtime/`", "Máy biên: tính đặc trưng theo luồng, luật báo động, phát lại"),
    ("`emu/sandbox/`", "Sandbox bốn kiến trúc và bộ thu thập (Phụ lục B)"),
    ("`docs/review/scripts/`", "Script kiểm tra và tổng hợp số liệu cho báo cáo (Phụ lục F–K)")])}

**Lệnh chung.**

> `pip install -r src/requirements.txt`

> `python src/run_offline.py` (các bước mặc định; `--steps <tên>` để chạy một bước, ví dụ `--steps select`)

> `cd src && python -m offline.exp_shortcut` (thử nghiệm cấu hình trực tuyến, lưu bộ mô hình `bo100_nosar`)

*Bảng A.2: Nguồn của các bảng và hình trong báo cáo*

{table(["Bảng, hình", "Script", "Tệp kết quả"], [
    ("Bảng 1.3", "`src/offline/exp_audit.py`", "`outputs/results/offline/audit/1_counts_full.csv`"),
    ("Bảng 2.2", "`src/offline/features.py`, `data.py`, `splits.py`", "`outputs/results/offline/split_offline.json`"),
    ("Bảng 2.3", "`docs/review/scripts/tamhv14_domain.py`", "`docs/review/tamhv14_domain/`"),
    ("Bảng 2.4–2.6", "`tamhv14_rename_table.py`", "`docs/review/tamhv14_rename/`"),
    ("Bảng 2.8, 2.9", "`tamhv14_crossarch_consistency.py`", "`docs/review/tamhv14_crossarch/`"),
    ("Bảng 2.10, 2.11", "`tamhv14_rare_families.py`", "`docs/review/tamhv14_rare_families/`"),
    ("Bảng 2.12, Hình 2.1, 2.2", "`src/offline/exp_audit.py`; `tamhv14_sar_probe.py`", "`outputs/results/offline/audit/`; `docs/review/tamhv14_sar_probe/`"),
    ("Bảng 2.14", "`src/offline/exp_shortcut.py`", "`outputs/results/offline/shortcut/alarm_val.csv`"),
    ("Bảng 2.15–2.17, Hình 2.3", "`tamhv14_online.py`", "`docs/review/tamhv14_online/`"),
    ("Bảng 2.18, Sơ đồ 2.5", "`src/realtime/live.py`", "`outputs/results/sandbox/20261103/live/live_20261103_111349.jsonl`"),
    ("Bảng 2.19", "thử nghiệm hiệu chỉnh sandbox", "`emu/sandbox/experiments/dns_aaaa_20261029/`, `ntp_x86_20261030/`"),
    ("Bảng 2.21", "`src/realtime/test_stream_features.py`", "`outputs/results/realtime/stream_parity.json`"),
    ("Bảng 3.1, 3.2, Hình 3.1", "`src/offline/exp_benchmark.py`", "`outputs/results/offline/benchmark/`"),
    ("Bảng 3.3", "`src/offline/exp_validity3.py`", "`outputs/results/offline/validity3/design_2x2.csv`"),
    ("Hình 3.2", "`src/offline/exp_explain.py`", "`outputs/results/offline/explain/global_top.csv`"),
    ("Hình 3.3, Phụ lục D", "`src/offline/exp_select.py`", "`outputs/results/offline/select/`"),
    ("Bảng 3.4", "`src/offline/exp_chooseset.py`, `exp_loaosets.py`", "`outputs/results/offline/final_features/`, `loaosets/`"),
    ("Hình 3.4", "`src/offline/exp_early.py`", "`outputs/results/offline/early/horizon_family.csv`"),
    ("Bảng 3.5–3.8, Hình 3.5", "`tamhv14_online_results.py`", "`docs/review/tamhv14_online_results/`"),
    ("Các hình vẽ lại (Sơ đồ 2.1, 2.4, 2.5, 2.7; Hình 2.3, 3.1–3.5)", "`tamhv14_figures.py`", "`docs/review/tamhv14_figures/`")])}

## Phụ lục B. Sandbox và pipeline trực tuyến

Sandbox dựng lại môi trường thu dữ liệu của bộ dữ liệu: bốn loại máy IoT giả lập bằng QEMU và OpenWrt, cùng một máy
biên chấm điểm (mục 2.2.4). Mã điều khiển máy ảo lấy nguyên từ kho sandbox của tác giả bộ dữ liệu [32] (commit
`0ce8796`); các thay đổi được ghi trong `emu/sandbox/worker/CHANGES.md`.

*Bảng B.1: Thành phần của sandbox và pipeline trực tuyến*

{table(["Thành phần", "Tệp"], [
    ("Cài môi trường trong Ubuntu (một lệnh)", "`emu/sandbox/lab.sh install`"),
    ("QEMU 6.2 và tshark 3.6 ghim theo Ubuntu 22.04, kiểm tra SHA-256", "`emu/sandbox/setup/jammy_qemu.sh`, `jammy_packages.txt`, `jammy_qemu_sha256.txt`"),
    ("Biến môi trường, cấu hình", "`emu/sandbox/setup/sandbox_env.sh`, `sandbox.conf.example`, `ram_profile.conf`"),
    ("Mạng cô lập, DNS giả, bộ phản hồi giả lập", "`emu/sandbox/net/sandbox_net.sh`, `responder.conf`"),
    ("Chạy mẫu, thu strace, sar, pcap", "`emu/sandbox/cli/sandbox.py`, `sandbox_worker.sh`, `rt_collect.py`, `realtime.py`"),
    ("Chuyển nhật ký thô thành bảng như bộ dữ liệu", "`emu/sandbox/convert/strace_windows.py`, `pcap_windows.py`, `sar_table.py`"),
    ("Gửi sự kiện NDJSON tới máy biên", "`emu/sandbox/cli/edge_ndjson.py` (Phụ lục L)"),
    ("Máy biên: nhận sự kiện, chấm, báo động", "`src/realtime/live.py`, `stream_features.py`, `stream_policy.py`")])}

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

{table(["Tham số", "Giá trị", "Vị trí trong mã"], [
    ("Seed", "42", "`src/config.py` dòng 214"),
    ("Tách tập kiểm thử / tập kiểm định", "20% / 20% phần còn lại → 64/16/20, phân tầng theo nhãn, theo Hash", "`src/config.py` dòng 95, 215; `src/offline/splits.py` dòng 68–78"),
    ("Mã định danh phép chia", "12c71c5d", "`outputs/results/offline/split_offline.json`"),
    ("Số Hash tối thiểu để một họ là một lớp", "10", "`src/config.py` dòng 216"),
    ("Bootstrap cho khoảng tin cậy 95%", "1.000 lần, theo Hash", "`src/config.py` dòng 218")])}

*Bảng C.2: Sáu mô hình (`src/offline/zoo.py` dòng 36–60, 76)*

{table(["Mô hình", "Tham số", "Trọng số lớp", "Giá trị thiếu"], [
    ("Đa số", "dự đoán lớp nhiều mẫu nhất", "không", "—"),
    ("Hồi quy logistic", "max_iter 2000; chuẩn hóa trung bình 0, độ lệch chuẩn 1", "class_weight balanced", "điền trung vị (học trên tập huấn luyện)"),
    ("Cây quyết định", "độ sâu tối đa 6", "class_weight balanced", "điền trung vị"),
    ("Random Forest", "300 cây, không giới hạn độ sâu", "class_weight balanced", "điền trung vị"),
    ("XGBoost", "300 cây, độ sâu 8, tốc độ học 0,1, tree_method hist", "sample_weight balanced", "xử lý trực tiếp"),
    ("LightGBM", "300 cây, độ sâu 8, num_leaves 31, tốc độ học 0,1, deterministic", "class_weight balanced", "xử lý trực tiếp")])}

Mọi mô hình dùng random_state 42.

*Bảng C.3: Lựa chọn đặc trưng (`src/offline/exp_select.py` dòng 36–40, 151–155, 272–273)*

{table(["Tham số", "Giá trị"], [
    ("Lưới K", "5, 10, 20, 30, 50, 100, 200 và toàn bộ đặc trưng"),
    ("Mô hình dùng trong vòng lặp", "LightGBM 150 cây, tốc độ học 0,2"),
    ("Dung sai chọn K\\* và cấu hình gọn", "0,01 macro-F1"),
    ("Số Hash ước lượng thông tin tương hỗ / SHAP / tương quan Spearman", "4.000 / 1.500 / 5.000"),
    ("Tỉa tương quan", "600 đặc trưng đầu, bỏ khi \\|ρ\\| > 0,95"),
    ("Cấu hình gọn thử", "50, 100, 300 cây × độ sâu 4, 8"),
    ("Bootstrap khoảng tin cậy kiểm thử", "500 lần")])}

*Bảng C.4: Phần trực tuyến*

{table(["Tham số", "Giá trị", "Vị trí trong mã"], [
    ("Mô hình mỗi mốc", "LightGBM 150 cây, tốc độ học 0,2", "`src/offline/exp_stream.py` dòng 83"),
    ("Mốc strace", "1, 2, 5, 10, 20, 50, 100, 200, 500, 1.000 dòng; bỏ 119 dòng đầu", "`src/config.py`; `src/realtime/stream_policy.py` dòng 42"),
    ("Mốc pcap", "1, 2, 5, 10, 20, 50 cửa sổ 10 gói", "`src/config.py`"),
    ("Tập hiệu chỉnh", "Hash lành tính của tập kiểm định (1.491; 1.167 cho mô hình strace)", "`src/realtime/stream_policy.py` lớp `Tail`"),
    ("Mức báo nhầm τ", "1%", "`src/config.py` dòng 225"),
    ("Chọn α", "ba bước ở mục 1.10", "`src/realtime/stream_policy.py` hàm `alpha_for_rate`"),
    ("Luật quyết định", "any", "`src/offline/exp_shortcut.py`")])}

## Phụ lục D. Kết quả lựa chọn đặc trưng

*Bảng D.1: Đường K: macro-F1 trên tập kiểm định theo cách xếp hạng*

{bang_duong_k()}

Nguồn: `outputs/results/offline/select/k_curve.csv`.

*Bảng D.2: Cấu hình gọn trên 100 đặc trưng (tập kiểm định)*

{bang_cau_hinh_gon()}

Nguồn: `outputs/results/offline/select/compact.csv`.

*Bảng D.3: Lời gọi hệ thống, bộ đếm sar và trường pcap cần thu cho bộ K\\* = 100*

{bang_dac_trung_k()}

Nguồn: `outputs/results/offline/select/selected_features.json` (100 đặc trưng). Các tệp khác: `rankings.csv` (thứ hạng
theo từng tiêu chí), `stability.csv` (Nogueira, Jaccard), `test.csv` (kiểm thử một lần), `length_flags.csv` (tương quan
với số dòng). Tái lập: `python src/run_offline.py --steps select`; bảng 2 × 2 (Bảng 3.3): `--steps validity3`.

## Phụ lục E. Xử lý giá trị thiếu và vô cực

Không có bước nào loại dòng vì giá trị thiếu. Giá trị thiếu được xử lý ở sáu chỗ (Bảng E.1).

*Bảng E.1: Các chỗ xử lý giá trị thiếu và vô cực trong mã nguồn*

{table(["#", "Vị trí", "Việc làm", "Lý do"], [
    ("1", "`src/offline/features.py` dòng 91–96 (`_aggs`)", "sar, pcap: ô vô cực hoặc NaN được coi là thiếu trước khi tính mean, std, max", "ví dụ cột pcap Rate bằng vô cực khi chia cho 0"),
    ("2", "`src/offline/features.py` dòng 206–208 và 304–305", "strace: lời gọi không có cột ở một kiến trúc được điền 0 (bảng cả lần chạy và bảng theo mốc)", "không có cột nghĩa là lời gọi không xảy ra"),
    ("3", "`src/offline/data.py` dòng 51–56 (`aligned`)", "loại Hash thiếu một trong ba nguồn hoặc nhãn Unknown", "so sánh ba nguồn trên cùng tập mẫu (mục 2.1.6)"),
    ("4", "`src/offline/exp_select.py` dòng 43–46 (`_informative`)", "bỏ đặc trưng toàn thiếu hoặc hằng không có giá trị thiếu; giữ đặc trưng hằng có giá trị thiếu", "cây tách được theo có / không có giá trị"),
    ("5", "`src/offline/exp_select.py` dòng 80 và 97", "điền trung vị chỉ để tính thông tin tương hỗ và tương quan Spearman", "hai phép đo không nhận giá trị thiếu; dữ liệu huấn luyện không đổi"),
    ("6", "`src/offline/zoo.py` dòng 39–50", "hồi quy logistic, cây quyết định, Random Forest: điền trung vị học trên tập huấn luyện; XGBoost, LightGBM giữ giá trị thiếu", "hai thư viện tăng cường gradient xử lý giá trị thiếu trong thuật toán")])}

Bộ đếm sar không có ở một kiến trúc không được điền 0 như strace: cột không có nghĩa là bộ đếm không tồn tại trên phần
cứng giả lập, không phải giá trị 0 (mục 2.1.5).

## Phụ lục F. Miền giá trị và phân bố của các cột

Script `docs/review/scripts/tamhv14_domain.py` đọc 12 tệp parquet và ghi cho mỗi cột (theo nguồn và kiến trúc): kiểu dữ
liệu, số ô thiếu, NaN, vô cực, nhỏ nhất, lớn nhất, phân vị 1 / 50 / 99, tỉ lệ ô bằng 0, số Hash có giá trị khác 0, phân
bố theo nhóm nhãn, và mô tả của tác giả trong `description.xlsx`. Đầu ra ở `docs/review/tamhv14_domain/`
(`tamhv14_columns.csv`: 2.325 cột; `tamhv14_distribution.csv`; `tamhv14_sparse_columns.csv`; `tamhv14_truncated_23.csv`).

*Bảng F.1: Số cột theo nguồn và kiến trúc (cột số / cột chuỗi, chưa tính ba cột chung)*

{bang_cot_theo_nguon()}

*Bảng F.2: 23 cột strace bị cắt cụt tên (24 cặp cột – kiến trúc)*

{bang_cat_cut()}

Nguồn: `docs/review/tamhv14_domain/tamhv14_truncated_23.csv`. Mọi giá trị khác 0 nằm ở dòng cuối của Hash tương ứng.
Tái lập: `python docs/review/scripts/tamhv14_domain.py`.

## Phụ lục G. Chuẩn hóa tên cột lời gọi hệ thống

Hai quy tắc (mục 2.1.4): (1) cắt theo mẫu: bỏ dấu `_` ở đầu, tiền tố `rt_`, hậu tố `_time64`, hậu tố `32`, `64`; (2) tra
bảng bí danh trong `src/offline/features.py` (`_ALIASES`, hàm `semantic_name`). Trong 181 tên gốc của bốn kiến trúc,
23 tên bị bỏ (cắt cụt), 121 tên giữ nguyên và {n_doi} tên được đổi (Bảng G.1).

*Bảng G.1: Các tên lời gọi hệ thống được đổi khi chuẩn hóa*

{ten_doi}

Nguồn: `docs/review/tamhv14_rename/tamhv14_names.csv` (đủ 181 tên); câu trích nguyên văn của từng căn cứ ở
`tamhv14_sources.csv`; dạng so sánh trước – sau ở `tamhv14_rename_diff.txt`. Căn cứ man-pages đọc ở phiên bản mã nguồn
commit `ae6b2218`, glibc ở commit `04e750e7`. Tái lập: `python docs/review/scripts/tamhv14_rename_table.py`.

## Phụ lục H. Họ dưới 10 mẫu

Script `docs/review/scripts/tamhv14_rare_families.py` (đầu ra `docs/review/tamhv14_rare_families/`) tái lập Bảng 2.10,
2.11 và thử nghiệm gộp ba họ Tsunami, Agent, Rudedevil thành một lớp "hiếm" (bài toán 6 lớp):

- Học trên tập huấn luyện (5 Hash hiếm), chấm tập kiểm thử (không có Hash hiếm): {rc['family6_test_so_hash_doan_hiem']}
  Hash kiểm thử bị đoán là lớp hiếm; macro-F1 của 5 lớp lớn {vn(rc['family5_test_macro_f1'], 4)} →
  {vn(rc['family6_test_macro_f1_5_lop'], 4)}, nhưng chỉ do {rc['family6_so_hash_test_doi_du_doan']} Hash đổi dự đoán;
  khoảng tin cậy 95% của chênh lệch (bootstrap ghép cặp 1.000 lần) là [{vn(ci[0], 3)}; {vn(ci[1], 3)}], chứa 0.
- Bỏ lần lượt từng Hash hiếm ra khỏi tập học: {rc['hiem_loo_dung']}/6 Hash được đoán đúng lớp hiếm.

Tái lập: `python docs/review/scripts/tamhv14_rare_families.py`.

## Phụ lục I. Hợp cột bốn kiến trúc

Script `docs/review/scripts/tamhv14_crossarch_consistency.py` (đầu ra `docs/review/tamhv14_crossarch/`) kiểm hai điều
kiện Đ1, Đ2 (mục 2.1.5) cho từng cột: `tamhv14_sets.csv` (Bảng 2.8), `tamhv14_sar_identity.csv` (thiết bị ứng với mỗi
chỉ số, đủ các nhóm), `tamhv14_sar_columns.csv` (phân loại từng cột sar), `tamhv14_domain_cross.csv` (khoảng giá trị
giữa các kiến trúc), `tamhv14_model_usage.csv` (đặc trưng sar trong bộ K\\* và trong 50 đặc trưng SHAP cao nhất).

Bảng I.1 kiểm tra việc ghép sai thiết bị có phải nguồn gốc của dấu vết môi trường trong sar hay không, bằng cùng các đầu
dò của thử nghiệm kiểm tra dữ liệu (LightGBM, học trên tập huấn luyện, chấm tập kiểm thử), chỉ đổi tập cột sar.

*Bảng I.1: Đầu dò trên các tập cột sar*

{bang_sar_probe()}

Nguồn: `docs/review/tamhv14_sar_probe/tamhv14_probe.csv`. Đ1: bỏ cột theo chỉ số khác thiết bị và cột định danh; Đ1 + Đ2:
bỏ thêm cột có khoảng giá trị rời nhau giữa các kiến trúc. Tái lập:
`python docs/review/scripts/tamhv14_crossarch_consistency.py`, `python docs/review/scripts/tamhv14_sar_probe.py`.

## Phụ lục J. Phát hiện trực tuyến: mô hình theo mốc và ngưỡng α

Script `docs/review/scripts/tamhv14_online.py` nạp bộ mô hình đã lưu (`outputs/models/shortcut/bo100_nosar/bundle_mirai.pkl`),
chấm lại 2.670 Hash Benign và Mirai của tập kiểm định bằng đúng mã của máy biên, tính b, r, r_min, chọn lại α và kiểm tra
r ≤ α tương đương p > t_h (35.117/35.117 lần chấm). Đầu ra ở `docs/review/tamhv14_online/`.

*Bảng J.1: 16 mô hình theo mốc của cấu hình bo100_nosar*

{bang_mo_hinh()}

*Bảng J.2: Ngưỡng α theo mức báo nhầm τ (tập kiểm định)*

{bang_tau()}

Nguồn: `tamhv14_models.csv`, `tamhv14_alpha_by_target.csv`. Tái lập: `python docs/review/scripts/tamhv14_online.py`.

## Phụ lục K. Kết quả trực tuyến

Script `docs/review/scripts/tamhv14_online_results.py` tính lại Bảng 3.5–3.8 từ nhật ký máy biên, 80 luồng NDJSON gốc của
lần chạy thật 03/11 và kết quả phát lại các đợt sandbox. Đầu ra ở `docs/review/tamhv14_online_results/`.

*Bảng K.1: Phát lại và chạy thật theo kiến trúc (cấu hình bo100_nosar, luật any)*

{bang_phat_lai()}

Nguồn: `docs/review/tamhv14_online_results/tamhv14_replay.csv`. Tái lập kết quả phát lại một đợt:
`python src/realtime/exp_sandbox_live.py --batch outputs/results/sandbox/<đợt>/runs --model-dir outputs/models/shortcut/bo100_nosar`;
tổng hợp: `python docs/review/scripts/tamhv14_online_results.py`.

## Phụ lục L. Định dạng luồng sự kiện NDJSON

Định nghĩa ở `emu/sandbox/cli/edge_ndjson.py`. Mỗi sự kiện là một dòng JSON, luôn có các trường `v`, `type`, `chip`,
`slot`, `run_id` và `t_host` (giờ của máy Ubuntu).

*Bảng L.1: Các loại sự kiện và trường riêng*

{table(["type", "Trường riêng"], [
    ("run_start", "`sha256`, `run_kind`, `cfg`, `t_exec_host`: thời điểm gửi lệnh chạy mẫu, là mốc 0 của thời gian phát hiện"),
    ("strace", "`seq`, `line` (dòng nguyên văn của `strace -f -tt -T -y -yy`), `t_guest`"),
    ("sar", "`seq`, `t_guest`, `row` (một dòng sar đã giải mã, đúng tên cột của bộ dữ liệu)"),
    ("pcap_window", "`seq`, `row` (39 đặc trưng của cửa sổ 10 gói), `t_pkt_last`"),
    ("heartbeat", "số sự kiện đã phát, `dropped`"),
    ("run_end", "`reason`, tổng số sự kiện, `verified`")])}

Thời gian phát hiện được tính bằng `t_host` − `t_exec_host`, không dùng giờ của máy IoT, vì đồng hồ máy giả lập trôi từ −3
đến +14 giây trong một lần chạy khi nhiều máy chạy cùng lúc.
"""
    open(OUT, "w", encoding="utf-8").write(md)
    print("[phụ lục]", os.path.relpath(OUT, ROOT))


if __name__ == "__main__":
    main()
