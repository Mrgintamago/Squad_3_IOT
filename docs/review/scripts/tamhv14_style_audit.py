"""
Bước 12 của rà soát báo cáo: dò văn phong, thuật ngữ, cách viết số theo các quy ước đã chốt trong
docs/review/ghi_chu_thong_nhat_sua_bao_cao.md (bảng thuật ngữ, bước 1) và GLOSSARY.md.

Tệp này thuộc phần rà soát báo cáo (docs/review), KHÔNG phải một bước của pipeline chung. Chỉ đọc văn bản, không sửa.
Mỗi phát hiện là một GỢI Ý cần người đọc lại câu: quy tắc dựa trên mẫu chữ nên có thể bắt nhầm (vd "test" trong tên tệp,
"gộp" trong câu nói về phép hợp). Phần nằm trong `...` (mã) và trong bảng tham chiếu tài liệu được bỏ qua.

Đầu vào: một tệp .docx (đọc bằng pandoc), .md hoặc .txt (vd bản xuất văn bản của slide).
Đầu ra (thư mục --out, mặc định docs/review/tamhv14_style/):
    tamhv14_style_findings.csv  mỗi phát hiện: mục (tiêu đề gần nhất), số đoạn, nhóm, quy tắc, đoạn trích, đề xuất
    tamhv14_style_summary.csv   số phát hiện theo nhóm và quy tắc
    tamhv14_english_tokens.csv  từ tiếng Anh xuất hiện ngoài mã, theo tần suất (để rà thủ công)
    tamhv14_summary.json

Chạy (từ gốc repo):
    python docs/review/scripts/tamhv14_style_audit.py <đường dẫn báo cáo.docx> [--out THƯ_MỤC] [--tag TÊN]
"""

import argparse
import json
import os
import re
import subprocess
from collections import Counter

import pandas as pd

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))
PFX = "tamhv14_"   # quy ước: mọi tệp code / đầu ra của phần rà soát này có tiền tố tamhv14
W = r"(?<![\wÀ-ỹ])"     # biên từ trái cho tiếng Việt
E = r"(?![\wÀ-ỹ])"      # biên từ phải

