"""
Chấm thử mô hình trực tuyến bo100_nosar trên các Hash bị loại ở bước căn chỉnh (mục 2.1.6).

604 Hash có nhãn bị loại chỉ vì thiếu sar (đủ strace, pcap); cấu hình bo100_nosar không dùng sar nên chấm được. Các Hash
này không thuộc tập huấn luyện, kiểm định hay kiểm thử, cũng không thuộc tập hiệu chỉnh, nên là dữ liệu mô hình chưa
thấy. 2.647 Hash nhãn Unknown không có strace (và không có nhãn) nên không dùng ở đây.

Cách chấm: đúng mã của máy biên, dùng lại hàm _score của tamhv14_online.py (strace bỏ 119 dòng đầu, lịch chấm
stream_policy, chấm thêm một lần lúc kết thúc); b = số Hash của tập hiệu chỉnh có xác suất ≥ p (không có bỏ-chính-nó vì
các Hash này ngoài tập hiệu chỉnh), r = (1 + b)/(1 + n); báo động khi r ≤ α của bundle (luật any).

Tệp này thuộc phần rà soát báo cáo (docs/review), KHÔNG phải một bước của pipeline; không huấn luyện lại.

Đầu ra docs/review/tamhv14_excluded_online/:
    tamhv14_sample10_cells.csv   mọi lần chấm của 10 Hash mẫu (5 Benign, 5 Mirai; chọn ngẫu nhiên, seed 42)
    tamhv14_sample10_runs.csv    mỗi Hash: nhãn, kiến trúc, số dòng, r_min, mô hình cho r_min, báo động
    tamhv14_all604_runs.csv      như trên cho cả 604 Hash
    tamhv14_rare6_runs.csv       6 Hash của ba họ dưới 10 mẫu (Tsunami, Agent, Rudedevil; có trong bảng đã căn chỉnh,
                                 không thuộc bài toán mirai nên không dùng để huấn luyện hay hiệu chỉnh bo100_nosar)
    tamhv14_summary.json         tóm tắt theo nhãn

Chạy từ gốc repo:  python docs/review/scripts/tamhv14_excluded_online.py
"""
import json
import os
import sys

import pandas as pd

sys.path.insert(0, os.path.dirname(__file__))
import tamhv14_online as O  # noqa: E402  (đặt sẵn sys.path tới src/)
import joblib  # noqa: E402
from offline import data, features as F  # noqa: E402

OUT = os.path.join(O.ROOT, "docs", "review", "tamhv14_excluded_online")
SEED = 42


def excluded() -> pd.DataFrame:
    full = F.load_full()
    al = data.aligned(full)
    ex = full[~full["Hash"].isin(set(al["Hash"])) & (full["MalwareFamily"] != "Unknown")]
    assert ex["has_strace"].all() and ex["has_pcap"].all() and not ex["has_sar"].any()
    return ex[["Hash", "Arch", "MalwareFamily", "n_strace", "n_pcap"]].reset_index(drop=True)


def runs_of(cells: pd.DataFrame, B: dict, alpha: float, meta: pd.DataFrame) -> pd.DataFrame:
    b = [int(B["models"][(s, h)]["tail"].count_ge(p)) for s, h, p in zip(cells.source, cells.h, cells.p)]
    n = [int(B["models"][(s, h)]["tail"].n_den) for s, h in zip(cells.source, cells.h)]
    cells["b"] = b
    cells["r"] = [(1 + x) / (1 + y) for x, y in zip(b, n)]
    cells["alarm"] = cells["r"] <= alpha
    idx = cells.groupby("Hash")["r"].idxmin()
    best = cells.loc[idx, ["Hash", "source", "h", "p", "b", "r"]].rename(
        columns={"source": "src_min", "h": "h_min", "p": "p_at_min", "b": "b_min", "r": "r_min"})
    first = cells[cells.alarm].sort_values(["Hash", "rows_used"]).groupby("Hash").head(1)
    r = meta.merge(best, on="Hash", how="left")
    r["n_cham"] = r["Hash"].map(cells.groupby("Hash").size()).fillna(0).astype(int)
    r["alarm"] = r["r_min"].le(alpha)
    r["alarm_models"] = r["Hash"].map(cells[cells.alarm].groupby("Hash").apply(
        lambda g: ", ".join(f"{s}-{h}" for s, h in zip(g.source, g.h)), include_groups=False)).fillna("")
    return r, first


def main():
    os.makedirs(OUT, exist_ok=True)
    B = joblib.load(O.BUNDLE)
    alpha = float(B["alpha_by_tm"]["U"]["any"])
    ex = excluded()
    bm = ex[ex["MalwareFamily"].isin(["Benign", "Mirai"])]
    sample = pd.concat([g.sample(5, random_state=SEED) for _, g in bm.groupby("MalwareFamily")])
    cells10 = O._score(B, sample[["Hash", "Arch", "MalwareFamily"]])
    runs10, _ = runs_of(cells10, B, alpha, sample)
    cells10.to_csv(os.path.join(OUT, "tamhv14_sample10_cells.csv"), index=False)
    runs10.to_csv(os.path.join(OUT, "tamhv14_sample10_runs.csv"), index=False)

    cells = O._score(B, ex[["Hash", "Arch", "MalwareFamily"]])
    runs, _ = runs_of(cells, B, alpha, ex)
    runs.to_csv(os.path.join(OUT, "tamhv14_all604_runs.csv"), index=False)
    al = data.aligned(F.load_full())
    rare = al[al["MalwareFamily"].isin(["Tsunami", "Agent", "Rudedevil"])][
        ["Hash", "Arch", "MalwareFamily", "n_strace", "n_pcap"]].reset_index(drop=True)
    sp = json.load(open(O.SPLIT, encoding="utf-8"))
    rare["split"] = rare["Hash"].map({h: k for k in ("train", "val", "test") for h in sp[k]})
    cells6 = O._score(B, rare[["Hash", "Arch", "MalwareFamily"]])
    runs6, first6 = runs_of(cells6, B, alpha, rare)
    runs6["t_first_alarm_rows"] = runs6["Hash"].map(
        dict(zip(first6.Hash, first6.source + "-" + first6.h.astype(str)))).fillna("")
    runs6.to_csv(os.path.join(OUT, "tamhv14_rare6_runs.csv"), index=False)
    print(runs6[["Hash", "Arch", "MalwareFamily", "split", "n_strace", "n_pcap", "n_cham", "r_min", "src_min",
                 "h_min", "p_at_min", "alarm", "alarm_models"]].to_string(index=False))
    summ = {"alpha": alpha, "rare6": runs6[["Hash", "MalwareFamily", "Arch", "alarm", "r_min"]].to_dict("records"), "seed": SEED,
            "sample10": runs10[["Hash", "Arch", "MalwareFamily", "alarm", "r_min"]].to_dict("records"),
            "all604": {f: {"n": int(len(g)), "alarm": int(g["alarm"].sum()), "no_cham": int((g["n_cham"] == 0).sum())}
                       for f, g in runs.groupby("MalwareFamily")}}
    json.dump(summ, open(os.path.join(OUT, "tamhv14_summary.json"), "w", encoding="utf-8"), ensure_ascii=False,
              indent=2)
    pd.set_option("display.width", 200)
    print(runs10[["Hash", "Arch", "MalwareFamily", "n_strace", "n_pcap", "n_cham", "r_min", "src_min", "h_min",
                  "p_at_min", "b_min", "alarm", "alarm_models"]].to_string(index=False))
    print(json.dumps(summ["all604"], ensure_ascii=False))


if __name__ == "__main__":
    main()
