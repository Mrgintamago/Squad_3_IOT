"""
Bước 9 rà soát báo cáo: phần phát hiện trực tuyến (cấu hình bo100_nosar) — tái lập xác suất Mirai p, tỉ lệ vượt r,
ngưỡng α và các bảng minh họa từ mô hình đã lưu, không huấn luyện lại.

Dữ liệu vào:
    outputs/models/shortcut/bo100_nosar/bundle_mirai.pkl   16 mô hình theo mốc + tập hiệu chỉnh (Tail) + α đã chọn
    dataset/*/{pcap,strace}.parquet                         dữ liệu thô của tập kiểm định (split_offline.json)
    outputs/results/offline/shortcut/alarm_val.csv          kết quả gốc của thử nghiệm exp_shortcut (để đối chiếu)

Các việc:
    1. Liệt kê 16 mô hình: nguồn, mốc, n (số Hash lành tính của tập hiệu chỉnh), t (xác suất Mirai lớn nhất của tập
       hiệu chỉnh), α của bundle; kiểm α là số liền dưới 2/1.492.
    2. Tính p cho mọi lần chấm của 2.670 Hash Benign / Mirai của tập kiểm định bằng đúng mã của máy biên
       (realtime/stream_features.py, stream_policy.py): strace bỏ strace_start = 119 dòng đầu; lần chạy ngắn hơn mốc kế
       tiếp được chấm thêm một lần trên toàn bộ dữ liệu đã có. b, r theo (1.1); với Hash lành tính của chính tập hiệu
       chỉnh, không đếm chính Hash đó, giữ mẫu số 1 + n (stream_policy.Tail.pi_loo).
    3. r_min theo Hash; tỉ lệ báo nhầm và phát hiện với α của bundle; đối chiếu alarm_val.csv.
    4. Tính lại α theo ba bước (k = ⌊τ · n⌋, α ngay dưới r_min thứ k + 1) và so với α của bundle.
    5. Kiểm tương đương "r ≤ α" ⇔ "p > t" (t bỏ chính Hash nếu Hash thuộc tập hiệu chỉnh) trên mọi lần chấm.
    6. α khi đổi τ = 1%, 2%, 5%: số b được phép theo nguồn, báo nhầm, phát hiện.
    7. Bảng minh họa nhóm theo mô hình (pcap-20, strace-2): 3 Hash lành tính có xác suất Mirai cao nhất + 5 Hash ví dụ.
    8. Lát cắt các biến thể trực tuyến từ alarm_val.csv (main, bo100, main_nosar, bo100_nosar; luật strace, sar,
       pcap, any) — lý do chốt bo100_nosar.

Đầu ra docs/review/tamhv14_online/:
    tamhv14_models.csv, tamhv14_val_cells.csv, tamhv14_val_runs.csv, tamhv14_alpha_steps.csv,
    tamhv14_alpha_by_target.csv, tamhv14_example_groups.csv, tamhv14_variants.csv, tamhv14_summary.json

Chạy từ gốc repo:  python docs/review/scripts/tamhv14_online.py      (~1 phút; cần bảng đặc trưng trong outputs/cache,
                   nếu chưa có thì offline.features tự dựng, ~5 phút)
"""

import json
import os
import sys
import time

import numpy as np
import pandas as pd

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))
sys.path[:0] = [os.path.join(ROOT, "src"), os.path.join(ROOT, "src", "realtime")]

import joblib  # noqa: E402

import stream_features as SF  # noqa: E402
import stream_policy as P  # noqa: E402
from offline import data, features as F  # noqa: E402

BUNDLE = os.path.join(ROOT, "outputs", "models", "shortcut", "bo100_nosar", "bundle_mirai.pkl")
SPLIT = os.path.join(ROOT, "outputs", "results", "offline", "split_offline.json")
ALARM_VAL = os.path.join(ROOT, "outputs", "results", "offline", "shortcut", "alarm_val.csv")
OUT = os.path.join(ROOT, "docs", "review", "tamhv14_online")
EXAMPLES = ["0a12a110", "01233770", "03451da0", "00cabfa8", "2afcc732"]
EXAMPLE_MODELS = [("pcap", 20), ("strace", 2)]
TARGETS = (0.01, 0.02, 0.05)


def _val_frame() -> pd.DataFrame:
    sp = json.load(open(SPLIT, encoding="utf-8"))
    full = data.aligned(F.load_full())
    v = full[full["Hash"].isin(set(sp["val"])) & full["MalwareFamily"].isin(["Benign", "Mirai"])]
    return v[["Hash", "Arch", "MalwareFamily"]].reset_index(drop=True)


