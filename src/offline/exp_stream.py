"""
E9 - Phát hiện trong lúc chạy (T7, thay đổi O1-O5 + C1-C3 của tài liệu kiến trúc thời gian thực):
mô hình theo tầm, lịch chấm như lúc chạy sống, ngưỡng theo cả lần chạy, hợp nhất muộn 3 nguồn, kiểm soát lối tắt.

Cách làm:
  - Mô hình theo tầm (O1): mỗi (bài toán, nguồn, tầm) 1 lgbm (cấu hình nhanh như E1) học trên tiền tố của TRAIN
    (features.load_prefix). Bài toán chính là malfam (chỉ mã độc, đoán họ: C1); mirai (Mirai/lành tính) báo cáo kèm
    kiểm soát lối tắt.
  - Lịch chấm và giờ (O2): realtime/stream_policy.schedule. sar dùng giờ thật; pcap dùng đồng hồ riêng của dataset
    (cộng dồn Number × IAT, cận dưới của giờ thật); strace không có giờ nên dùng giả định U (chia đều trên thời lượng
    sar) và F50 (nửa số dòng trong 10 s đầu). Hai giả định KHÔNG chặn hai phía; đơn vị chính của strace là số syscall.
  - Điểm π hiệu chỉnh trên VALIDATION cho từng (nguồn, tầm), một α chung chọn trên validation để tỉ lệ lần chạy lành
    tính có báo động (mirai) / lần chạy có báo động đầu tiên sai họ (malfam) <= 1% (O3, ngưỡng theo cả lần chạy).
    Trên validation, π của mỗi lần chạy tính kiểu bỏ-một-ra (bỏ chính nó khỏi đuôi, giữ mẫu số để cùng lưới giá trị
    với lần chạy mới), rồi mới chọn α và báo cáo: nếu không, lần chạy được chấm cũng nằm trong đuôi của chính nó và tỉ
    lệ báo giả đo được thấp hơn thật (ở cùng α, xem cột *_insample của alpha.json). Test và bộ phát lại dùng π của cả
    validation với α đó.
    Thêm kiểm tra chia đôi validation (hiệu chỉnh trên nửa A, đo trên nửa B, 20 lần) để thấy độ lệch do hiệu chỉnh và
    do chọn α (α lớn nhất còn đạt mục tiêu trên A thì trên B thường vượt một chút). Lần chạy lẻ của mỗi tầng (họ ×
    chip) vào A hay B ngẫu nhiên (nếu luôn vào B thì B có nhiều họ hiếm hơn A ở mọi lần chia). α "không khả thi"
    (không α > 0 nào vừa đạt mục tiêu vừa báo động được ít nhất 1 lần chạy) được đánh dấu (cột feasible) và bỏ khỏi
    trung bình của bản tóm tắt, đếm riêng (n_infeasible).
  - α 'pooled' (mặc định, mục tiêu tính gộp) và 'balanced' (chỉ cách main, để xem độ nhạy): mirai = đạt 1% trên TỪNG
    chip; malfam = trung bình các họ của tỉ lệ báo sai họ <= 1% (Mirai chiếm ~96% nên tỉ lệ gộp gần như chỉ đo Mirai).
  - Luật: từng nguồn; 'any' (nguồn nào báo trước); '2of3' (2 nguồn cùng báo, chỉ mirai) (O5).
  - Kiểm soát lối tắt: C2 'bo100' = strace bỏ 100 syscall đầu (tính đặc trưng bằng realtime/stream_features, đồng hồ
    vẫn từ 0); C3 'probe' = mô hình chỉ thấy số dòng đã có, kiến trúc, và giờ chấm khi có giờ: sar giờ thật (không
    nội dung); pcap giờ theo đồng hồ Number × IAT, tức là CÓ một đặc trưng nội dung (nhịp gói tới, ~ pcap_IAT_mean),
    nên probe pcap = "chỉ nhịp gói tới + chip", không phải "không nội dung". strace không có giờ thật (U/F50 suy từ
    độ dài cả bản ghi, là nhìn trước tương lai) nên probe strace chỉ có số dòng + kiến trúc. C3 ở đây CHỈ là probe số
    dòng / giờ / kiến trúc; phần "đoán đợt thu thập" của C3 không làm ở E9 (E0 có probe tháng thu thập trên cả lần
    chạy).
  - 'nonet' = sar bỏ cột mạng (sar_network_*) và ngắt (sar_interrupts_*): các cột forwarder làm lệch khi đo trong máy
    MIPS (tài liệu mục 7.2, 7.5). Chỉ là kiểm soát một phần: forwarder còn làm lệch vài cột sar khác.
  - Báo cáo thêm: khoảng tin cậy chính xác (Clopper-Pearson) cho các tỉ lệ; TTD cộng trễ forwarder đo được (+0,6 s
    ~ p50, +1,1 s ~ p99); với luật hợp nhất, nguồn của báo động đầu tiên; nhóm theo chip, họ, lần chạy có > 119 dòng
    strace (mới chấm được ở bo100), và lần chạy có strace_sig trùng 1 lần chạy train hay không (sig_cu / sig_moi).
    Lưu ý: dấu strace trùng train gần như chỉ xảy ra với bản ghi strace cụt (<= ~34 syscall: chương trình in ra rồi
    thoát, hoặc strace hỏng); bản ghi thật dài gần như không bao giờ trùng. Nên sig_cu ~ "strace cụt", sig_moi ~
    "strace thật", không phải "bản sao" / "chương trình mới".
  - TEST chỉ mở với --final, và chỉ 1 lần (ghi dấu outputs/results/offline/stream/test_opened.json TRƯỚC khi chấm test).
    Đã có dấu thì cũng không chạy lại phần validation (trừ khi --force-reopen, có ghi vào lịch sử của dấu).

Chạy (từ src/):  python -m offline.exp_stream            # train + validation
                 python -m offline.exp_stream --final    # thêm test, 1 lần
Đầu ra outputs/results/offline/stream/:
  horizon_val.csv      chất lượng từng mô hình tầm trên validation (AUC / macro-F1 theo dòng, để kiểm tra)
  alpha.json           α đã chọn cho mỗi (bài toán, cách, luật, giả định giờ, cách chọn α) + tỉ lệ đạt trên
                       validation (bỏ-một-ra) và, với main, tỉ lệ "trong mẫu" nếu dùng π của cả validation
  ttd_val.csv          tỉ lệ đã bắt theo giây / theo số dòng, TTD trung vị/p90, bỏ lọt, báo động giả theo lần chạy,
                       theo nhóm (cả lần chạy, từng chip, từng họ, ho_macro = trung bình đều các họ, ...)
  confusion_val.csv    malfam: họ thật × họ đoán ở báo động đầu tiên (hoặc 'none')
  per_run_val.parquet  kết quả từng lần chạy validation (π bỏ-một-ra), đủ chữ số
  per_run_val_deployed.parquet  main, α pooled, π của cả validation: đúng như bộ phát lại / chạy sống (để đối chiếu)
  splithalf_val.csv, splithalf_val_summary.csv  kiểm tra chia đôi validation
Điểm từng (cách, bài toán, nguồn, tầm, Hash) của validation: outputs/models/stream/scores_val.parquet (để kiểm lại).
  ttd_test.csv, confusion_test.csv, per_run_test.parquet   (chỉ khi --final)
Mô hình + hiệu chỉnh cho bộ phát lại: outputs/models/stream/bundle_<bài toán>.pkl (có trong git, ~40 MB cả thư mục).
"""

