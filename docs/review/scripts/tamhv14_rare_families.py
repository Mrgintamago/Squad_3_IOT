"""
Bước 6 của rà soát báo cáo: các họ dưới 10 mẫu (Tsunami, Agent, Rudedevil) - điều kiện loại, ảnh hưởng, và thử
"tách thành nhóm hiếm" (góp ý B4.1 - B4.3 của phản biện).

Tệp này thuộc phần rà soát báo cáo (docs/review), KHÔNG phải một bước của pipeline chung (run_offline.py). Không đổi
dữ liệu, split hay mô hình của pipeline: chỉ đọc bảng đặc trưng (outputs/cache, dựng bằng features.build_all), split
chính (split_offline.json) và bundle trực tuyến bo100_nosar, rồi học thêm vài mô hình LightGBM cùng cấu hình
benchmark (zoo.build("lgbm"): 300 cây, sâu 8, trọng số lớp cân bằng, seed 42) để đo.

Luật loại (B4.1, viết dạng IF ... THEN, đúng như data.frequent_families / task_frame):
    IF số Hash của họ trong bảng căn chỉnh (đủ 3 nguồn, nhãn khác Unknown) < MIN_CLASS_HASHES (= 10)
    THEN họ đó không là một lớp của bài toán family / malfam (các Hash của họ không vào tập huấn luyện, kiểm định,
         kiểm thử của hai bài toán này)
    ELSE họ đó là một lớp.
    Ở bài toán binary và ở bộ phát hiện trực tuyến (mirai, bo100_nosar), các Hash này vẫn là "mã độc", không bị loại.

Đo:
    1. Số Hash theo nhãn: toàn bộ 20.274 -> căn chỉnh 17.023 -> phần train / val / test; họ nào là lớp family.
    2. Mỗi Hash họ hiếm: phần (train/val/test), số dòng mỗi nguồn;
       (a) LightGBM family 5 lớp (benchmark, học trên train): đoán lớp nào, xác suất Benign;
       (b) LightGBM binary học trên train ĐÃ BỎ 6 Hash họ hiếm: xác suất mã độc;
       (c) bộ phát hiện trực tuyến bo100_nosar (bundle đã lưu, không học lại): số lần chấm, tỉ lệ vượt r nhỏ nhất,
           có báo động không (r <= alpha 'any'), lần chấm nào vượt ngưỡng.
    3. B4.2 "tách ra thành nhóm hiếm": gộp 3 họ thành 1 lớp "Hiếm" (6 Hash), bài toán 6 lớp.
       (a) học trên train (5 Hash Hiếm ở train), chấm test (0 Hash Hiếm): macro-F1 5 lớp lớn so với mô hình 5 lớp,
           số Hash test bị đoán nhầm thành "Hiếm";
           Kèm số Hash test đổi dự đoán và khoảng tin cậy 95% (bootstrap ghép cặp 1.000 lần trên test) của chênh lệch
           macro-F1 6 lớp - 5 lớp. (LightGBM ở cấu hình này không lấy mẫu dòng / cột nên đổi seed không đổi mô hình;
           độ bất định được đo bằng bootstrap trên test.)
       (b) bỏ-một-ra trên 6 Hash Hiếm: học trên train (bỏ Hash đang xét, thêm Hash Hiếm của val nếu không phải Hash đang
           xét), đoán Hash đang xét: có ra "Hiếm" không.

Đầu ra docs/review/tamhv14_rare_families/:
    tamhv14_label_counts.csv   số Hash theo nhãn qua từng bước, phần train/val/test, có là lớp family không
    tamhv14_rare_hash.csv      6 Hash họ hiếm: thông tin, kết quả (2a), (2b), (2c), (3b)
    tamhv14_online_checks.csv  từng lần chấm trực tuyến của 6 Hash: nguồn, mốc, số dòng đã dùng, xác suất Mirai p, r
    tamhv14_rare_class.csv     (3a): F1 từng lớp trên test, mô hình 5 lớp và 6 lớp
    tamhv14_rare_class_changed.csv  (3a): các Hash test mà hai mô hình đoán khác nhau
    tamhv14_summary.json

Chạy (từ gốc repo, cần bảng đặc trưng trong outputs/cache): python docs/review/scripts/tamhv14_rare_families.py
"""