def _score(B: dict, val: pd.DataFrame) -> pd.DataFrame:
    """p cho mọi lần chấm, theo đúng lịch chấm của máy biên (stream_policy.schedule)."""
    start = {"strace": int(B["strace_start"]), "pcap": 0}
    arch_of = val.set_index("Hash")["Arch"].to_dict()
    cells = []
    for arch, g in val.groupby("Arch"):
        for src in ("pcap", "strace"):
            grid, spec = P.GRIDS[src], SF.spec(src, arch)
            runs = SF.load_runs(src, arch, list(g["Hash"]), max_rows=max(grid), start_row=start[src])
            for h, df in runs.items():
                st, X = SF.SourceState(src, arch), spec.rows(df)
                m = len(X)
                for hg in grid:
                    if m >= hg:
                        use = hg
                    elif m > 0 and hg == min(x for x in grid if x > m):
                        use = m                      # chấm thêm lúc kết thúc trên toàn bộ dữ liệu đã có
                    else:
                        break
                    while st.n_rows < use:
                        st.push(X[st.n_rows])
                    cells.append((h, src, hg, use, dict(zip(spec.out_names, st.vector()))))
    out = []
    for (src, hg), _ in pd.DataFrame([(c[1], c[2]) for c in cells]).groupby([0, 1]):
        sel = [c for c in cells if c[1] == src and c[2] == hg]
        M = B["models"][(src, hg)]
        X = pd.DataFrame([c[4] for c in sel]).reindex(columns=M["cols"]).astype("float32")
        if src == "strace":
            X = X.fillna(0.0)                         # như exp_stream._skip_table
        p = M["model"].proba(X, "Mirai")
        out += [(c[0], arch_of[c[0]], src, hg, c[3], float(pv)) for c, pv in zip(sel, p)]
    cells = pd.DataFrame(out, columns=["Hash", "Arch", "source", "h", "rows_used", "p"])
    return cells.merge(val[["Hash", "MalwareFamily"]], on="Hash")