import argparse
import datetime as dt
import json
import os
import pickle
import sys
import time

import numpy as np
import pandas as pd
from scipy.stats import beta
from sklearn.metrics import f1_score, roc_auc_score

import config as cfg
from offline import data, report, splits, zoo

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "realtime"))
import stream_features as SF  # noqa: E402
import stream_policy as P  # noqa: E402

EXP = "stream"
MODEL = "lgbm"
LGBM_KW = {"n_estimators": 150, "learning_rate": 0.2}   # như E1
TASKS = ("malfam", "mirai")
SOURCES = P.SOURCES
VARIANTS = ("main", "bo100", "nonet", "probe")
OWN_SOURCE = {"bo100": "strace", "nonet": "sar"}     # cách chỉ đổi 1 nguồn; nguồn khác lấy của main
NONET_DROP = ("sar_network_", "sar_interrupts_")
REPORT_T = [1, 2, 5, 10, 20, 30, 60, 120]
CI_T = (2, 10)                 # giây có khoảng tin cậy chính xác
LAT_SHIFT = (0.6, 1.1)         # trễ forwarder đo trong máy MIPS (mục 7.2): p50 ~0,6 s, p99 ~1,1 s
LAT_T = (1, 2, 5, 10)
ROWS_N = (2, 10, 100, 1000)    # luật strace/pcap: tỉ lệ bắt được ở dòng thứ <= N
N_BOOT = 1000
N_SPLITHALF = 20
BENIGN, MIRAI = data.BENIGN, data.MIRAI
MODEL_DIR = os.path.join(cfg.OUTPUT_DIR, "models", "stream")
MARK = os.path.join(cfg.OFFLINE_RESULTS_DIR, EXP, "test_opened.json")
FUSED = ("any", "2of3")
MINOR = f"ho_khac_{MIRAI}"


# ----------------------------------------------------------------------
# Thông tin lần chạy, đồng hồ pcap
# ----------------------------------------------------------------------
def _run_info(base: pd.DataFrame, split: dict) -> pd.DataFrame:
    """Hash, nhãn, kiến trúc, số dòng mỗi nguồn, thời lượng D (giây sar), strace_sig có trùng 1 lần chạy train."""
    t0, t1 = pd.to_datetime(base["sar_t0"]), pd.to_datetime(base["sar_t1"])
    info = base[["Hash", "Arch", "MalwareFamily"] + data.LENGTH_COLS].copy()
    info["D"] = ((t1 - t0).dt.total_seconds() + 1).round().astype(int)
    train_sig = set(base.loc[base["Hash"].isin(set(split["train"])), "strace_sig"].dropna())
    info["sig_in_train"] = base["strace_sig"].isin(train_sig).to_numpy()
    return info.set_index("Hash")


def _pcap_times(base: pd.DataFrame, info: pd.DataFrame, hashes: list) -> dict:
    """{Hash: giờ tới tay của từng dòng pcap} theo đồng hồ của dataset (stream_policy.pcap_clock)."""
    out, bad = {}, 0
    sub = base[base["Hash"].isin(set(hashes)) & (base["n_pcap"] > 0)]
    for arch, hs in sub.groupby("Arch")["Hash"]:
        for hh, df in SF.load_runs("pcap", arch, list(hs), cols=["Number", "IAT"]).items():
            out[hh] = P.pcap_clock(df["Number"], df["IAT"], info.at[hh, "D"])
            bad += len(out[hh]) != info.at[hh, "n_pcap"]
    print(f"[stream] đồng hồ pcap: {len(out)} Hash, {bad} Hash lệch số dòng")
    return out


