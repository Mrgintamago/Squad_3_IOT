"""
Ghi kết quả thí nghiệm: outputs/results/offline/<thí nghiệm>/*.csv|json
và outputs/figures/offline/<thí nghiệm>/*.png. Mọi file đều nhỏ, đưa lên git được.
"""

import json
import os

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402
import numpy as np  # noqa: E402
import pandas as pd  # noqa: E402

import config as cfg  # noqa: E402


def result_dir(exp: str) -> str:
    d = os.path.join(cfg.OFFLINE_RESULTS_DIR, exp)
    os.makedirs(d, exist_ok=True)
    return d


def figure_dir(exp: str) -> str:
    d = os.path.join(cfg.OFFLINE_FIGURES_DIR, exp)
    os.makedirs(d, exist_ok=True)
    return d


def _default(o):
    if isinstance(o, (np.integer,)):
        return int(o)
    if isinstance(o, (np.floating,)):
        return float(o)
    if isinstance(o, (np.ndarray, set)):
        return list(o)
    return str(o)


def save_csv(df: pd.DataFrame, exp: str, name: str) -> str:
    path = os.path.join(result_dir(exp), f"{name}.csv")
    df.to_csv(path, index=False, float_format="%.4f")
    return path


def save_json(obj, exp: str, name: str) -> str:
    path = os.path.join(result_dir(exp), f"{name}.json")
    with open(path, "w", encoding="utf-8") as f:
        json.dump(obj, f, ensure_ascii=False, indent=1, default=_default)
    return path


def save_fig(fig, exp: str, name: str) -> str:
    path = os.path.join(figure_dir(exp), f"{name}.png")
    fig.savefig(path, dpi=120, bbox_inches="tight")
    plt.close(fig)
    return path


def new_fig(w: float = 8, h: float = 5, **kw):
    return plt.subplots(figsize=(w, h), **kw)
