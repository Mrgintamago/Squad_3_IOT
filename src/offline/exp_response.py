"""
E5 - Mô phỏng chuỗi phản ứng theo nấc (log -> cảnh báo -> chặn -> cô lập) trên luồng tiền tố STRACE:
đếm bao nhiêu mã độc bị chặn, chặn ở syscall thứ mấy, bao nhiêu lành tính bị chặn nhầm.
CHỈ MÔ PHỎNG: lệnh iptables được in ra dạng chuỗi trong nhật ký kiểm toán, KHÔNG thực thi.

Cách làm:
  1. Bài toán chính mirai (Mirai vs Benign); phụ binary (mọi mã độc vs Benign). Mỗi mốc N trong
     cfg.PREFIX_STRACE_N: lgbm (LGBM_KW) học trên đặc trưng N syscall đầu của train (split chính).
     Trên VALIDATION chọn τ_log (FPR lành tính 5%) và τ_alert (FPR lành tính 1%) cho từng mốc.
  2. Mỗi Hash test được "phát lại" qua các mốc theo thứ tự. Một mốc được chấm khi có dữ liệu mới so với
     mốc trước (N_{i-1} < n_strace): các mốc khi tiến trình còn chạy + 1 lần khi bản ghi kết thúc
     (giống TTD của exp_early). Ở mỗi lần chấm:
       mức 1 log      p > τ_log
       mức 2 cảnh báo p > τ_alert
       mức 3 chặn     có cảnh báo ở >= k trong m lần chấm gần nhất (chính sách (k, m))
       mức 4 cô lập   đã chặn VÀ vẫn cảnh báo ở 2 lần chấm tiếp theo sau khi chặn
     So sánh 3 chính sách (k, m) = (1,1), (2,3), (3,5). Các mốc liên tiếp KHÔNG độc lập (cùng 1 tiến trình,
     tiền tố lồng nhau) nên "k trong m" không phải k phép thử độc lập.
  3. Chỉ số test: mã độc - % bị chặn, mốc N lúc chặn (trung vị, p90) và số syscall đã thấy, % bỏ lọt;
     lành tính - % bị log / cảnh báo / chặn nhầm / cô lập nhầm (false restriction rate); tách theo kiến trúc.
  4. Nhật ký kiểm toán mẫu (~AUDIT_N Hash, chính sách (2,3)): mốc, mức, lý do (p, τ), lệnh giả lập + lệnh gỡ.
  5. Tỉ lệ cơ sở: precision của "chặn" nếu tỉ lệ mã độc thực tế là 1% và 0.1%.

Đầu ra outputs/results/offline/response/:
  thresholds.csv   τ_log, τ_alert, τ_alert_nghiem theo (bài toán, mốc N) + FPR/TPR trên val
  policy.csv       1 dòng / (bài toán, kiểu ngưỡng 1pct|nghiem, chính sách, nhóm): tỉ lệ đạt từng mức, mốc chặn, bỏ lọt
  policy_arch.csv  như trên theo kiến trúc
  hash_levels.csv  mức cao nhất + mốc chặn của từng Hash test, theo (bài toán, chính sách)
  audit_log.csv    nhật ký kiểm toán mẫu (lệnh in ra, KHÔNG chạy)
  base_rate.csv    precision của chặn ở tỉ lệ mã độc 1% / 0.1% (điểm + bi quan theo cận trên Wilson của FPR)
  summary.json     = giá trị run() trả về + ghi chú
Hình outputs/figures/offline/response/: max_level, block_horizon.
"""

import time

import numpy as np
import pandas as pd
from threadpoolctl import threadpool_limits

import config as cfg
from offline import data, metrics, report, splits, zoo

