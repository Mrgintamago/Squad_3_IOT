"""
Bước 10 rà soát báo cáo: tái lập các số của phần kết quả trực tuyến (Bảng 3.4–3.6) từ tệp gốc trong repo.

Dữ liệu vào (chỉ đọc):
    outputs/results/sandbox/20261103/live/live_20261103_111349.jsonl   mọi lần chấm của máy biên khi chạy thật 03/11
    outputs/results/sandbox/20261103/live/<thư mục>/*.edge.ndjson.gz   luồng NDJSON gốc của 80 lượt (giờ Ubuntu t_host)
    outputs/results/sandbox/20261103/runs.csv                            danh sách lượt, nhãn lành tính / mã độc
    outputs/results/hash_list.csv                                        họ của mẫu mã độc
    outputs/results/realtime/sandbox_live_202610{29}, 202611{02,03}_runs.csv   phát lại sandbox (luật bo100_nosar)
    outputs/models/shortcut/bo100_nosar/bundle_mirai.pkl                 α và kích thước bộ mô hình

Đầu ra docs/review/tamhv14_online_results/:
    tamhv14_live_runs.csv      80 lượt chạy thật: kiến trúc, loại, họ, có báo động, thời điểm và lần chấm báo đầu tiên
    tamhv14_live_summary.json  báo nhầm, phát hiện, ≤ 10 s, trung vị, báo động sau 120 s, độ trễ xử lý (n = số lần chấm)
    tamhv14_collect_runs.csv   mỗi lượt: thời điểm sự kiện strace / sar / pcap đầu tiên rời bộ thu thập (tính từ lúc gửi
                               lệnh chạy mẫu, cùng đồng hồ Ubuntu), số sự kiện, hụt số thứ tự, dropped, verified
    tamhv14_collect_summary.json
    tamhv14_replay.csv         phát lại sandbox: báo nhầm / phát hiện theo đợt và kiến trúc
    tamhv14_summary.json       gộp các số dùng trong Bảng 3.5, 3.6 và danh sách số chưa có nguồn

Chạy từ gốc repo:  python docs/review/scripts/tamhv14_online_results.py   (~1 phút)
"""

import glob
import gzip
import json
import os
import sys

import numpy as np
import pandas as pd

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))
sys.path[:0] = [os.path.join(ROOT, "src"), os.path.join(ROOT, "src", "realtime")]
import joblib  # noqa: E402

LIVE_DIR = os.path.join(ROOT, "outputs", "results", "sandbox", "20261103")
LIVE_LOG = os.path.join(LIVE_DIR, "live", "live_20261103_111349.jsonl")
HASH_LIST = os.path.join(ROOT, "outputs", "results", "hash_list.csv")
REPLAY = {d: os.path.join(ROOT, "outputs", "results", "realtime", f"sandbox_live_{d}_runs.csv")
          for d in ("20261029", "20261102", "20261103")}
BUNDLE = os.path.join(ROOT, "outputs", "models", "shortcut", "bo100_nosar", "bundle_mirai.pkl")
OUT = os.path.join(ROOT, "docs", "review", "tamhv14_online_results")


def _q(x, q):
    return float(np.percentile(x, q)) if len(x) else None


def _family_map() -> dict:
    hl = pd.read_csv(HASH_LIST)
    hcol = next(c for c in hl.columns if c.lower() in ("hash", "sha256"))
    fcol = next(c for c in hl.columns if "famil" in c.lower())
    return dict(zip(hl[hcol].astype(str).str.lower(), hl[fcol]))


def live(alpha: float, fam: dict) -> tuple:
    rows = [json.loads(line) for line in open(LIVE_LOG, encoding="utf-8")]
    df = pd.DataFrame(rows)
    df["family"] = np.where(df["kind"] == "benign", "Benign",
                            df["sha256"].str.lower().map(fam).fillna("?"))
    out = []
    for rid, g in df.sort_values("t_s").groupby("run_id"):
        hit = g[g["pi"] <= alpha]
        first = hit.iloc[0] if len(hit) else None
        out.append({"run_id": rid, "chip": g["chip"].iloc[0], "kind": g["kind"].iloc[0],
                    "family": g["family"].iloc[0], "sha8": g["sha256"].iloc[0][:8], "n_scorings": len(g),
                    "alarm": first is not None,
                    "t_first_alarm_s": float(first["t_s"]) if first is not None else None,
                    "first_alarm_model": f"{first['source']}-{first['h']}" if first is not None else None,
                    "first_alarm_at_end": bool(first["end"]) if first is not None else None})
    runs = pd.DataFrame(out)
    ben, mir = runs[runs["family"] == "Benign"], runs[runs["family"] == "Mirai"]
    oth = runs[~runs["family"].isin(["Benign", "Mirai"])]
    tm = mir.loc[mir["alarm"], "t_first_alarm_s"].to_numpy()
    tb = ben.loc[ben["alarm"], "t_first_alarm_s"].to_numpy()
    late = runs[runs["alarm"] & (runs["t_first_alarm_s"] > 120)]
    total_ms = df["total_s"].to_numpy() * 1000
    summ = {
        "n_runs": len(runs), "n_scorings": len(df), "alpha": alpha,
        "benign_false_alarm": f"{int(ben['alarm'].sum())}/{len(ben)}",
        "benign_false_alarm_by_chip": {c: f"{int(g['alarm'].sum())}/{len(g)}" for c, g in ben.groupby("chip")},
        "benign_alarm_time_median_s": _q(tb, 50),
        "mirai_detected": f"{int(mir['alarm'].sum())}/{len(mir)}",
        "mirai_detected_by_chip": {c: f"{int(g['alarm'].sum())}/{len(g)}" for c, g in mir.groupby("chip")},
        "mirai_within_10s": f"{int((tm <= 10).sum())}/{len(mir)}",
        "mirai_time_median_s": _q(tm, 50), "mirai_time_p90_s": _q(tm, 90),
        "other_families_detected": f"{int(oth['alarm'].sum())}/{len(oth)}",
        "other_families": oth["family"].value_counts().to_dict(),
        "alarms_after_120s": {"n": len(late), "all_at_end_of_run": bool(late["first_alarm_at_end"].all()),
                              "chips": late["chip"].value_counts().to_dict(),
                              "kinds": late["family"].value_counts().to_dict()},
        "scoring_latency_ms": {"median": _q(total_ms, 50), "p95": _q(total_ms, 95), "n": len(total_ms)},
    }
    return runs, summ


