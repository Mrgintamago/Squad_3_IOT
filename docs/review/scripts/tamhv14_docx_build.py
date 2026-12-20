"""
Đưa nội dung đã chốt (tệp .md trong docs/review) vào báo cáo ngắn (.docx), dạng ĐÁNH DẤU SỬA ĐỔI (track changes) để
nhóm xem và chấp nhận / từ chối từng chỗ trong Word.

Tệp này thuộc phần rà soát báo cáo (docs/review), KHÔNG phải một bước của pipeline. Không sửa tệp gốc: đọc báo cáo,
ghi bản mới.

Thao tác (khai báo trong PLAN ở cuối tệp):
    replace_section  thay toàn bộ nội dung từ một tiêu đề tới trước tiêu đề kế tiếp cùng hoặc cao hơn cấp bằng nội dung
                     một tệp .md (phần cũ đánh dấu xóa, phần mới đánh dấu chèn).
Định dạng .md được hỗ trợ (đúng các kiểu đoạn của báo cáo):
    ## / ###            Heading2 / Heading3
    đoạn thường         thụt dòng đầu 1 cm (như báo cáo)
    - mục               đoạn bắt đầu bằng "- " (báo cáo không dùng danh sách tự động)
    1. mục              đoạn bắt đầu bằng "1. "
    > công thức (1.1)   đoạn công thức: căn giữa, số công thức căn phải
    *Bảng x: …*         BangCaption (tương tự *Hình …* → HinhCaption, *Sơ đồ …* → SoDoCaption)
    | bảng |            bảng TableGrid, chữ TableText, hàng đầu in đậm căn giữa
    Nguồn: … (sau bảng) NoteSmall
    **đậm**, *nghiêng*, `mã` (mã giữ chữ thường của báo cáo)

Chạy (từ gốc repo):
    python docs/review/scripts/tamhv14_docx_build.py <báo cáo gốc.docx> <báo cáo mới.docx> [--author TÊN]
"""
import argparse
import datetime
import html
import os
import re
import shutil
import tempfile
import zipfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))
TEXT_WIDTH = 9071          # bề rộng vùng chữ (dxa) của báo cáo: 11906 − 1701 − 1134
EL = re.compile(r"<w:p[ >].*?</w:p>|<w:tbl>.*?</w:tbl>", re.S)


class Rev:
    """Sinh thuộc tính w:id / w:author / w:date cho mỗi đánh dấu sửa đổi."""

    def __init__(self, author: str, start_id: int):
        self.author, self.next = author, start_id
        self.date = datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")

    def attrs(self) -> str:
        self.next += 1
        return f'w:id="{self.next}" w:author="{html.escape(self.author)}" w:date="{self.date}"'


# ---------------------------------------------------------------- đánh dấu xóa / chèn trên XML có sẵn

def _mark_pmark(p: str, tag: str, rev: Rev) -> str:
    """Thêm <w:del/> hoặc <w:ins/> vào rPr của dấu đoạn (đứng đầu rPr theo lược đồ)."""
    mark = f"<w:{tag} {rev.attrs()}/>"
    m = re.search(r"<w:pPr>(.*?)</w:pPr>", p, re.S)
    if not m:
        return re.sub(r"(<w:p(?: [^>]*)?>)", r"\1<w:pPr><w:rPr>" + mark.replace("\\", "\\\\") + "</w:rPr></w:pPr>", p, 1)
    ppr = m.group(1)
    if "<w:rPr>" in ppr:
        ppr = ppr.replace("<w:rPr>", "<w:rPr>" + mark, 1)
    else:
        # rPr phải đứng trước sectPr / pPrChange nếu có
        cut = min([i for i in (ppr.find("<w:sectPr"), ppr.find("<w:pPrChange")) if i >= 0] or [len(ppr)])
        ppr = ppr[:cut] + "<w:rPr>" + mark + "</w:rPr>" + ppr[cut:]
    return p[:m.start(1)] + ppr + p[m.end(1):]