# ----------------------------------------------------------------------
# Bảng đặc trưng mỗi (cách, nguồn, tầm)
# ----------------------------------------------------------------------
def _skip_table(base: pd.DataFrame, hashes: list, h: int, cache: dict) -> pd.DataFrame:
    """C2: đặc trưng strace của h dòng đầu SAU khi bỏ SKIP_ROWS dòng (tính bằng stream_features)."""
    if not cache:
        grid = P.GRIDS["strace"]
        per_n = {n: [] for n in grid}
        for arch, hs in base[base["Hash"].isin(set(hashes))].groupby("Arch")["Hash"]:
            sp = SF.spec("strace", arch)
            runs = SF.load_runs("strace", arch, list(hs), max_rows=max(grid), start_row=P.SKIP_ROWS)
            mats = {n: np.zeros((len(runs), len(sp.out_names)), np.float32) for n in grid}
            avail = {n: np.zeros(len(runs), int) for n in grid}
            for i, df in enumerate(runs.values()):
                st, X = SF.SourceState("strace", arch), sp.rows(df)
                for n in grid:
                    while st.n_rows < min(n, len(X)):
                        st.push(X[st.n_rows])
                    mats[n][i], avail[n][i] = st.vector(), st.n_rows
            for n in grid:
                per_n[n].append(pd.DataFrame(mats[n], columns=sp.out_names)
                                .assign(Hash=list(runs), n_avail_strace=avail[n]))
            print(f"[stream] bo100 strace {arch}: {len(runs)} Hash có > {P.SKIP_ROWS} dòng")
        for n in grid:
            cache[n] = pd.concat(per_n[n], ignore_index=True, sort=False).fillna(0.0)
    out = base[["Hash", "Arch", "MalwareFamily"] + data.LENGTH_COLS].merge(cache[h], on="Hash", how="inner")
    feat = [c for c in out.columns if c.startswith("strace_sem_")]
    out[feat] = out[feat].astype("float32")
    return out


def _probe_xy(df: pd.DataFrame, mod: str, h: int, info: pd.DataFrame, task: str, pcap_t: dict):
    """C3: chỉ những gì biết được lúc chấm mà không cần nội dung: số dòng đã có, kiến trúc, giờ chấm nếu là giờ thật.
    sar: giờ chấm = min(T, D). pcap: giờ tới tay của dòng thứ h (đồng hồ pcap), hoặc D nếu chấm lúc kết thúc.
    strace: không có giờ thật (U/F50 dựa vào độ dài cả bản ghi, là nhìn trước) nên không có cột giờ."""
    sub, y = data.task_frame(df, task)
    cols = {"n_avail": sub[f"n_avail_{mod}"].to_numpy(dtype=float)}
    D = info.loc[sub["Hash"], "D"].to_numpy(dtype=float)
    if mod == "sar":
        cols["t_check"] = np.minimum(h, D)
    elif mod == "pcap":
        cols["t_check"] = np.array([tt[h - 1] if tt is not None and len(tt) >= h else d
                                    for tt, d in zip((pcap_t.get(hh) for hh in sub["Hash"]), D)])
    X = pd.DataFrame({**cols, **{f"arch_{a}": (sub["Arch"] == a).to_numpy(float) for a in cfg.ARCHITECTURES}})
    return X.astype("float32"), y, sub[["Hash", "Arch", "MalwareFamily"]].reset_index(drop=True)


def _frame(variant, base, mod, h, skip_cache, hashes):
    if variant == "bo100":
        return _skip_table(base, hashes, h, skip_cache)
    return data.with_prefix(base, {mod: h})


# ----------------------------------------------------------------------
# Huấn luyện + điểm π
# ----------------------------------------------------------------------
def _scores(model, X, task):
    if task == "mirai":
        p = model.proba(X, MIRAI)
        return p, np.where(p >= 0.5, MIRAI, BENIGN)
    pr = model.predict_proba(X)
    return pr.max(1), np.asarray(model.classes_, dtype=object)[pr.argmax(1)]


def _tail(task, p, pred, y):
    """Đuôi lỗi trên validation và mặt nạ "điểm nằm trong đuôi" (cho π bỏ-một-ra)."""
    y = np.asarray(y, dtype=object)
    if task == "mirai":
        neg = y == BENIGN
        return P.Tail(p[neg], neg.sum()), neg
    wrong = np.asarray(pred, dtype=object) != y
    return P.Tail(p[wrong], len(y)), wrong


def fit_all(base, split, info, final: bool, pcap_t: dict):
    """Mọi mô hình tầm. Trả về bảng điểm từng (cách, bài toán, nguồn, tầm, Hash) cho val (+ test nếu final), với π của
    cả validation ('pi') và π bỏ-một-ra ('pi_loo', chỉ khác ở val), bảng chất lượng theo tầm, và bundle (mô hình +
    hiệu chỉnh) của cách 'main' cho bộ phát lại."""
    parts = ("val", "test") if final else ("val",)
    rows, qual, bundles = [], [], {t: {} for t in TASKS}
    skip_cache = {}
    need = split["train"] + split["val"] + (split["test"] if final else [])
    for variant in VARIANTS:
        for mod in SOURCES:
            if variant in OWN_SOURCE and mod != OWN_SOURCE[variant]:
                continue
            for h in P.GRIDS[mod]:
                df = _frame(variant, base, mod, h, skip_cache, need)
                for task in TASKS:
                    t0 = time.perf_counter()
                    if variant == "probe":
                        X, y, meta = _probe_xy(df, mod, h, info, task, pcap_t)
                    else:
                        X, y, meta = data.get_xy(df, task, mod)
                    if variant == "nonet":
                        X = X[[c for c in X.columns if not c.startswith(NONET_DROP)]]
                    m = dict(zip(("train", "val", "test"), splits.masks(meta["Hash"], split)))
                    model = zoo.build(MODEL, **LGBM_KW).fit(X[m["train"]], y[m["train"]])
                    p_val, pred_val = _scores(model, X[m["val"]], task)
                    tail, in_tail = _tail(task, p_val, pred_val, y[m["val"]])
                    if task == "mirai":
                        q = roc_auc_score(y[m["val"]] == MIRAI, p_val)
                    else:
                        q = f1_score(y[m["val"]], pred_val, average="macro")
                    qual.append({"variant": variant, "task": task, "source": mod, "h": h,
                                 "n_train": int(m["train"].sum()), "n_val": int(m["val"].sum()),
                                 "metric": "auc" if task == "mirai" else "macro_f1", "val": q,
                                 "fit_s": time.perf_counter() - t0})
                    for part in parts:
                        if part == "val":
                            p, pred = p_val, pred_val
                            pi, pi_loo = tail.pi(p), tail.pi_loo(p, in_tail)
                        else:
                            p, pred = _scores(model, X[m["test"]], task)
                            pi = pi_loo = tail.pi(p)
                        rows.append(pd.DataFrame({"variant": variant, "task": task, "source": mod, "h": h,
                                                  "part": part, "Hash": meta["Hash"][m[part]].to_numpy(),
                                                  "p": p, "pred": pred, "pi": pi, "pi_loo": pi_loo}))
                    if variant == "main":
                        bundles[task][(mod, h)] = {"model": model, "cols": list(X.columns), "tail": tail}
                print(f"[stream] {variant:5s} {mod:6s} tầm {h:5d}: " + " | ".join(
                    f"{r['task']} {r['metric']} {r['val']:.3f}" for r in qual[-len(TASKS):]))
    return pd.concat(rows, ignore_index=True), pd.DataFrame(qual), bundles