import json
import os
import pickle
import sys
import time

import numpy as np
import pandas as pd

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "src"))
sys.path.insert(0, os.path.join(ROOT, "src", "realtime"))   # bundle pickle tham chiếu module stream_policy

import config as cfg  # noqa: E402
from offline import data, splits, zoo  # noqa: E402
from offline import features as F  # noqa: E402
from sklearn.metrics import f1_score  # noqa: E402
import stream_features as SF  # noqa: E402
import stream_policy as P  # noqa: E402

OUT_DIR = os.path.join(ROOT, "docs", "review", "tamhv14_rare_families")
PFX = "tamhv14_"   # quy ước: mọi tệp code / đầu ra của phần rà soát này có tiền tố tamhv14
BUNDLE = os.path.join(cfg.MODELS_DIR, "shortcut", "bo100_nosar", "bundle_mirai.pkl")
RARE = "Hiếm"
FSET = "all"
N_BOOT = 1000


def _save(df, name):
    df.to_csv(os.path.join(OUT_DIR, PFX + name), index=False)


def _label_counts(full, base, split):
    part = {h: k for k in ("train", "val", "test") for h in split[k]}
    fam = data.frequent_families(base)
    rows = []
    for lab in sorted(set(full["MalwareFamily"])):
        b = base[base["MalwareFamily"] == lab]
        p = b["Hash"].map(part).value_counts()
        rows.append({"nhan": lab, "so_hash_ban_dau": int((full["MalwareFamily"] == lab).sum()),
                     "so_hash_sau_can_chinh": int(len(b)), "train": int(p.get("train", 0)),
                     "val": int(p.get("val", 0)), "test": int(p.get("test", 0)),
                     "la_lop_family": lab in fam})
    return pd.DataFrame(rows).sort_values("so_hash_sau_can_chinh", ascending=False)


def _fit(X, y):
    return zoo.build("lgbm").fit(X, y)


def _online(rare: pd.DataFrame, bundle: dict) -> tuple:
    """Chấm 6 Hash bằng bundle bo100_nosar theo đúng lịch của stream_policy.schedule (giả định giờ strace U)."""
    alpha = bundle["alpha_by_tm"]["U"]["any"]
    start = {"strace": int(bundle.get("strace_start", 0)), "pcap": 0}
    sources = sorted({mod for mod, _ in bundle["models"]})
    checks = []
    for arch, sub in rare.groupby("Arch"):
        hashes = list(sub["Hash"])
        for mod in sources:
            runs = SF.load_runs(mod, arch, hashes, start_row=start[mod])
            sp = SF.spec(mod, arch)
            for hh in hashes:
                r = rare.set_index("Hash").loc[hh]
                n = int(r[f"n_{mod}"])
                df = runs.get(hh)
                sched = P.schedule(mod, n, float(r["n_sar"]), "U", start[mod],
                                   np.arange(n, dtype=float) if mod == "pcap" else None)
                if df is None or not sched:
                    continue
                X = sp.rows(df)
                st = SF.SourceState(mod, arch)
                for h, _, at_end in sched:
                    while st.n_rows < min(h, len(X)):
                        st.push(X[st.n_rows])
                    m = bundle["models"][(mod, h)]
                    x = SF.Assembler(m["cols"], mod, arch)(st.vector()).reshape(1, -1)
                    p = float(m["model"].proba(pd.DataFrame(x, columns=m["cols"]), data.MIRAI)[0])
                    rr = float(m["tail"].pi(p))
                    checks.append({"Hash": hh, "nguon": mod, "moc": h, "so_dong_da_dung": st.n_rows,
                                   "cham_luc_ket_thuc": bool(at_end), "xac_suat_mirai_p": p, "ti_le_vuot_r": rr,
                                   "bao_dong": rr <= alpha})
    checks = pd.DataFrame(checks)
    summ = []
    for hh in rare["Hash"]:
        c = checks[checks["Hash"] == hh]
        hit = c[c["bao_dong"]]
        summ.append({"Hash": hh, "online_so_lan_cham": int(len(c)),
                     "online_so_lan_cham_strace": int((c["nguon"] == "strace").sum()),
                     "online_r_min": float(c["ti_le_vuot_r"].min()) if len(c) else np.nan,
                     "online_bao_dong": bool(len(hit)),
                     "online_lan_cham_vuot_nguong": "; ".join(f"{a}-{b}" for a, b in zip(hit["nguon"], hit["moc"]))})
    return checks, pd.DataFrame(summ), alpha