def _wrap_runs(s: str, tag: str, rev: Rev) -> str:
    def one(m):
        r = m.group(0)
        if tag == "del":
            r = r.replace("<w:t>", "<w:delText>").replace("<w:t ", "<w:delText ").replace("</w:t>", "</w:delText>")
            r = r.replace("<w:instrText", "<w:delInstrText").replace("</w:instrText>", "</w:delInstrText>")
        return f"<w:{tag} {rev.attrs()}>{r}</w:{tag}>"
    return re.sub(r"<w:r>.*?</w:r>|<w:r [^>]*>.*?</w:r>", one, s, flags=re.S)


def mark_deleted(el: str, rev: Rev) -> str:
    if el.startswith("<w:tbl>"):
        el = re.sub(r"<w:p[ >].*?</w:p>", lambda m: _wrap_runs(m.group(0), "del", rev), el, flags=re.S)
        el = re.sub(r"</w:trPr>", lambda m: f"<w:del {rev.attrs()}/></w:trPr>", el)
        el = re.sub(r"(<w:tr(?: [^>]*)?>)(?!<w:tblPrEx|<w:trPr)", lambda m: m.group(1) + f"<w:trPr><w:del {rev.attrs()}/></w:trPr>", el)
        return el
    return _mark_pmark(_wrap_runs(el, "del", rev), "del", rev)


# ---------------------------------------------------------------- .md → XML (đánh dấu chèn)

def _esc(t: str) -> str:
    return html.escape(t, quote=False)


def _runs(text: str, rev: Rev, base_rpr: str = "") -> str:
    """Chuỗi có **đậm**, *nghiêng*, `mã` → các run, mỗi run bọc <w:ins>."""
    out = []
    for tok in re.split(r"(\*\*.+?\*\*|(?<![\w*\\])\*[^*\s][^*]*?(?<!\\)\*(?![\w*])|`[^`]+`)", text):
        if not tok:
            continue
        rpr = base_rpr
        if tok.startswith("**") and tok.endswith("**"):
            tok, rpr = tok[2:-2], base_rpr + "<w:b/>"
        elif tok.startswith("*") and tok.endswith("*") and len(tok) > 2:
            tok, rpr = tok[1:-1], base_rpr + "<w:i/>"
        elif tok.startswith("`") and tok.endswith("`"):
            tok = tok[1:-1]
        tok = tok.replace("\\*", "*").replace("\\|", "|")
        rp = f"<w:rPr>{rpr}</w:rPr>" if rpr else ""
        for i, part in enumerate(tok.split("\t")):
            if i:
                out.append(f"<w:ins {rev.attrs()}><w:r>{rp}<w:tab/></w:r></w:ins>")
            if part:
                out.append(f'<w:ins {rev.attrs()}><w:r>{rp}<w:t xml:space="preserve">{_esc(part)}</w:t></w:r></w:ins>')
    return "".join(out)


def _para(text: str, rev: Rev, ppr: str = '<w:ind w:firstLine="567"/>', rpr: str = "") -> str:
    return f"<w:p><w:pPr>{ppr}<w:rPr><w:ins {rev.attrs()}/></w:rPr></w:pPr>{_runs(text, rev, rpr)}</w:p>"


def _table(rows: list, rev: Rev) -> str:
    ncol = max(len(r) for r in rows)
    rows = [r + [""] * (ncol - len(r)) for r in rows]
    weight = [max(6, len(rows[0][c].strip()) + 3, min(60, max(len(r[c]) for r in rows))) for c in range(ncol)]
    w = [int(TEXT_WIDTH * x / sum(weight)) for x in weight]
    w[-1] += TEXT_WIDTH - sum(w)
    grid = "".join(f'<w:gridCol w:w="{x}"/>' for x in w)
    out = [f'<w:tbl><w:tblPr><w:tblStyle w:val="TableGrid"/><w:tblW w:w="0" w:type="auto"/><w:jc w:val="center"/>'
           f'<w:tblLayout w:type="fixed"/><w:tblLook w:val="04A0" w:firstRow="1" w:lastRow="0" w:firstColumn="1" '
           f'w:lastColumn="0" w:noHBand="0" w:noVBand="1"/></w:tblPr><w:tblGrid>{grid}</w:tblGrid>']
    for i, r in enumerate(rows):
        hdr = "<w:tblHeader/>" if i == 0 else ""
        cells = []
        for c, txt in enumerate(r):
            jc = '<w:jc w:val="center"/>' if i == 0 else ""
            cells.append(f'<w:tc><w:tcPr><w:tcW w:w="{w[c]}" w:type="dxa"/></w:tcPr>'
                         + _para(txt.strip(), rev, f'<w:pStyle w:val="TableText"/>{jc}', "<w:b/>" if i == 0 else "")
                         + "</w:tc>")
        out.append(f'<w:tr><w:trPr><w:cantSplit/>{hdr}<w:jc w:val="center"/><w:ins {rev.attrs()}/></w:trPr>'
                   + "".join(cells) + "</w:tr>")
    out.append("</w:tbl>")
    return "".join(out)


