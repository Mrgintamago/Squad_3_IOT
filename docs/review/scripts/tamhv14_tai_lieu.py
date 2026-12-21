"""
Đánh số lại Danh mục tài liệu tham khảo: giữ nguyên văn các mục cũ [1]–[32] (đọc từ báo cáo gốc), thêm các nguồn mới
của Chương 1–3 ([N1]–[N10], [Q1]), sắp theo tên tác giả / tổ chức như danh mục cũ (hai phần: Tiếng Anh; Website), và ghi
bảng đối chiếu số cũ → số mới. Tệp .md của các chương giữ số cũ; tamhv14_docx_build.py áp bảng đối chiếu khi dựng docx.

Thuộc phần rà soát báo cáo (docs/review), không phải pipeline.

Đầu ra docs/review/tamhv14_tai_lieu/: tamhv14_map.json (số cũ / mã nguồn mới → số mới), tamhv14_danh_muc.md (danh mục mới).

Chạy (từ gốc repo):  python docs/review/scripts/tamhv14_tai_lieu.py <báo cáo gốc.docx>
"""
import html
import json
import os
import re
import sys
import zipfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))
OUT = os.path.join(ROOT, "docs", "review", "tamhv14_tai_lieu")

# Mục mới (đã kiểm trang gốc 20/12, trừ N6, N10: nhóm tự kiểm trong trình duyệt trước khi nộp)
NEW_PAPERS = {
    "N4": "S. Nogueira, K. Sechidis, G. Brown, “On the Stability of Feature Selection Algorithms”, Journal of Machine "
          "Learning Research, vol. 18, no. 174, pp. 1–54, (2018).",
    "N5": "R. Geirhos, J.-H. Jacobsen, C. Michaelis, R. Zemel, W. Brendel, M. Bethge, F. A. Wichmann, “Shortcut learning "
          "in deep neural networks”, Nature Machine Intelligence, (2020), DOI: 10.1038/s42256-020-00257-z.",
    "N6": "A. Dachraoui, A. Bondu, A. Cornuéjols, “Early Classification of Time Series as a Non Myopic Sequential "
          "Decision Making Problem”, Machine Learning and Knowledge Discovery in Databases (ECML PKDD 2015), Lecture "
          "Notes in Computer Science, vol. 9284, Springer, 2015, pp. 433–447, DOI: 10.1007/978-3-319-23528-8_27.",
    "N7": "M. Rhode, P. Burnap, K. Jones, “Early-stage malware prediction using recurrent neural networks”, Computers & "
          "Security, vol. 77, pp. 578–594, (2018), DOI: 10.1016/j.cose.2018.05.010.",
    "N8": "M. Rhode, P. Burnap, A. Wedgbury, “Real-time malware process detection and automated process killing”, "
          "arXiv:1902.02598 (bản tiền in, chưa qua bình duyệt), 2019.",
    "N9": "R. Sun, X. Yuan, P. He, Q. Zhu, A. Chen, A. Gregio, D. Oliveira, X. Li, “Learning Fast and Slow: "
          "PROPEDEUTICA for Real-time Malware Detection”, arXiv:1712.01145 (bản tiền in), 2017.",
    "N10": "U. Mori, A. Mendiburu, E. Keogh, J. A. Lozano, “Reliable early classification of time series based on "
           "discriminating the classes over time”, Data Mining and Knowledge Discovery, vol. 31, no. 1, pp. 233–263, "
           "(2017), DOI: 10.1007/s10618-016-0462-1.",
}
NEW_WEB = {
    "N1": "AhnLab Security Emergency response Center (ASEC), Tsunami DDoS Malware Distributed to Linux SSH Servers, "
          "11/6/2023: https://asec.ahnlab.com/en/54647/ (truy cập 12/2026)",
    "N3": "GNU C Library (glibc), mã nguồn (commit 04e750e7): https://sourceware.org/git/glibc.git, bản sao "
          "https://github.com/bminor/glibc (truy cập 12/2026)",
    "N2": "Linux man-pages project (M. Kerrisk và cộng sự), syscalls(2) và các trang lời gọi hệ thống (commit "
          "ae6b2218): https://man7.org/linux/man-pages/ (truy cập 12/2026)",
}
# [27] QEMU documentation được thay bằng mục cụ thể hơn, dùng chung cho [Q1]
QEMU = ("QEMU Project, QEMU documentation, gồm mục User space emulator (docs/user/main.rst, commit e3245deb): "
        "https://www.qemu.org/docs/master/ (truy cập 12/2026)")


def sort_key(text):
    """Họ của tác giả đầu (dạng 'A. B. Họ, ...') hoặc tên tổ chức."""
    first = text.split(",")[0].strip()
    m = re.match(r"^(?:[A-Z][a-zA-Z]*\.[\s-]*)+(.+)$", first)
    name = (m.group(1) if m else first).strip()
    return name.lower()


def old_refs(docx):
    x = zipfile.ZipFile(docx).read("word/document.xml").decode("utf-8")
    x = x[x.index("DANH MỤC TÀI LIỆU THAM KHẢO"):]
    refs, part = {}, None
    for p in re.findall(r"<w:p[ >].*?</w:p>", x, flags=re.S):
        t = "".join(re.findall(r"<w:t[^>]*>([^<]*)</w:t>", p))
        if t.startswith("Tiếng Anh"):
            part = "paper"
        elif t.startswith("Danh mục các Website"):
            part = "web"
        m = re.match(r"^\[(\d+)\](.*)$", t)
        if m:
            refs[m.group(1)] = (part, html.unescape(m.group(2).strip()))
    return refs


def main(docx):
    old = old_refs(docx)
    papers = [(k, v) for k, (p, v) in old.items() if p == "paper"] + list(NEW_PAPERS.items())
    web = [(k, v) for k, (p, v) in old.items() if p == "web" and k != "27"] + list(NEW_WEB.items()) + [("27", QEMU)]
    papers.sort(key=lambda kv: (sort_key(kv[1]), kv[1]))
    web.sort(key=lambda kv: (sort_key(kv[1]), kv[1]))
    mapping, lines, n = {}, ["**Tiếng Anh:**", ""], 0
    for k, v in papers:
        n += 1
        mapping[k] = n
        lines += [f"[{n}]\t{v}", ""]
    lines += ["**Danh mục các Website tham khảo:**", ""]
    for k, v in web:
        n += 1
        mapping[k] = n
        lines += [f"[{n}]\t{v}", ""]
    mapping["Q1"] = mapping["27"]
    os.makedirs(OUT, exist_ok=True)
    json.dump(mapping, open(os.path.join(OUT, "tamhv14_map.json"), "w", encoding="utf-8"), ensure_ascii=False, indent=1)
    open(os.path.join(OUT, "tamhv14_danh_muc.md"), "w", encoding="utf-8").write("\n".join(lines))
    print(f"[tài liệu] {n} mục; đối chiếu:", ", ".join(f"{k}→{v}" for k, v in mapping.items()))


if __name__ == "__main__":
    main(sys.argv[1])