def run() -> dict:
    t0 = time.time()
    os.makedirs(OUT, exist_ok=True)
    B = joblib.load(BUNDLE)
    alpha = float(B["alpha_by_tm"]["U"]["any"])
    models = []
    for (src, hg), M in sorted(B["models"].items(), key=lambda kv: (kv[0][0] != "pcap", kv[0][1])):
        models.append({"model": f"{src}-{hg}", "source": src, "h": hg, "n_calibration": int(M["tail"].n_den),
                       "t_max_benign_p": float(M["tail"].s.max()), "n_features": len(M["cols"])})
    models = pd.DataFrame(models)
    models.to_csv(os.path.join(OUT, "tamhv14_models.csv"), index=False)

    val = _val_frame()
    cells = _score(B, val)
    ben = (cells["MalwareFamily"] == "Benign").to_numpy()
    b, r, t_loo = [], [], []
    for i, row in enumerate(cells.itertuples()):
        tail = B["models"][(row.source, row.h)]["tail"]
        cnt = int(tail.count_ge(row.p)) - (1 if ben[i] else 0)          # không đếm chính Hash lành tính
        b.append(cnt)
        r.append((1 + cnt) / (1 + tail.n_den))
        s = tail.s
        if ben[i]:                                                      # max của tập hiệu chỉnh bỏ chính Hash
            j = int(np.argmin(np.abs(s - row.p)))
            s = np.delete(s, j)
        t_loo.append(float(s.max()))
    cells["b"], cells["r"], cells["t_compare"] = b, r, t_loo
    cells["alarm_r"] = cells["r"] <= alpha
    cells["alarm_p_gt_t"] = cells["p"] > cells["t_compare"]
    cells.to_csv(os.path.join(OUT, "tamhv14_val_cells.csv"), index=False)

    runs = (cells.groupby(["Hash", "Arch", "MalwareFamily"])
            .agg(n_scorings=("r", "size"), n_strace_scorings=("source", lambda s: int((s == "strace").sum())),
                 r_min=("r", "min"), p_max=("p", "max")).reset_index())
    runs["alarm"] = runs["r_min"] <= alpha
    runs.to_csv(os.path.join(OUT, "tamhv14_val_runs.csv"), index=False)

    rb = np.sort(runs.loc[runs["MalwareFamily"] == "Benign", "r_min"].to_numpy())
    rm = runs.loc[runs["MalwareFamily"] == "Mirai", "r_min"].to_numpy()
    n_b = len(rb)
    steps, by_target = [], []
    for tau in TARGETS:
        k = int(np.floor(tau * n_b))
        a = float(np.nextafter(rb[k], -np.inf))
        def bmax(n):
            ok = [bb for bb in range(0, 200) if (1 + bb) / (1 + n) <= a]
            return max(ok) if ok else None
        by_target.append({"tau": tau, "k": k, "r_min_k_plus_1": float(rb[k]),
                          "r_min_k_plus_1_times_1492": float(rb[k] * 1492), "alpha": a,
                          "b_allowed_pcap": bmax(1491), "b_allowed_strace": bmax(1167),
                          "false_alarm": int((rb <= a).sum()), "n_benign": n_b,
                          "detected": int((rm <= a).sum()), "n_mirai": len(rm)})
        if tau == 0.01:
            steps = pd.DataFrame({"rank": np.arange(1, 31), "r_min": rb[:30], "times_1492": rb[:30] * 1492})
    steps.to_csv(os.path.join(OUT, "tamhv14_alpha_steps.csv"), index=False)
    pd.DataFrame(by_target).to_csv(os.path.join(OUT, "tamhv14_alpha_by_target.csv"), index=False)

    ex = []
    for src, hg in EXAMPLE_MODELS:
        g = cells[(cells["source"] == src) & (cells["h"] == hg)]
        top = g[g["MalwareFamily"] == "Benign"].nlargest(3, "p")
        for rank, row in enumerate(top.itertuples(), 1):
            ex.append({"model": f"{src}-{hg}", "part": f"tập hiệu chỉnh, hạng {rank}", "Hash": row.Hash[:8],
                       "label": row.MalwareFamily, "rows_used": row.rows_used, "p": row.p, "b": None, "r": None,
                       "alarm": None})
        for e in EXAMPLES:
            x = g[g["Hash"].str.startswith(e)]
            lab = cells.loc[cells["Hash"].str.startswith(e), "MalwareFamily"]
            if x.empty:
                ex.append({"model": f"{src}-{hg}", "part": "chấm", "Hash": e,
                           "label": lab.iloc[0] if len(lab) else None, "rows_used": 0, "p": None, "b": None,
                           "r": None, "alarm": None})
                continue
            x = x.iloc[0]
            ex.append({"model": f"{src}-{hg}", "part": "chấm", "Hash": e, "label": x["MalwareFamily"],
                       "rows_used": int(x["rows_used"]), "p": x["p"], "b": int(x["b"]), "r": x["r"],
                       "alarm": bool(x["alarm_r"])})
    pd.DataFrame(ex).to_csv(os.path.join(OUT, "tamhv14_example_groups.csv"), index=False)

    av = pd.read_csv(ALARM_VAL)
    var = av[(av["group"] == "tat_ca") & (av["time_model"] == "U")
             & av["fset"].isin(["main", "bo100", "main_nosar", "bo100_nosar"])
             & av["rule"].isin(["strace", "sar", "pcap", "any"])]
    var = var[["fset", "rule", "alpha_exact", "n_benign", "n_false_alarm", "fpr_run", "n_pos", "caught_by_1s",
               "caught_by_2s", "caught_by_10s", "caught_total"]]
    var.to_csv(os.path.join(OUT, "tamhv14_variants.csv"), index=False)
    ref = av[(av["fset"] == "bo100_nosar") & (av["rule"] == "any") & (av["time_model"] == "U")
             & (av["group"] == "tat_ca")].iloc[0]

    rec = by_target[0]
    summary = {
        "bundle": os.path.relpath(BUNDLE, ROOT), "strace_start_rows": int(B["strace_start"]),
        "skip_syscalls": P.SKIP_SYSCALLS, "window": SF.WINDOW,
        "alpha_bundle": alpha, "alpha_is_just_below_2_over_1492": bool(alpha == np.nextafter(2 / 1492, -np.inf)),
        "alpha_recomputed_tau_1pct": rec["alpha"], "alpha_recomputed_equals_bundle": bool(rec["alpha"] == alpha),
        "k_tau_1pct": rec["k"], "r_min_15th_times_1492": rec["r_min_k_plus_1_times_1492"],
        "n_val_hash": {"Benign": int((runs["MalwareFamily"] == "Benign").sum()),
                       "Mirai": int((runs["MalwareFamily"] == "Mirai").sum())},
        "n_scorings": len(cells),
        "false_alarm": f"{int(runs.loc[runs['MalwareFamily'] == 'Benign', 'alarm'].sum())}/{n_b}",
        "detected": f"{int(runs.loc[runs['MalwareFamily'] == 'Mirai', 'alarm'].sum())}/{len(rm)}",
        "reference_alarm_val_csv": {"n_false_alarm": int(ref["n_false_alarm"]), "n_benign": int(ref["n_benign"]),
                                    "caught_total": float(ref["caught_total"]), "n_pos": int(ref["n_pos"])},
        "equivalence_r_le_alpha_vs_p_gt_t": {"n_scorings": len(cells),
                                             "n_disagree": int((cells["alarm_r"] != cells["alarm_p_gt_t"]).sum())},
        "missed_mirai_without_strace_scoring": int(((runs["MalwareFamily"] == "Mirai") & ~runs["alarm"]
                                                    & (runs["n_strace_scorings"] == 0)).sum()),
        "missed_mirai": int(((runs["MalwareFamily"] == "Mirai") & ~runs["alarm"]).sum()),
        "seconds": round(time.time() - t0, 1),
    }
    with open(os.path.join(OUT, "tamhv14_summary.json"), "w", encoding="utf-8") as f:
        json.dump(summary, f, ensure_ascii=False, indent=1)
    print(json.dumps(summary, ensure_ascii=False, indent=1))
    return summary


if __name__ == "__main__":
    run()