def md_to_xml(md: str, rev: Rev) -> list:
    """Trả về danh sách phần tử XML (đoạn / bảng) đánh dấu chèn."""
    out, blocks = [], re.split(r"\n\s*\n", md.strip())
    after_table = False
    for b in blocks:
        lines = b.strip("\n").split("\n")
        first = lines[0].strip()
        if first.startswith("|"):
            rows = [[c for c in re.split(r"(?<!\\)\|", ln.strip())[1:-1]] for ln in lines
                    if ln.strip().startswith("|") and not re.match(r"^\|[\s:|-]+\|$", ln.strip())]
            out.append(_table(rows, rev))
            after_table = True
            continue
        if first.startswith("### "):
            out.append(_para(first[4:], rev, '<w:pStyle w:val="Heading3"/>'))
        elif first.startswith("## "):
            out.append(_para(first[3:], rev, '<w:pStyle w:val="Heading2"/>'))
        elif re.match(r"^\*(Bảng|Hình|Sơ đồ) [^*]+\*$", first) and len(lines) == 1:
            style = {"Bảng": "BangCaption", "Hình": "HinhCaption", "Sơ đồ": "SoDoCaption"}[re.match(r"^\*(Bảng|Hình|Sơ đồ)", first).group(1)]
            out.append(_para(first[1:-1], rev, f'<w:pStyle w:val="{style}"/>'))
        elif first.startswith(">"):
            for ln in lines:
                t = ln.lstrip("> ").strip()
                m = re.match(r"^(.*?)\s{2,}(\(\d+\.\d+\))$", t)
                t = f"\t{m.group(1)}\t{m.group(2)}" if m else t
                out.append(_para(t, rev, f'<w:tabs><w:tab w:val="center" w:pos="{TEXT_WIDTH // 2}"/>'
                                         f'<w:tab w:val="right" w:pos="{TEXT_WIDTH}"/></w:tabs>'))
        elif after_table and first.startswith("Nguồn"):
            out.append(_para(" ".join(ln.strip() for ln in lines), rev, '<w:pStyle w:val="NoteSmall"/>'))
        elif re.match(r"^(- |\d+\. )", first):
            items, cur = [], None
            for ln in lines:
                if re.match(r"^(- |\d+\. )", ln.strip()) and not ln.startswith("  "):
                    cur = [ln.strip()]
                    items.append(cur)
                else:
                    cur.append(ln.strip())
            for it in items:
                out.append(_para(" ".join(it), rev))
        else:
            out.append(_para(" ".join(ln.strip() for ln in lines), rev))
        after_table = False
    return out


# ---------------------------------------------------------------- thao tác trên tài liệu

def _text(el: str) -> str:
    return "".join(re.findall(r"<w:t[^>]*>([^<]*)</w:t>", el))


def _level(el: str) -> int:
    m = re.search(r'<w:pStyle w:val="Heading(\d)"/>', el)
    return int(m.group(1)) if m else 0