EXP = "response"
LGBM_KW = {"n_estimators": 150, "learning_rate": 0.2}   # nhanh hơn mặc định: 10 mốc x 2 bài toán
GRID = list(cfg.PREFIX_STRACE_N)
FPR_LOG, FPR_ALERT = 0.05, cfg.TARGET_FPR
# 2 kiểu ngưỡng cảnh báo: "1pct" = FPR lành tính val <= 1% (đặc tả); "nghiem" = điểm lành tính cao nhất trên val
# (FPR val = 0). Ngưỡng 1% dùng HẾT ngân sách báo nhầm kể cả khi đã tách hoàn hảo (phản biện độc lập 2026-10-21).
THRESHOLDS = {"1pct": FPR_ALERT, "nghiem": 0.0}
POLICIES = [(1, 1), (2, 3), (3, 5)]
ISOLATE_AFTER = 2          # số lần chấm liên tiếp sau khi chặn vẫn cảnh báo -> cô lập
AUDIT_POLICY, AUDIT_N = (2, 3), 20
BASE_RATES = [0.01, 0.001]
TASKS = {"mirai": data.MIRAI, "binary": data.MALWARE}
BENIGN = data.BENIGN
LEVELS = ["không", "log", "cảnh báo", "chặn", "cô lập"]
DEVICE_IP = "<ip_thiết_bị>"
CMD = {   # (lệnh áp dụng, lệnh gỡ) - chỉ in ra chuỗi
    3: (f"iptables -I FORWARD -s {DEVICE_IP} -p tcp --dport 23 -j DROP",
        f"iptables -D FORWARD -s {DEVICE_IP} -p tcp --dport 23 -j DROP"),
    4: (f"iptables -I FORWARD -s {DEVICE_IP} -j DROP && iptables -I FORWARD -d {DEVICE_IP} -j DROP",
        f"iptables -D FORWARD -s {DEVICE_IP} -j DROP && iptables -D FORWARD -d {DEVICE_IP} -j DROP"),
}

NOTES = {
    "mo_phong": "Không lệnh nào được thực thi; lệnh iptables chỉ in trong audit_log.csv kèm lệnh gỡ. Chặn ở mức 3 "
                "chỉ chặn Telnet (cổng 23, kênh lây lan chính của Mirai); cô lập chặn mọi lưu lượng vào/ra thiết bị.",
    "nguong": f"τ_log (FPR lành tính {FPR_LOG}) và τ_alert ({FPR_ALERT}) chọn trên validation cho TỪNG mốc; "
              "FPR tích lũy qua nhiều mốc có thể cao hơn - chính sách k trong m dùng để kìm lại.",
    "khong_doc_lap": "Các mốc liên tiếp là tiền tố lồng nhau của cùng 1 bản ghi nên điểm số tương quan mạnh; "
                     "'k trong m' giảm báo nhầm ít hơn so với giả định độc lập.",
    "khoi_dong": "exp_early cho thấy 2 syscall đầu (execve + set_thread_area / set_tls) đã tách gần như hoàn toàn "
                 "lành tính khỏi Mirai - đó là dấu vân tay mã khởi động của tập dữ liệu, không phải hành vi độc "
                 "hại. Mốc chặn rất sớm ở đây kế thừa lối tắt đó; không suy ra được thiết bị thật sẽ chặn sớm như vậy.",
    "dot_thu_thap": "Benign thu 01/2026, mã độc thu 2025 -> mirai/binary có nguy cơ học đợt thu thập (xem exp_audit).",
    "nguong_nho": "Từ mốc N=5, τ chỉ cỡ 1e-7..1e-5: mô hình đẩy gần như mọi lành tính về p ~ 0, nên ngưỡng nằm ở "
                  "đuôi điểm số lành tính và quyết định chặn nhạy với sai khác rất nhỏ (xem thresholds.csv).",
    "phan_bien": "Phản biện độc lập 2026-10-21: bỏ hẳn 100 syscall đầu vẫn tách Mirai/Benign (TPR 0,996), nên % chặn "
                 "~100% và mốc chặn sớm là lối tắt của dataset, không phải năng lực phát hiện hành vi. Mốc chặn chỉ "
                 "phản ánh k của chính sách. Kiểu ngưỡng 'nghiem' (FPR val = 0) cho thấy phần lớn chặn nhầm của "
                 "'1pct' là do quy tắc ngưỡng; 'bỏ lọt' của 3/5 là Mirai ARM 3-4 syscall (không đủ 3 lần chấm).",
    "ti_le_co_so": "Trên test, mã độc chiếm gần nửa số Hash; ngoài thực tế tỉ lệ thấp hơn nhiều nên precision của "
                   "chặn giảm mạnh dù FPR nhỏ (base_rate.csv).",
}