# ----------------------------------------------------------------------
# Lịch chấm -> chuỗi thống kê theo giờ -> báo động
# ----------------------------------------------------------------------
def _schedules(info_d: dict, hashes, start_strace: int, tm: str, pcap_t: dict) -> dict:
    """{Hash: [(t, nguồn, h)] theo giờ}. Không phụ thuộc điểm, nên dùng lại cho mọi cách tính π."""
    out = {}
    for hh in hashes:
        r = info_d[hh]
        sch = []
        for mod in SOURCES:
            n = r["D"] if mod == "sar" else r[f"n_{mod}"]
            start = start_strace if mod == "strace" else 0
            times = pcap_t.get(hh) if mod == "pcap" else None
            if mod == "pcap" and times is None:
                continue
            sch += [(t, mod, h) for h, t, _ in P.schedule(mod, int(n), float(r["D"]), tm, start, times)]
        sch.sort(key=lambda e: (e[0], SOURCES.index(e[1])))   # sort ổn định: cùng nguồn giữ thứ tự tầm
        out[hh] = sch
    return out


def _events(scores: pd.DataFrame, sched: dict, pi_col: str) -> dict:
    """{Hash: [(t, source, π, pred, h)] theo giờ}. Lần chấm không có điểm (bo100: Hash quá ngắn) bị bỏ."""
    look = dict(zip(zip(scores["source"], scores["h"], scores["Hash"]), zip(scores[pi_col], scores["pred"])))
    out = {}
    for hh in scores["Hash"].unique():
        ev = []
        for t, mod, h in sched[hh]:
            v = look.get((mod, h, hh))
            if v is not None:
                ev.append((t, mod, float(v[0]), v[1], h))
        out[hh] = ev
    return out


def _rules(task, variant):
    rules = [OWN_SOURCE[variant], "any"] if variant in OWN_SOURCE else list(SOURCES) + ["any"]
    return rules + ["2of3"] if task == "mirai" else rules


def _clock(rule, tm):
    return {"sar": "sar", "pcap": "pcap_iat", "strace": f"strace_{tm}"}.get(rule, f"strace_{tm}+sar+pcap_iat")


def _variant_scores(scores, task, variant):
    """bo100/nonet: nguồn của cách đó + 2 nguồn còn lại như 'main' (để hợp nhất)."""
    s = scores[scores["task"] == task]
    if variant in OWN_SOURCE:
        own = OWN_SOURCE[variant]
        return pd.concat([s[s["variant"] == variant], s[(s["variant"] == "main") & (s["source"] != own)]])
    return s[s["variant"] == variant]


def _drops(series):
    """Các điểm min-chạy giảm ngặt của stat: (giá trị, họ đoán) - báo động đầu tiên với α chỉ có thể ở đây."""
    v, p, cur = [], [], np.inf
    for _, stat, pred, _, _ in series:
        if stat < cur:
            cur = stat
            v.append(stat)
            p.append(pred)
    return np.array(v), p


def _choose_alpha(task, series_val: dict, y_val: dict, arch: dict, mode: str = "pooled") -> float:
    """α lớn nhất đạt mục tiêu trên validation. pooled: tỉ lệ gộp. balanced: mirai = trên từng chip (α nhỏ nhất của
    các chip), malfam = trung bình đều các họ của tỉ lệ báo động đầu tiên sai họ."""
    if task == "mirai":
        mins = {h: min((s[1] for s in series_val[h]), default=1.0) for h in series_val if y_val[h] == BENIGN}
        if mode == "pooled":
            return P.alpha_for_rate(list(mins.values()), cfg.TARGET_FPR)
        return min(P.alpha_for_rate([v for h, v in mins.items() if arch[h] == a], cfg.TARGET_FPR)
                   for a in sorted({arch[h] for h in mins}))
    cand = np.unique(np.concatenate([[s[1] for s in v] for v in series_val.values() if v] + [[0.0]]))
    fams = sorted({y_val[h] for h in series_val})
    wrong = {f: np.zeros(len(cand)) for f in fams}
    n_f = {f: 0 for f in fams}
    for hh, s in series_val.items():
        n_f[y_val[hh]] += 1
        v, p = _drops(s)
        if not len(v):
            continue
        j = np.searchsorted(-v, -cand, side="left")    # lần đầu v_j <= α
        bad = np.array([pp != y_val[hh] for pp in p] + [False])
        wrong[y_val[hh]] += bad[j]
    if mode == "pooled":
        rate = sum(wrong.values()) / len(series_val)
    else:
        rate = np.mean([wrong[f] / n_f[f] for f in fams], axis=0)
    return float(cand[rate <= cfg.TARGET_FPR].max())


def _feasible(series: dict, alpha: float) -> bool:
    """α khả thi = α > 0 và báo động ít nhất 1 lần chạy của tập hiệu chỉnh. _choose_alpha trả 0 (malfam) hoặc một
    giá trị dưới mức π nhỏ nhất (mirai, alpha_for_rate) khi không có α nào đạt mục tiêu: cả hai đều không bao giờ báo."""
    return bool(alpha > 0 and any(len(s) and min(x[1] for x in s) <= alpha for s in series.values()))