def replace_section(body_els: list, heading: str, md: str, rev: Rev, keep_heading: bool = True,
                    stop_heading: str = None) -> list:
    """Thay nội dung sau tiêu đề `heading` (khớp đầu chuỗi) tới trước tiêu đề cùng/cao cấp kế tiếp (hoặc `stop_heading`)."""
    idx = [i for i, el in enumerate(body_els) if _level(el) and _text(el).strip().startswith(heading)]
    if len(idx) != 1:
        raise SystemExit(f"tiêu đề '{heading}': tìm thấy {len(idx)} chỗ, cần đúng 1")
    i0, lv = idx[0], _level(body_els[idx[0]])
    i1 = i0 + 1
    while i1 < len(body_els):
        el = body_els[i1]
        if stop_heading and _level(el) and _text(el).strip().startswith(stop_heading):
            break
        if not stop_heading and _level(el) and _level(el) <= lv:
            break
        i1 += 1
    start = i0 + 1 if keep_heading else i0
    old = [mark_deleted(el, rev) for el in body_els[start:i1]]
    return body_els[:start] + old + md_to_xml(md, rev) + body_els[i1:]


def build(src: str, dst: str, plan: list, author: str):
    tmp = tempfile.mkdtemp()
    with zipfile.ZipFile(src) as z:
        z.extractall(tmp)
    path = os.path.join(tmp, "word", "document.xml")
    x = open(path, encoding="utf-8").read()
    rev = Rev(author, max(int(i) for i in re.findall(r'w:id="(\d+)"', x)) + 1000)
    b0 = x.index("<w:body>") + len("<w:body>")
    b1 = x.rindex("<w:sectPr")
    body = x[b0:b1]
    els = [m.group(0) for m in EL.finditer(body)]
    if "".join(els) != body:
        raise SystemExit("thân tài liệu có phần tử ngoài đoạn / bảng: cần xử lý thêm")
    for op in plan:
        md = open(os.path.join(ROOT, op["md"]), encoding="utf-8").read()
        if op.get("md_between"):
            a, z_ = op["md_between"]
            md = md[md.index(a):md.index(z_)] if z_ else md[md.index(a):]
        els = replace_section(els, op["heading"], md, rev, op.get("keep_heading", True), op.get("stop"))
    x = x[:b0] + "".join(els) + x[b1:]
    open(path, "w", encoding="utf-8").write(x)
    # Word cập nhật mục lục, số trang khi mở tệp
    sp = os.path.join(tmp, "word", "settings.xml")
    s = open(sp, encoding="utf-8").read()
    if "<w:updateFields" not in s:
        # updateFields đứng ngay trước phần tử đầu tiên trong danh sách dưới (thứ tự theo lược đồ CT_Settings)
        nxt = [s.find(t) for t in ("<w:hdrShapeDefaults", "<w:footnotePr", "<w:endnotePr", "<w:compat", "<w:docVars",
                                   "<w:rsids", "<m:mathPr", "<w:attachedSchema", "<w:themeFontLang",
                                   "<w:clrSchemeMapping", "<w:doNotIncludeSubdocsInStats", "<w:shapeDefaults",
                                   "<w:decimalSymbol", "<w:listSeparator") if s.find(t) >= 0]
        cut = min(nxt) if nxt else s.rindex("</w:settings>")
        s = s[:cut] + '<w:updateFields w:val="true"/>' + s[cut:]
        open(sp, "w", encoding="utf-8").write(s)
    if os.path.exists(dst):
        os.remove(dst)
    with zipfile.ZipFile(dst, "w", zipfile.ZIP_DEFLATED) as z:
        for root, _, files in os.walk(tmp):
            for f in files:
                full = os.path.join(root, f)
                z.write(full, os.path.relpath(full, tmp))
    shutil.rmtree(tmp)
    print(f"[docx] đã ghi {dst}")


PLAN = [
    # Chương 1: thay toàn bộ (giữ tiêu đề chương), nội dung từ bản chốt
    {"heading": "CHƯƠNG 1: CƠ SỞ LÝ THUYẾT", "md": "docs/review/chuong1_ban_chot.md",
     "md_between": ("Chương này trình bày các khái niệm", "\n---\n")},
]

if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("src")
    ap.add_argument("dst")
    ap.add_argument("--author", default="tamhv14 (rà soát)")
    a = ap.parse_args()
    build(a.src, a.dst, PLAN, a.author)