def collect() -> tuple:
    rows = []
    for path in sorted(glob.glob(os.path.join(LIVE_DIR, "live", "*", "*.edge.ndjson.gz"))):
        first = {}
        seqs = {"strace": [], "sar": [], "pcap_window": []}
        start = end = None
        with gzip.open(path, "rt", encoding="utf-8") as f:
            for line in f:
                r = json.loads(line)
                t = r["type"]
                if t == "run_start":
                    start = r
                elif t == "run_end":
                    end = r
                elif t in seqs:
                    seqs[t].append(r["seq"])
                    first.setdefault(t, r["t_host"])
        t0 = start["t_exec_host"] if start else None
        gaps = {k: int(max(v) - len(v)) if v else 0 for k, v in seqs.items()}
        rows.append({"folder": os.path.basename(os.path.dirname(path)), "run_id": start["run_id"] if start else None,
                     "chip": start["chip"] if start else None, "run_kind": start["run_kind"] if start else None,
                     "first_strace_s": first["strace"] - t0 if "strace" in first and t0 else None,
                     "first_sar_s": first["sar"] - t0 if "sar" in first and t0 else None,
                     "first_pcap_s": first["pcap_window"] - t0 if "pcap_window" in first and t0 else None,
                     "n_strace": len(seqs["strace"]), "n_sar": len(seqs["sar"]), "n_pcap": len(seqs["pcap_window"]),
                     "seq_gaps_total": sum(gaps.values()), "dropped": end.get("dropped") if end else None,
                     "verified": end.get("verified") if end else None})
    c = pd.DataFrame(rows)
    summ = {"n_runs": len(c), "verified_runs": int(c["verified"].fillna(False).astype(bool).sum()),
            "runs_with_seq_gaps": int((c["seq_gaps_total"] > 0).sum()), "dropped_total": int(c["dropped"].fillna(0).sum())}
    for k in ("first_strace_s", "first_sar_s", "first_pcap_s"):
        x = c[k].dropna().to_numpy()
        summ[k] = {"median": _q(x, 50), "p90": _q(x, 90), "n": len(x)}
        summ[k + "_by_chip"] = {ch: _q(g[k].dropna().to_numpy(), 50) for ch, g in c.groupby("chip")}
    return c, summ


def replay(fam: dict) -> pd.DataFrame:
    out = []
    for day, path in REPLAY.items():
        r = pd.read_csv(path)
        hcol = "sha256" if "sha256" in r.columns else None
        for (kind, chip), g in r.groupby(["kind", "chip"]):
            out.append({"day": day, "kind": kind, "chip": chip, "n": len(g), "alarm_any": int(g["alarm_any"].sum())})
        for kind, g in r.groupby("kind"):
            out.append({"day": day, "kind": kind, "chip": "tất cả", "n": len(g), "alarm_any": int(g["alarm_any"].sum())})
    return pd.DataFrame(out)


def run() -> dict:
    os.makedirs(OUT, exist_ok=True)
    B = joblib.load(BUNDLE)
    alpha = float(B["alpha_by_tm"]["U"]["any"])
    fam = _family_map()
    runs, ls = live(alpha, fam)
    runs.to_csv(os.path.join(OUT, "tamhv14_live_runs.csv"), index=False)
    json.dump(ls, open(os.path.join(OUT, "tamhv14_live_summary.json"), "w", encoding="utf-8"), ensure_ascii=False, indent=1)
    c, cs = collect()
    c.to_csv(os.path.join(OUT, "tamhv14_collect_runs.csv"), index=False)
    json.dump(cs, open(os.path.join(OUT, "tamhv14_collect_summary.json"), "w", encoding="utf-8"), ensure_ascii=False, indent=1)
    rp = replay(fam)
    rp.to_csv(os.path.join(OUT, "tamhv14_replay.csv"), index=False)
    summary = {"live_20261103": ls, "collect_20261103": cs,
               "bundle_bytes": os.path.getsize(BUNDLE),
               "replay_all_chips": rp[rp["chip"] == "tất cả"].to_dict("records"),
               "no_source_in_repo": ["phát lại sandbox 07/12 (7/40, 370/382, luật ba nguồn 39/40): chỉ có trong "
                                     "docs/worklog/quang.md, chưa có thư mục thí nghiệm / tệp kết quả",
                                     "truyền tới máy biên ~3 ms: outputs/results/sandbox/20261103/README.md (đo sau khi "
                                     "trừ lệch đồng hồ), chưa có script"]}
    json.dump(summary, open(os.path.join(OUT, "tamhv14_summary.json"), "w", encoding="utf-8"), ensure_ascii=False, indent=1)
    print(json.dumps(summary, ensure_ascii=False, indent=1, default=str))
    return summary


if __name__ == "__main__":
    run()