def _per_run(series: dict, alpha: float, info_d: dict, task: str, variant: str) -> pd.DataFrame:
    rows = []
    for hh, s in series.items():
        t, pred, h, src = P.first_alarm(s, alpha)
        r = info_d[hh]
        y = r["MalwareFamily"]
        if task == "mirai":
            outcome = "none" if not np.isfinite(t) else ("alarm" if y == MIRAI else "false_alarm")
        else:
            outcome = "none" if not np.isfinite(t) else ("correct" if pred == y else "wrong")
        n_at = None
        if h is not None and src in ("strace", "pcap"):
            start = P.SKIP_ROWS if (variant == "bo100" and src == "strace") else 0
            n_at = min(start + h, int(r[f"n_{src}"]))    # lần chấm lúc kết thúc: tầm kế tiếp > số dòng thật
        rows.append({"Hash": hh, "Arch": r["Arch"], "y": y, "t_alarm": t, "source_at_alarm": src,
                     "h_at_alarm": h, "n_at_alarm": n_at, "pred_at_alarm": pred, "outcome": outcome,
                     "n_strace": int(r["n_strace"]), "sig_in_train": bool(r["sig_in_train"])})
    return pd.DataFrame(rows)


# ----------------------------------------------------------------------
# Tóm tắt
# ----------------------------------------------------------------------
def _q(x, q):
    return float(np.quantile(x, q, method="inverted_cdf")) if len(x) else np.nan


def _boot(t, fn, n=N_BOOT, seed=cfg.OFFLINE_SEED):
    """Khoảng tin cậy 95% bootstrap theo lần chạy; fn tính trên trục 1. inverted_cdf như _q: trung vị có thể là inf.
    Giữ cố định π và α (không tính độ lệch do hiệu chỉnh: xem kiểm tra chia đôi)."""
    if len(t) == 0:
        return (np.nan, np.nan)
    idx = np.random.default_rng(seed).integers(0, len(t), size=(n, len(t)))
    lo, hi = np.percentile(fn(t[idx]), [2.5, 97.5], method="inverted_cdf")
    return float(lo), float(hi)


def _cp(k: int, n: int, conf: float = 0.95):
    """Khoảng tin cậy chính xác Clopper-Pearson cho tỉ lệ k/n."""
    if n == 0:
        return (np.nan, np.nan)
    a = (1 - conf) / 2
    lo = 0.0 if k == 0 else float(beta.ppf(a, k, n - k + 1))
    hi = 1.0 if k == n else float(beta.ppf(1 - a, k + 1, n - k))
    return lo, hi


def _summ(pr: pd.DataFrame, task: str, rule: str) -> dict:
    """Tóm tắt 1 nhóm lần chạy. t = giờ báo động đúng (inf nếu bỏ lọt / báo sai họ)."""
    if task == "mirai":
        pos, neg = pr[pr["y"] == MIRAI], pr[pr["y"] == BENIGN]
        t = np.where(pos["outcome"] == "alarm", pos["t_alarm"], np.inf)
        k = int((neg["outcome"] == "false_alarm").sum())
        out = {"n_pos": len(pos), "n_benign": len(neg), "n_false_alarm": k,
               "fpr_run": k / len(neg) if len(neg) else np.nan}
        out["fpr_run_lo"], out["fpr_run_hi"] = _cp(k, len(neg))
    else:
        pos = pr
        t = np.where(pos["outcome"] == "correct", pos["t_alarm"], np.inf)
        k = int((pos["outcome"] == "wrong").sum())
        out = {"n_pos": len(pos), "n_wrong": k, "wrong_first_alarm": k / len(pos) if len(pos) else np.nan}
        out["wrong_first_alarm_lo"], out["wrong_first_alarm_hi"] = _cp(k, len(pos))
    n = len(t)
    out["no_alarm"] = float((pos["outcome"] == "none").mean()) if n else np.nan
    for T in REPORT_T:
        out[f"caught_by_{T}s"] = float((t <= T).mean()) if n else np.nan
        if T in CI_T:
            out[f"caught_by_{T}s_lo"], out[f"caught_by_{T}s_hi"] = _cp(int((t <= T).sum()), n)
    out["caught_total"] = float(np.isfinite(t).mean()) if n else np.nan
    out["median_ttd_s"], out["p90_ttd_s"] = _q(t, 0.5), _q(t, 0.9)
    med = lambda x: np.quantile(x, 0.5, axis=1, method="inverted_cdf")  # noqa: E731
    out["median_ttd_lo"], out["median_ttd_hi"] = _boot(t, med)
    # TTD cộng trễ forwarder (chỉ cộng vào báo động, không đổi báo động nào)
    for d in LAT_SHIFT:
        for T in LAT_T:
            out[f"caught_by_{T}s_lat{d:g}"] = float((t + d <= T).mean()) if n else np.nan
    if rule in ("strace", "pcap"):
        # như giây: lần chạy bỏ lọt tính là inf, để trung vị không chỉ tính trên lần chạy đã bắt
        n_at = pd.to_numeric(pos["n_at_alarm"], errors="coerce").to_numpy(dtype=float)
        n_at = np.where(np.isfinite(t), n_at, np.inf)
        out["median_n_at_alarm"], out["p90_n_at_alarm"] = _q(n_at, 0.5), _q(n_at, 0.9)
        out["median_n_at_alarm_lo"], out["median_n_at_alarm_hi"] = _boot(n_at, med)
        for N in ROWS_N:
            out[f"caught_by_n{N}"] = float((n_at <= N).mean()) if n else np.nan
    if rule in FUSED:
        src = pos["source_at_alarm"][np.isfinite(t)]
        for m in SOURCES:
            out[f"src_{m}"] = float((src == m).mean()) if len(src) else np.nan
    return out