# ----------------------------------------------------------------------
# Điểm số theo mốc
# ----------------------------------------------------------------------
def _wilson(k: int, n: int, z: float = 1.96):
    if n == 0:
        return np.nan, np.nan
    p, d = k / n, 1 + z * z / n
    c = (p + z * z / (2 * n)) / d
    h = z * np.sqrt(p * (1 - p) / n + z * z / (4 * n * n)) / d
    return (0.0 if k == 0 else c - h), (1.0 if k == n else c + h)


def _scores(base: pd.DataFrame, split: dict, task: str):
    """P(dương tính) trên test theo từng mốc + ngưỡng chọn trên val.
    Trả về (info_test, S[n_test, n_mốc], T_log[n_mốc], {kiểu ngưỡng: T_alert[n_mốc]}, bảng ngưỡng)."""
    pos = TASKS[task]
    S, t_log, t_alert, t_strict, rows, info_te = [], [], [], [], [], None
    for n in GRID:
        t = time.perf_counter()
        X, y, info = data.get_xy(data.with_prefix(base, {"strace": n}), task, "strace")
        tr, va, te = splits.masks(info["Hash"], split)
        m = zoo.build("lgbm", **LGBM_KW).fit(X[tr], y[tr])
        s_va, s_te = m.proba(X[va], pos), m.proba(X[te], pos)
        neg_va = s_va[y[va] == BENIGN]
        tl, ta = metrics.threshold_at_fpr(neg_va, FPR_LOG), metrics.threshold_at_fpr(neg_va, FPR_ALERT)
        tst = metrics.threshold_at_fpr(neg_va, THRESHOLDS["nghiem"])
        if info_te is None:
            info_te = info[te].reset_index(drop=True)
        elif not (info[te]["Hash"].to_numpy() == info_te["Hash"].to_numpy()).all():
            raise RuntimeError("thứ tự Hash test khác nhau giữa các mốc")
        S.append(s_te)
        t_log.append(tl)
        t_alert.append(ta)
        t_strict.append(tst)
        rows.append({"task": task, "N": n, "tau_log": tl, "tau_alert": ta, "tau_alert_nghiem": tst,
                     "val_fpr_log": float((neg_va > tl).mean()), "val_fpr_alert": float((neg_va > ta).mean()),
                     "val_tpr_alert": float((s_va[y[va] != BENIGN] > ta).mean()), "fit_s": time.perf_counter() - t})
    taus = {"1pct": np.array(t_alert), "nghiem": np.array(t_strict)}
    return info_te, np.column_stack(S), np.array(t_log), taus, pd.DataFrame(rows)


# ----------------------------------------------------------------------
# Phát lại theo chính sách
# ----------------------------------------------------------------------
def _checks(n_strace: np.ndarray) -> np.ndarray:
    """chk[h, i] = mốc i được chấm cho Hash h (có dữ liệu mới so với mốc trước)."""
    prev = np.array([0] + GRID[:-1])
    return prev[None, :] < n_strace[:, None]


def _replay(p, tl, ta, chk, k, mwin):
    """Phát lại 1 Hash. Trả về (mức cao nhất, mốc chặn, sự kiện [(i, mức, p, τ)])."""
    alerts, events, level, blocked_at, after = [], [], 0, None, 0
    for i in np.flatnonzero(chk):
        lv = 2 if p[i] > ta[i] else (1 if p[i] > tl[i] else 0)
        alerts.append(lv == 2)
        if lv:
            events.append((i, lv, p[i], ta[i] if lv == 2 else tl[i]))
        if blocked_at is None and sum(alerts[-mwin:]) >= k:
            blocked_at = i
            events.append((i, 3, p[i], ta[i]))
        elif blocked_at is not None and level < 4:
            after = after + 1 if lv == 2 else ISOLATE_AFTER + 99   # 1 lần không cảnh báo -> không cô lập nữa
            if after == ISOLATE_AFTER:
                events.append((i, 4, p[i], ta[i]))
                level = 4
        level = max(level, lv, 3 if blocked_at is not None else 0)
    return level, blocked_at, events