# (nhóm, quy tắc, mẫu regex, đề xuất). Nhóm: thuật ngữ (bảng thuật ngữ đã chốt), số (bước 1.4), văn phong.
RULES = [
    ("thuật ngữ", "gộp / gom", W + r"((gộp|gom)(?=[^.]{0,40}(tên|lời gọi|cột|kiến trúc|ý nghĩa))|(được|đã) (gộp|gom))" + E,
     "lời gọi: 'chuẩn hóa tên cột lời gọi hệ thống'; cột 4 kiến trúc: 'hợp cột (∪)'"),
    ("thuật ngữ", "tái phân loại", r"tái phân loại", "'chuẩn hóa tên' (bước 5)"),
    ("thuật ngữ", "điểm hiếm / độ hiếm / π", r"điểm hiếm|độ hiếm|π", "'tỉ lệ vượt r' (bước 1.5)"),
    ("thuật ngữ", "tập tham chiếu", r"tập tham chiếu", "'tập hiệu chỉnh'"),
    ("thuật ngữ", "online / offline", W + r"(online|offline)" + E,
     "'trực tuyến' / 'ngoại tuyến'; chỉ ghi tiếng Anh ở lần đầu (bước 1.1)"),
    ("thuật ngữ", "phát hiện sống", r"phát hiện sống", "'phát hiện trực tuyến'"),
    ("thuật ngữ", "train / validation / test", W + r"(train|validation|test)" + E,
     "'tập huấn luyện' / 'tập kiểm định' / 'tập kiểm thử'"),
    ("thuật ngữ", "syscall", W + r"syscalls?" + E, "'lời gọi hệ thống'"),
    ("thuật ngữ", "chip / modality", W + r"(chip|modality|modalities)" + E, "'kiến trúc' / 'nguồn'"),
    ("thuật ngữ", "cảnh báo", r"cảnh báo", "quyết định của hệ thống: 'báo động'"),
    ("thuật ngữ", "tầm", W + r"tầm" + E, "'mốc quan sát'"),
    ("thuật ngữ", "drift", W + r"drift" + E, "'lệch miền (domain shift)'"),
    ("thuật ngữ", "gateway / TTD", W + r"(gateway|TTD)" + E, "'máy biên' / 'thời gian phát hiện'"),
    ("thuật ngữ", "điểm (cho xác suất)", W + r"điểm (số )?(của mô hình|xác suất|Mirai)",
     "'xác suất Mirai p' (bước 1.5)"),
    ("số", "dấu chấm thập phân", r"(?<![\d.,])(0\.\d+|\d+\.\d{4,})(?![\d.])",
     "dấu phẩy thập phân: 0,95 (chỉ bắt số dạng 0.xx; số mục như 2.1 không tính)"),
    ("số", "1,000 / 0,999x làm tròn", r"(?<![\d.,])1,000(?![\d])", "giá trị gần 1 ghi 4 chữ số: 0,9997 / 1,0000"),
    ("số", "số lớn thiếu dấu hàng nghìn", r"(?<![\w.,/])\d{5,}(?![\w.,])",
     "dấu chấm hàng nghìn: 17.023 (chỉ bắt số từ 5 chữ số, không dính chữ)"),
    ("văn phong", "đại từ 'ta' / 'chúng ta'", W + r"(chúng ta|ta)" + E, "chủ ngữ là phương pháp / đồ án / đại lượng"),
    ("văn phong", "sáo ngữ", r"đóng vai trò (quan trọng|then chốt)|vô cùng|hết sức|không chỉ\b.*\bmà còn|"
     r"mạnh mẽ|toàn diện|vượt trội|đột phá|nổi bật|đáng kể|có thể thấy (rằng)?|điều này cho thấy|nhìn chung|"
     r"một cách (hiệu quả|chính xác|đáng kể)|nhằm mục đích|tối ưu hóa",
     "viết cụ thể bằng số liệu hoặc bỏ"),
    ("văn phong", "gạch ngang dài", r"—", "tách câu hoặc dùng dấu phẩy / hai chấm"),
]
ALLOWED_EN = {  # tên riêng, tên công cụ, viết tắt đã định nghĩa: không tính là "từ tiếng Anh lẫn"
    "Mirai", "Gafgyt", "Bashlite", "DarkNexus", "Generic", "Tsunami", "Kaiten", "Agent", "Rudedevil", "Benign",
    "Unknown", "Malware", "Hash", "LightGBM", "XGBoost", "SHAP", "TreeSHAP", "LIME", "QEMU", "OpenWrt", "Linux", "ARM",
    "MIPS", "MIPSEL", "ELF", "IoT", "IoTPOT", "CIC", "YNU", "IoTMal", "MalwareBazaar", "GPT", "strace", "sar", "pcap",
    "tshark", "sadf", "sysstat", "glibc", "parquet", "DuckDB", "NDJSON", "Telnet", "SSH", "DDoS", "IRC", "MCC", "F1",
    "macro", "Canva", "Python", "GitHub", "repo", "sandbox", "bo100_nosar", "nosar", "bo100", "pcap2csv", "Nogueira",
    "Jaccard", "Spearman", "bootstrap", "conformal", "prediction", "offline", "online", "detection", "shortcut",
    "learning", "leakage", "domain", "shift", "calibration", "set", "the", "and", "of", "et", "al", "In", "Proc",
}


# Âm tiết tiếng Việt viết không dấu (vd "trung", "quan", "nhau"): không tính là từ tiếng Anh
_VN_SYLLABLE = re.compile(r"^(ngh|ng|nh|ch|gh|gi|kh|ph|th|tr|qu|[bcdghklmnpqrstvx])?[aeiouy]{1,3}(ch|ng|nh|[cmnpt])?$",
                          re.IGNORECASE)


def _read(path: str) -> str:
    if path.lower().endswith(".docx"):
        return subprocess.run(["pandoc", "-f", "docx", "-t", "gfm", "--wrap=none", path],
                              check=True, capture_output=True, text=True).stdout
    with open(path, encoding="utf-8") as f:
        return f.read()