def _groups(pr: pd.DataFrame, task: str) -> dict:
    archs = sorted(pr["Arch"].unique())
    g = {"tat_ca": pr}
    for a in archs:
        g[a] = pr[pr["Arch"] == a]
    if task == "malfam":
        for fam in sorted(pr["y"].unique()):
            g[f"ho_{fam}"] = pr[pr["y"] == fam]
        g[MINOR] = pr[pr["y"] != MIRAI]
    g[f"strace_gt{P.SKIP_ROWS}"] = pr[pr["n_strace"] > P.SKIP_ROWS]     # chấm được ở bo100
    new = ~pr["sig_in_train"].astype(bool)
    g["sig_moi"], g["sig_cu"] = pr[new], pr[~new]
    for a in archs:
        g[f"{a}_sig_moi"], g[f"{a}_sig_cu"] = pr[new & (pr["Arch"] == a)], pr[~new & (pr["Arch"] == a)]
    return {k: v for k, v in g.items() if len(v)}


def _confusion(pr: pd.DataFrame, key: dict) -> list:
    c = pr.assign(pred=pr["pred_at_alarm"].where(pr["outcome"] != "none", "none").fillna("none"))
    return [{**key, "y": y, "pred_at_alarm": p, "n": int(n)} for (y, p), n in c.groupby(["y", "pred"]).size().items()]


def _summ_rows(pr, task, rule, key, a) -> list:
    """Hàng tóm tắt cho mọi nhóm + ho_macro (trung bình đều các họ, malfam)."""
    out, fam_rows = [], []
    for gname, g in _groups(pr, task).items():
        row = {**key, "group": gname, "alpha": a, "alpha_exact": repr(a), **_summ(g, task, rule)}
        out.append(row)
        if gname.startswith("ho_") and gname != MINOR:
            fam_rows.append((gname[3:], row))
    if fam_rows:
        # Mirai chiếm ~96% mẫu mã độc: trung bình đều các họ để họ hiếm không bị che. Không có 1 n chung.
        keys = [k for k in fam_rows[0][1] if k.startswith("caught_") and not k.endswith(("_lo", "_hi"))]
        out.append({**key, "group": "ho_macro", "alpha": a, "alpha_exact": repr(a), "n_pos": np.nan,
                    "n_by_family": ";".join(f"{f}:{r['n_pos']}" for f, r in fam_rows),
                    **{k: float(np.mean([r[k] for _, r in fam_rows])) for k in keys + ["no_alarm",
                                                                                         "wrong_first_alarm"]}})
    return out


def evaluate(scores, info, final, pcap_t):
    """Báo cáo validation bằng π bỏ-một-ra; 'val_deployed' (main, pooled) bằng π của cả validation như bộ phát lại;
    test bằng π của cả validation."""
    info_d = info.to_dict("index")
    y_d, arch_d = info["MalwareFamily"].to_dict(), info["Arch"].to_dict()
    alphas = []
    summ = {"val": [], "test": []}
    per_run = {"val": [], "test": [], "val_deployed": []}
    conf = {"val": [], "test": []}
    parts = ("val", "test") if final else ("val",)
    hashes = scores["Hash"].unique()
    sched = {}
    for task in TASKS:
        for variant in VARIANTS:
            sc = _variant_scores(scores, task, variant)
            start = P.SKIP_ROWS if variant == "bo100" else 0
            for tm in P.TIME_MODELS:
                if (start, tm) not in sched:
                    sched[(start, tm)] = _schedules(info_d, hashes, start, tm, pcap_t)
                sch = sched[(start, tm)]
                ev = {part: _events(sc[sc["part"] == part], sch, "pi_loo" if part == "val" else "pi")
                      for part in parts}
                if variant == "main":
                    ev["val_deployed"] = _events(sc[sc["part"] == "val"], sch, "pi")
                for rule in _rules(task, variant):
                    if rule in P.OWN_CLOCK and tm != "U":
                        continue                       # sar, pcap có giờ riêng, không phụ thuộc giả định của strace
                    series = {part: {h: P.stat_series(e, rule) for h, e in e_.items()} for part, e_ in ev.items()}
                    for mode in ("pooled", "balanced") if variant == "main" else ("pooled",):
                        a = _choose_alpha(task, series["val"], y_d, arch_d, mode)
                        feas = _feasible(series["val"], a)
                        key = {"task": task, "variant": variant, "rule": rule, "time_model": tm,
                               "alpha_mode": mode, "clock": _clock(rule, tm)}
                        arow = {**key, "alpha": a, "feasible": feas}
                        for part in series:
                            if part == "val_deployed" and mode != "pooled":
                                continue
                            pr = _per_run(series[part], a, info_d, task, variant)
                            if rule not in ("strace", "pcap"):
                                pr["n_at_alarm"] = np.nan                  # số dòng chỉ có nghĩa với 1 nguồn
                            tot = _summ(pr, task, rule)
                            rates = {k: tot[k] for k in ("fpr_run", "fpr_run_lo", "fpr_run_hi", "wrong_first_alarm",
                                                         "wrong_first_alarm_lo", "wrong_first_alarm_hi",
                                                         "caught_by_2s", "caught_by_10s", "caught_total",
                                                         "median_ttd_s") if k in tot}
                            if part == "val_deployed":
                                per_run[part].append(pr.assign(**key))
                                arow.update({f"{k}_insample": v for k, v in rates.items()})
                                continue
                            per_run[part].append(pr.assign(**key))
                            summ[part] += [{**r, "feasible": feas} for r in _summ_rows(pr, task, rule, key, a)]
                            if task == "malfam":
                                conf[part] += _confusion(pr, key)
                            if part == "val":
                                arow.update(rates)
                            else:
                                alphas.append({**key, "part": "test", "alpha": a, "feasible": feas, **rates})
                        alphas.append({**arow, "part": "val"})
                        r = arow
                        print(f"[stream] {task:6s} {variant:5s} {rule:6s} {tm:3s} {mode:8s} α={a:.4g}"
                              + ("" if feas else " (KHÔNG khả thi)") + ": "
                              f"bắt ≤10s {r['caught_by_10s']:.3f}, tổng {r['caught_total']:.3f}, "
                              f"TTD trung vị {r['median_ttd_s']:.2f}s, "
                              + (f"FPR lần chạy {r['fpr_run']:.4f}" if task == "mirai" else
                                 f"báo sai họ {r['wrong_first_alarm']:.4f}")
                              + (f" (trong mẫu {r.get('fpr_run_insample', r.get('wrong_first_alarm_insample')):.4f})"
                                 if "caught_by_10s_insample" in r else ""))
    return pd.DataFrame(alphas), summ, per_run, conf, sched