def _hash_levels(task, info, S, tl, ta, chk, n_strace, mode="1pct") -> tuple:
    rows, logs = [], {}
    for k, mwin in POLICIES:
        for h in range(len(info)):
            lv, b, ev = _replay(S[h], tl, ta, chk[h], k, mwin)
            rows.append({"task": task, "nguong": mode, "policy": f"{k}/{mwin}", "Hash": info["Hash"].iat[h], "Arch": info["Arch"].iat[h],
                         "label": info["MalwareFamily"].iat[h], "malware": info["MalwareFamily"].iat[h] != BENIGN,
                         "max_level": lv, "block_N": GRID[b] if b is not None else np.nan,
                         "block_obs": min(GRID[b], n_strace[h]) if b is not None else np.nan,
                         "n_strace": int(n_strace[h])})
            if (k, mwin) == AUDIT_POLICY:
                logs[h] = ev
    return pd.DataFrame(rows), logs


def _q(x, q):
    x = np.asarray(x, dtype=float)
    x = x[np.isfinite(x)]
    return float(np.quantile(x, q, method="inverted_cdf")) if len(x) else np.nan


def _group_stats(g: pd.DataFrame) -> dict:
    out = {"n": len(g)}
    for lv in (1, 2, 3, 4):
        k = int((g["max_level"] >= lv).sum())
        out[f"rate_{LEVELS[lv].replace(' ', '_')}"] = k / max(len(g), 1)
    k = int((g["max_level"] >= 3).sum())
    out["block_lo"], out["block_hi"] = _wilson(k, len(g))
    out["block_N_p50"], out["block_N_p90"] = _q(g["block_N"], 0.5), _q(g["block_N"], 0.9)
    out["block_obs_p50"], out["block_obs_p90"] = _q(g["block_obs"], 0.5), _q(g["block_obs"], 0.9)
    return out


def _policy_table(lv: pd.DataFrame, by: list) -> pd.DataFrame:
    rows = []
    keys = ["task", "nguong", "policy"] + by
    for key, g in lv.groupby(keys):
        for grp, gg in (("mã độc", g[g["malware"]]), ("lành tính", g[~g["malware"]])):
            rows.append({**dict(zip(keys, key)), "group": grp, **_group_stats(gg)})
    out = pd.DataFrame(rows)
    out["bo_lot"] = np.where(out["group"] == "mã độc", 1 - out["rate_chặn"], np.nan)
    return out


def _base_rate(pol: pd.DataFrame) -> pd.DataFrame:
    rows = []
    def prec(tpr, fpr, pi):
        return tpr * pi / (tpr * pi + fpr * (1 - pi)) if tpr * pi + fpr * (1 - pi) > 0 else np.nan
    for (task, mode, policy), g in pol.groupby(["task", "nguong", "policy"]):
        tpr = float(g.loc[g["group"] == "mã độc", "rate_chặn"].iloc[0])
        b = g[g["group"] == "lành tính"].iloc[0]
        fpr, fpr_hi = float(b["rate_chặn"]), float(b["block_hi"])     # block_hi = cận trên Wilson 95%
        for pi in BASE_RATES:
            rows.append({"task": task, "nguong": mode, "policy": policy, "ti_le_ma_doc": pi, "tpr_chan": tpr,
                         "fpr_chan": fpr, "fpr_chan_wilson_hi": fpr_hi, "precision_chan": prec(tpr, fpr, pi),
                         # FPR đo được rất nhỏ (VD 0/1.865) -> precision điểm lạc quan; dùng cận trên Wilson
                         "precision_chan_bi_quan": prec(tpr, fpr_hi, pi),
                         "chan_nham_moi_1000_thiet_bi_lanh": fpr * 1000})
    return pd.DataFrame(rows)