def _paragraphs(md: str):
    """(mục, số đoạn, văn bản đã bỏ mã và ảnh). Dừng ở 'DANH MỤC TÀI LIỆU THAM KHẢO'."""
    section, out = "(đầu tệp)", []
    for i, block in enumerate(re.split(r"\n\s*\n", md)):
        b = block.strip()
        if not b:
            continue
        m = re.match(r"^#{1,6}\s+(.*)", b)
        if m:
            section = re.sub(r"\*", "", m.group(1)).strip()
            if "TÀI LIỆU THAM KHẢO" in section.upper():
                break
            continue
        if section.upper().startswith(("MỤC LỤC", "DANH MỤC CÁC BẢNG")):
            continue
        b = re.sub(r"<[^>]+>", " ", b)            # thẻ html (ảnh, neo)
        b = re.sub(r"`[^`]*`", " ", b)            # mã
        b = re.sub(r"https?://\S+", " ", b)       # đường dẫn
        b = re.sub(r"\[[^\]]*\]\([^)]*\)", " ", b)
        b = re.sub(r"\(#[^)]*\)", " ", b)       # neo mục lục
        out.append((section, i, b))
    return out


def _snippet(text: str, s: int, e: int, w: int = 60) -> str:
    return (("…" if s > w else "") + text[max(0, s - w):e + w].replace("\n", " ") + ("…" if e + w < len(text) else ""))


def run(path: str, out_dir: str, tag: str) -> dict:
    os.makedirs(out_dir, exist_ok=True)
    paras = _paragraphs(_read(path))
    rows, en = [], Counter()
    for section, i, text in paras:
        for grp, name, pat, fix in RULES:
            for m in re.finditer(pat, text, flags=re.IGNORECASE if grp == "thuật ngữ" else 0):
                rows.append({"tai_lieu": tag, "muc": section, "doan": i, "nhom": grp, "quy_tac": name,
                             "khop": m.group(0), "trich": _snippet(text, m.start(), m.end()), "de_xuat": fix})
        for w in re.findall(r"(?<![\wÀ-ỹ_])[A-Za-z][a-z]{3,}(?![\wÀ-ỹ_])", text):
            if _VN_SYLLABLE.match(w):
                continue
            if w not in ALLOWED_EN and w.capitalize() not in ALLOWED_EN and w.lower() not in ALLOWED_EN:
                en[w] += 1
    f = pd.DataFrame(rows)
    f.to_csv(os.path.join(out_dir, PFX + "style_findings.csv"), index=False)
    summ_tab = (f.groupby(["nhom", "quy_tac"]).size().rename("so_phat_hien").reset_index()
                .sort_values(["nhom", "so_phat_hien"], ascending=[True, False])) if len(f) else pd.DataFrame()
    summ_tab.to_csv(os.path.join(out_dir, PFX + "style_summary.csv"), index=False)
    pd.DataFrame(en.most_common(), columns=["tu", "so_lan"]).to_csv(
        os.path.join(out_dir, PFX + "english_tokens.csv"), index=False)
    bold = sum(t.count("**") // 2 for _, _, t in paras)
    summ = {"tai_lieu": tag, "so_doan": len(paras), "so_phat_hien": int(len(f)),
            "theo_nhom": f["nhom"].value_counts().to_dict() if len(f) else {},
            "theo_quy_tac": {r.quy_tac: int(r.so_phat_hien) for r in summ_tab.itertuples()} if len(f) else {},
            "so_cum_in_dam": bold, "tu_tieng_anh_khac_nhau": len(en),
            "tu_tieng_anh_nhieu_nhat": en.most_common(15)}
    with open(os.path.join(out_dir, PFX + "summary.json"), "w", encoding="utf-8") as fh:
        json.dump(summ, fh, ensure_ascii=False, indent=1)
    print(json.dumps(summ, ensure_ascii=False, indent=1))
    return summ


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("path")
    ap.add_argument("--out", default=os.path.join(ROOT, "docs", "review", "tamhv14_style"))
    ap.add_argument("--tag", default=None)
    a = ap.parse_args()
    run(a.path, a.out, a.tag or os.path.basename(a.path))