# ----------------------------------------------------------------------
# Kiểm tra chia đôi validation
# ----------------------------------------------------------------------
def _rates(pr: pd.DataFrame, task: str) -> dict:
    if task == "mirai":
        pos, neg = pr[pr["y"] == MIRAI], pr[pr["y"] == BENIGN]
        t = np.where(pos["outcome"] == "alarm", pos["t_alarm"], np.inf)
        out = {"false_rate": float((neg["outcome"] == "false_alarm").mean())}
        for a in sorted(neg["Arch"].unique()):
            out[f"false_rate_{a}"] = float((neg.loc[neg["Arch"] == a, "outcome"] == "false_alarm").mean())
    else:
        t = np.where(pr["outcome"] == "correct", pr["t_alarm"], np.inf)
        w = pr["outcome"] == "wrong"
        out = {"false_rate": float(w.mean()),
               "false_rate_macro": float(np.mean([w[pr["y"] == f].mean() for f in pr["y"].unique()])),
               "false_rate_minor": float(w[pr["y"] != MIRAI].mean())}
    out.update({"caught_by_2s": float((t <= 2).mean()), "caught_by_10s": float((t <= 10).mean())})
    return out


def splithalf(scores: pd.DataFrame, info: pd.DataFrame, sched: dict, n_rep: int = None):
    """main, strace U: chia validation làm 2 nửa (cùng tỉ lệ họ × chip). Nửa A: đuôi π + α như bản chính (π bỏ-một-ra);
    nửa B: π theo đuôi của A, α của A. Nửa B giống 1 tập lần chạy mới -> độ lệch tỉ lệ báo giả do hiệu chỉnh."""
    n_rep = n_rep or N_SPLITHALF
    info_d = info.to_dict("index")
    y_d, arch_d = info["MalwareFamily"].to_dict(), info["Arch"].to_dict()
    rows = []
    for task in TASKS:
        s = scores[(scores["variant"] == "main") & (scores["task"] == task)
                   & (scores["part"] == "val")].reset_index(drop=True)
        y = s["Hash"].map(y_d).to_numpy(dtype=object)
        p, pred = s["p"].to_numpy(dtype=float), s["pred"].to_numpy(dtype=object)
        err = (y == BENIGN) if task == "mirai" else (pred != y)
        groups = s.groupby(["source", "h"]).indices
        strata = info.loc[s["Hash"].unique(), ["MalwareFamily", "Arch"]]
        for rep in range(n_rep):
            rng = np.random.default_rng(cfg.OFFLINE_SEED + rep)
            A = set()
            for _, g in strata.groupby(["MalwareFamily", "Arch"]):
                k = len(g) // 2 + (int(rng.random() < 0.5) if len(g) % 2 else 0)   # lần chạy lẻ: A hay B ngẫu nhiên
                A.update(g.index[rng.permutation(len(g))[:k]])
            in_a = s["Hash"].isin(A).to_numpy()
            pi = np.empty(len(s))
            for ix in groups.values():
                a_ix, b_ix = ix[in_a[ix]], ix[~in_a[ix]]
                n_den = err[a_ix].sum() if task == "mirai" else len(a_ix)
                tail = P.Tail(p[a_ix][err[a_ix]], n_den)
                pi[a_ix] = tail.pi_loo(p[a_ix], err[a_ix])
                pi[b_ix] = tail.pi(p[b_ix])
            s2 = s.assign(pi_sh=pi)
            ev = {"A": _events(s2[in_a], sched, "pi_sh"), "B": _events(s2[~in_a], sched, "pi_sh")}
            for rule in _rules(task, "main"):
                ser = {half: {hh: P.stat_series(e, rule) for hh, e in e_.items()} for half, e_ in ev.items()}
                a = _choose_alpha(task, ser["A"], y_d, arch_d, "pooled")
                feas = _feasible(ser["A"], a)
                for half in ("A", "B"):
                    rows.append({"task": task, "rule": rule, "rep": rep, "half": half, "alpha": a, "feasible": feas,
                                 **_rates(_per_run(ser[half], a, info_d, task, "main"), task)})
        print(f"[stream] chia đôi {task}: {n_rep} lần xong")
    df = pd.DataFrame(rows)
    met = [c for c in df.columns if c.startswith(("false_rate", "caught_by"))]
    agg = []
    for (task, rule, half), g_all in df.groupby(["task", "rule", "half"]):
        g = g_all[g_all["feasible"]]                  # lần chia không có α khả thi: không báo gì, không tính vào TB
        r = {"task": task, "rule": rule, "half": half, "n_rep": len(g_all), "n_infeasible": int(len(g_all) - len(g))}
        for c in met:
            v = g[c].dropna()
            if len(v):
                r.update({f"{c}_mean": v.mean(), f"{c}_p10": v.quantile(0.1), f"{c}_p90": v.quantile(0.9)})
        r["share_false_rate_over_target"] = float((g["false_rate"] > cfg.TARGET_FPR).mean()) if len(g) else np.nan
        agg.append(r)
    return df, pd.DataFrame(agg)