def _audit(info, logs, lv_pol: pd.DataFrame, rng) -> pd.DataFrame:
    """~AUDIT_N Hash: ưu tiên ca đáng xem (lành tính bị chặn, mã độc bỏ lọt), còn lại lấy ngẫu nhiên."""
    lv_pol = lv_pol.reset_index(drop=True)
    fp = list(lv_pol.index[~lv_pol["malware"] & (lv_pol["max_level"] >= 3)])
    fn = list(lv_pol.index[lv_pol["malware"] & (lv_pol["max_level"] < 3)])
    pick = fp[:AUDIT_N // 4] + fn[:AUDIT_N // 4]
    for mal in (True, False):
        pool = [i for i in lv_pol.index[lv_pol["malware"] == mal] if i not in pick]
        pick += list(rng.choice(pool, min(len(pool), (AUDIT_N - len(pick)) // (2 if mal else 1)), replace=False))
    rows = []
    for h in sorted(pick):
        ev = logs[h] or [(None, 0, np.nan, np.nan)]
        for i, level, p, tau in ev:
            cmd, undo = CMD.get(level, ("", ""))
            rows.append({"Hash": info["Hash"].iat[h], "Arch": info["Arch"].iat[h], "label": info["MalwareFamily"].iat[h],
                         "N": GRID[i] if i is not None else np.nan, "level": level, "level_name": LEVELS[level],
                         "p": f"{p:.3e}", "tau": f"{tau:.3e}",   # điểm rất nhỏ: ghi dạng 1e-5 thay vì 0.0000
                         "ly_do": f"p={p:.3e} > τ={tau:.3e}" if level else "không vượt ngưỡng ở mốc nào",
                         "lenh_gia_lap_KHONG_CHAY": cmd, "lenh_go": undo})
    return pd.DataFrame(rows)


# ----------------------------------------------------------------------
# Hình
# ----------------------------------------------------------------------
def _fig_levels(lv: pd.DataFrame, task: str):
    g = lv[lv["task"] == task]
    tab = (g.assign(group=np.where(g["malware"], "mã độc", "lành tính"))
           .groupby(["policy", "group"])["max_level"].value_counts(normalize=True).unstack(fill_value=0))
    tab = tab.reindex(columns=range(5), fill_value=0)
    fig, ax = report.new_fig(9, 5)
    bottom = np.zeros(len(tab))
    colors = ["#d9d9d6", "#9ecae1", "#eda100", "#eb6834", "#a3221b"]
    labels = [f"{p}\n{grp}" for p, grp in tab.index]
    for lv_i in range(5):
        ax.bar(labels, tab[lv_i], bottom=bottom, color=colors[lv_i], label=LEVELS[lv_i])
        bottom += tab[lv_i].to_numpy()
    ax.set(ylabel="Tỉ lệ Hash test", xlabel="Chính sách k/m · nhãn thật",
           title=f"Mức phản ứng cao nhất đạt được ({task})")
    ax.legend(title="Mức", bbox_to_anchor=(1.01, 1), loc="upper left")
    report.save_fig(fig, EXP, f"max_level_{task}")


def _fig_block(lv: pd.DataFrame, task: str):
    g = lv[(lv["task"] == task) & lv["malware"] & lv["block_N"].notna()]
    fig, ax = report.new_fig(8, 5)
    bins = np.arange(len(GRID) + 1) - 0.5
    for policy, gg in g.groupby("policy"):
        ax.hist(gg["block_N"].map(GRID.index), bins=bins, histtype="step", lw=2, label=f"chính sách {policy}")
    ax.set_xticks(range(len(GRID)), GRID)
    ax.set(xlabel="Mốc N syscall lúc chặn", ylabel="Số Hash mã độc test", title=f"Mã độc bị chặn ở mốc nào ({task})")
    ax.legend()
    report.save_fig(fig, EXP, f"block_horizon_{task}")


# ----------------------------------------------------------------------
def run() -> dict:
    t0, rng = time.time(), np.random.default_rng(cfg.OFFLINE_SEED)
    with threadpool_limits(limits=cfg.N_JOBS):
        base = data.aligned()
        split = splits.get_split(base)
        n_strace_of = base.set_index("Hash")["n_strace"]
        thr, lvs, audit = [], [], None
        for task in TASKS:
            info, S, tl, taus, tab = _scores(base, split, task)
            n_strace = n_strace_of.loc[info["Hash"]].to_numpy()
            thr.append(tab)
            for mode, ta in taus.items():
                lv_m, logs_m = _hash_levels(task, info, S, tl, ta, _checks(n_strace), n_strace, mode)
                lvs.append(lv_m)
                if mode == "1pct":
                    lv, logs = lv_m, logs_m
            if task == "mirai":
                pol = lv[lv["policy"] == f"{AUDIT_POLICY[0]}/{AUDIT_POLICY[1]}"]
                audit = _audit(info, logs, pol, rng)
            print(f"[response] {task} xong ({time.time() - t0:.0f}s)")
    thr, lv = pd.concat(thr, ignore_index=True), pd.concat(lvs, ignore_index=True)
    pol, pol_arch = _policy_table(lv, []), _policy_table(lv, ["Arch"])
    br = _base_rate(pol)
    thr_csv = thr.assign(**{c: thr[c].map("{:.3e}".format) for c in ("tau_log", "tau_alert", "tau_alert_nghiem")})
    for name, d in (("thresholds", thr_csv), ("policy", pol), ("policy_arch", pol_arch), ("hash_levels", lv),
                    ("audit_log", audit), ("base_rate", br)):
        report.save_csv(d, EXP, name)
    lv1 = lv[lv["nguong"] == "1pct"]
    for task in TASKS:
        _fig_levels(lv1, task)
        _fig_block(lv1, task)

    def pick(task, grp, col, mode="1pct"):
        g = pol[(pol["task"] == task) & (pol["group"] == grp) & (pol["nguong"] == mode)]
        return {r.policy: (round(float(getattr(r, col)), 4) if np.isfinite(getattr(r, col)) else None)
                for r in g.itertuples()}

    arm = pol_arch[(pol_arch["task"] == "mirai") & (pol_arch["Arch"] == "ARM") & (pol_arch["nguong"] == "1pct")]
    out = {
        "split_id": split["split_id"], "grid_N": GRID, "policies": [f"{k}/{m}" for k, m in POLICIES],
        "model": {"name": "lgbm", **LGBM_KW, "fset": "strace (tiền tố)"},
        "mirai": {"chan_ma_doc": pick("mirai", "mã độc", "rate_chặn"),
                  "chan_nham_lanh_tinh": pick("mirai", "lành tính", "rate_chặn"),
                  "co_lap_nham_lanh_tinh": pick("mirai", "lành tính", "rate_cô_lập"),
                  "moc_chan_p50": pick("mirai", "mã độc", "block_N_p50"),
                  "moc_chan_p90": pick("mirai", "mã độc", "block_N_p90"),
                  "arm_chan_ma_doc": {r.policy: round(r._asdict()["rate_chặn"], 4) for r in
                                      arm[arm["group"] == "mã độc"].itertuples()},
                  "arm_chan_nham": {r.policy: round(r._asdict()["rate_chặn"], 4) for r in
                                    arm[arm["group"] == "lành tính"].itertuples()}},
        "binary": {"chan_ma_doc": pick("binary", "mã độc", "rate_chặn"),
                   "chan_nham_lanh_tinh": pick("binary", "lành tính", "rate_chặn")},
        "mirai_nguong_nghiem": {"chan_ma_doc": pick("mirai", "mã độc", "rate_chặn", "nghiem"),
                                "chan_nham_lanh_tinh": pick("mirai", "lành tính", "rate_chặn", "nghiem")},
        "precision_ti_le_co_so_1pct": {f"{r.task}:{r.nguong}:{r.policy}": [round(r.precision_chan, 4),
                                                                           round(r.precision_chan_bi_quan, 4)]
                                       for r in br[br["ti_le_ma_doc"] == 0.01].itertuples()},
        "caveats": [
            f"lgbm nhanh {LGBM_KW} cho mọi mốc; đặc trưng chỉ STRACE tiền tố (không dùng n_avail_strace).",
            "Mô phỏng trên bản ghi offline, không chạy lệnh thật; các mốc liên tiếp không độc lập.",
            NOTES["khoi_dong"], NOTES["phan_bien"],
        ],
        "runtime_s": round(time.time() - t0, 1),
    }
    report.save_json({**out, "notes": NOTES}, EXP, "summary")
    return out


if __name__ == "__main__":
    import json
    print(json.dumps(run(), ensure_ascii=False, indent=1, default=str)[:4000])