def run() -> dict:
    t0 = time.time()
    os.makedirs(OUT_DIR, exist_ok=True)
    full = F.load_full()
    base = data.aligned(full)
    split = splits.get_split(base)
    part = {h: k for k in ("train", "val", "test") for h in split[k]}
    counts = _label_counts(full, base, split)
    _save(counts, "label_counts.csv")

    frequent = set(data.frequent_families(base))
    rare_mask = ~base["MalwareFamily"].isin(frequent)
    rare = base.loc[rare_mask, ["Hash", "Arch", "MalwareFamily"] + data.LENGTH_COLS].copy()
    rare["phan"] = rare["Hash"].map(part)
    cols = data.feature_columns(base.columns, FSET)
    X_all = base[cols].astype("float32")
    tr, va, te = splits.masks(base["Hash"], split)
    print(f"[rare] {len(rare)} Hash họ hiếm, {len(cols)} đặc trưng")

    # (2a) family 5 lớp như benchmark
    fam_mask = ~rare_mask.to_numpy()
    y_fam = base["MalwareFamily"].to_numpy(dtype=object)
    m5 = _fit(X_all[tr & fam_mask], y_fam[tr & fam_mask])
    pr = m5.predict_proba(X_all[rare_mask.to_numpy()])
    cls5 = np.asarray(m5.classes_, dtype=object)
    rare["family5_doan"] = cls5[pr.argmax(1)]
    rare["family5_p_doan"] = pr.max(1)
    rare["family5_p_benign"] = pr[:, list(cls5).index(data.BENIGN)]
    pred5_te = m5.predict(X_all[te & fam_mask])
    labels5 = sorted(frequent)
    f1_5 = f1_score(y_fam[te & fam_mask], pred5_te, labels=labels5, average=None, zero_division=0)

    # (2b) binary học trên train đã bỏ 6 Hash họ hiếm
    y_bin = np.where(base["MalwareFamily"] == data.BENIGN, data.BENIGN, data.MALWARE).astype(object)
    mb = _fit(X_all[tr & fam_mask], y_bin[tr & fam_mask])
    rare["binary_p_ma_doc"] = mb.proba(X_all[rare_mask.to_numpy()], data.MALWARE)

    # (2c) bộ phát hiện trực tuyến bo100_nosar
    with open(BUNDLE, "rb") as f:
        bundle = pickle.load(f)
    checks, online, alpha = _online(rare, bundle)
    _save(checks, "online_checks.csv")
    rare = rare.merge(online, on="Hash", how="left")

    # (3a) 6 lớp: 3 họ hiếm gộp thành "Hiếm"
    y6 = np.where(rare_mask, RARE, y_fam).astype(object)
    m6 = _fit(X_all[tr], y6[tr])
    pred6_te = m6.predict(X_all[te])
    f1_6 = f1_score(y6[te], pred6_te, labels=labels5, average=None, zero_division=0)
    rc = pd.DataFrame({"lop": labels5, "n_test": [int((y_fam[te & fam_mask] == c).sum()) for c in labels5],
                       "f1_mo_hinh_5_lop": f1_5, "f1_mo_hinh_6_lop": f1_6})
    _save(rc, "rare_class.csv")
    # (3a') chênh lệch có phân biệt được không: số Hash test đổi dự đoán, bootstrap ghép cặp trên test (1.000 lần)
    y_te = y_fam[te & fam_mask]
    pred6_te5 = pred6_te[fam_mask[te]]          # test không có Hash Hiếm nên fam_mask[te] toàn True
    changed = int((pred6_te5 != pred5_te).sum())
    rng = np.random.default_rng(cfg.OFFLINE_SEED)
    diffs = []
    for _ in range(N_BOOT):
        i = rng.integers(0, len(y_te), len(y_te))
        diffs.append(f1_score(y_te[i], pred6_te5[i], labels=labels5, average="macro", zero_division=0)
                     - f1_score(y_te[i], pred5_te[i], labels=labels5, average="macro", zero_division=0))
    diff_ci = [float(np.percentile(diffs, 2.5)), float(np.percentile(diffs, 97.5))]
    changed_rows = pd.DataFrame({"Hash": base.loc[te & fam_mask, "Hash"].to_numpy(), "nhan": y_te,
                                 "doan_5_lop": pred5_te, "doan_6_lop": pred6_te5})
    _save(changed_rows[changed_rows["doan_5_lop"] != changed_rows["doan_6_lop"]], "rare_class_changed.csv")

    # (3b) bỏ-một-ra trên 6 Hash Hiếm
    loo = []
    rare_idx = np.flatnonzero(rare_mask.to_numpy())
    for i in rare_idx:
        train = (tr & fam_mask) | rare_mask.to_numpy()
        train[i] = False
        m = _fit(X_all[train], y6[train])
        p = m.predict_proba(X_all.iloc[[i]])[0]
        cl = np.asarray(m.classes_, dtype=object)
        loo.append({"Hash": base["Hash"].iat[i], "hiem_loo_doan": cl[p.argmax()],
                    "hiem_loo_p_hiem": float(p[list(cl).index(RARE)]),
                    "hiem_loo_so_hash_hiem_khi_hoc": int((y6[train] == RARE).sum())})
        print(f"[rare] bỏ-một-ra {base['Hash'].iat[i][:8]}: {loo[-1]}")
    rare = rare.merge(pd.DataFrame(loo), on="Hash", how="left")
    rare = rare.sort_values(["MalwareFamily", "Arch", "Hash"])
    _save(rare, "rare_hash.csv")

    summ = {
        "min_class_hashes": cfg.MIN_CLASS_HASHES,
        "lop_family": labels5,
        "ho_hiem": rare.groupby("MalwareFamily").size().to_dict(),
        "ho_it_nhat_con_la_lop": counts[counts["la_lop_family"]].sort_values("so_hash_sau_can_chinh")
        .iloc[0][["nhan", "so_hash_sau_can_chinh"]].to_dict(),
        "family5_test_macro_f1": float(np.mean(f1_5)),
        "family6_test_macro_f1_5_lop": float(np.mean(f1_6)),
        "family6_test_so_hash_doan_hiem": int((pred6_te == RARE).sum()),
        "family6_so_hash_test_doi_du_doan": changed,
        "family6_tru_family5_macro_f1_ci95_bootstrap": diff_ci,
        "family5_doan_la_benign": int((rare["family5_doan"] == data.BENIGN).sum()),
        "binary_p_ma_doc_min": float(rare["binary_p_ma_doc"].min()),
        "online_alpha_any": alpha,
        "online_bao_dong": int(rare["online_bao_dong"].sum()),
        "hiem_loo_dung": int((rare["hiem_loo_doan"] == RARE).sum()),
        "seconds": round(time.time() - t0, 1),
    }
    with open(os.path.join(OUT_DIR, PFX + "summary.json"), "w", encoding="utf-8") as f:
        json.dump(summ, f, ensure_ascii=False, indent=1, default=str)
    print(json.dumps(summ, ensure_ascii=False, indent=1, default=str))
    return summ


if __name__ == "__main__":
    run()