# ----------------------------------------------------------------------
# Lưu
# ----------------------------------------------------------------------
def save_bundles(bundles, alphas):
    """alpha_by_tm[giả định giờ][luật] (α pooled, chọn trên π bỏ-một-ra). Luật 'sar', 'pcap' chỉ có ở U (có giờ
    riêng): bộ phát lại lấy U rồi đè bằng tm. π trong bundle dùng đuôi của cả validation."""
    os.makedirs(MODEL_DIR, exist_ok=True)
    a = alphas[(alphas["variant"] == "main") & (alphas["part"] == "val") & (alphas["alpha_mode"] == "pooled")]
    bad = a[~a["feasible"].astype(bool)]
    if len(bad):
        print("[stream] CẢNH BÁO: α không khả thi (luật sẽ không bao giờ báo động):",
              bad[["task", "rule", "time_model"]].to_dict("records"))
    for task, b in bundles.items():
        at = a[a["task"] == task]
        obj = {"task": task, "grids": P.GRIDS, "models": b, "lgbm": LGBM_KW, "calibration": "alpha_on_loo_val",
               "alpha_by_tm": {tm: {r["rule"]: r["alpha"] for _, r in at[at["time_model"] == tm].iterrows()}
                               for tm in P.TIME_MODELS},
               "infeasible": [(r["rule"], r["time_model"]) for _, r in at.iterrows() if not r["feasible"]]}
        with open(os.path.join(MODEL_DIR, f"bundle_{task}.pkl"), "wb") as f:
            pickle.dump(obj, f)


def _write_mark(obj):
    os.makedirs(os.path.dirname(MARK), exist_ok=True)
    with open(MARK, "w", encoding="utf-8") as f:
        json.dump(obj, f, ensure_ascii=False, indent=1, default=str)


def _read_mark():
    with open(MARK, encoding="utf-8") as f:
        return json.load(f)


def _open_test(force_reopen: bool) -> dict:
    """Ghi dấu TRƯỚC khi chấm test: nếu chạy hỏng giữa chừng thì vẫn biết test đã bị nhìn."""
    prev = None
    if os.path.exists(MARK):
        if not force_reopen:
            raise SystemExit(f"test đã mở 1 lần ({MARK}); theo đặc tả không mở lại")
        prev = _read_mark()
    history = (prev.get("history", []) + [{k: v for k, v in prev.items() if k != "history"}]) if prev else []
    mark = {"status": "opening", "opened_utc": dt.datetime.now(dt.timezone.utc).isoformat(),
            "force_reopen": prev is not None, "history": history}
    _write_mark(mark)
    return mark


def _guard_val_rerun(force_reopen: bool):
    """Sau khi test đã mở, chạy lại phần validation (chỉnh sau khi đã thấy test) bị chặn, trừ khi --force-reopen:
    khi đó ghi lại vào lịch sử của dấu."""
    if not os.path.exists(MARK):
        return
    if not force_reopen:
        raise SystemExit(f"test đã mở ({MARK}): không chạy lại validation (kết quả val/test của lần --final phải "
                         "đi cùng nhau). Nếu thật cần, dùng --force-reopen và ghi lý do.")
    mark = _read_mark()
    mark.setdefault("history", []).append({"val_rerun_utc": dt.datetime.now(dt.timezone.utc).isoformat()})
    _write_mark(mark)


def _save_full(df: pd.DataFrame, name: str):
    """Parquet thay vì report.save_csv: giữ đủ chữ số (bộ phát lại so giờ báo động với kết quả này) và nhỏ hơn nhiều."""
    df = df.astype({"pred_at_alarm": "string", "source_at_alarm": "string"})
    df.to_parquet(os.path.join(report.result_dir(EXP), f"{name}.parquet"), index=False)


def run(final: bool = False, force_reopen: bool = False) -> dict:
    if final:
        mark = _open_test(force_reopen)
    else:
        mark = None
        _guard_val_rerun(force_reopen)
    t0 = time.time()
    base = data.aligned()
    split = splits.get_split(base)
    info = _run_info(base, split)
    need = split["train"] + split["val"] + (split["test"] if final else [])
    pcap_t = _pcap_times(base, info, need)
    scores, qual, bundles = fit_all(base, split, info, final, pcap_t)
    report.save_csv(qual, EXP, "horizon_val")
    os.makedirs(MODEL_DIR, exist_ok=True)
    scores[scores["part"] == "val"].astype({"pred": "string"}).to_parquet(
        os.path.join(MODEL_DIR, "scores_val.parquet"), index=False)
    alphas, summ, per_run, conf, sched = evaluate(scores, info, final, pcap_t)
    save_bundles(bundles, alphas)
    report.save_json(alphas.to_dict("records"), EXP, "alpha")
    for part in ("val", "test") if final else ("val",):
        report.save_csv(pd.DataFrame(summ[part]), EXP, f"ttd_{part}")
        report.save_csv(pd.DataFrame(conf[part]), EXP, f"confusion_{part}")
        _save_full(pd.concat(per_run[part], ignore_index=True), f"per_run_{part}")
    _save_full(pd.concat(per_run["val_deployed"], ignore_index=True), "per_run_val_deployed")
    sh, sh_agg = splithalf(scores, info, sched[(0, "U")])
    report.save_csv(sh, EXP, "splithalf_val")
    report.save_csv(sh_agg, EXP, "splithalf_val_summary")
    out = {"split_id": split["split_id"], "final": final, "minutes": round((time.time() - t0) / 60, 1),
           "model": f"{MODEL} {LGBM_KW}", "target_rate": cfg.TARGET_FPR,
           "calibration": "π bỏ-một-ra trên validation để chọn α và báo cáo val; test/bộ phát lại dùng π cả val",
           "clocks": "sar thật; pcap = cộng dồn Number*IAT (cận dưới); strace = giả định U / F50",
           "lat_shift_s": list(LAT_SHIFT), "n_splithalf": N_SPLITHALF}
    if final:
        _write_mark({**mark, "status": "done", "done_utc": dt.datetime.now(dt.timezone.utc).isoformat(), **out})
    report.save_json(out, EXP, "summary")
    return out


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--final", action="store_true", help="mở test (chỉ 1 lần)")
    ap.add_argument("--force-reopen", action="store_true",
                    help="mở lại test, hoặc chạy lại validation sau khi test đã mở (trái đặc tả, phải ghi rõ lý do)")
    a = ap.parse_args()
    print(json.dumps(run(a.final, a.force_reopen), ensure_ascii=False, indent=1))
