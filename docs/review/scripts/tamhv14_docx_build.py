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
import struct
import tempfile
import zipfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))
TEXT_WIDTH = 9071          # bề rộng vùng chữ (dxa) của báo cáo: 11906 − 1701 − 1134
EL = re.compile(r"<w:p[ >].*?</w:p>|<w:tbl>.*?</w:tbl>", re.S)


class Rev:
    """Sinh thuộc tính w:id / w:author / w:date cho mỗi đánh dấu sửa đổi."""

    def __init__(self, author: str, start_id: int, clean: bool = False):
        self.author, self.next, self.clean = author, start_id, clean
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
    # độ rộng tối thiểu: từ dài nhất của cột (không ngắt giữa từ); phần còn lại chia theo độ dài nội dung
    clean = lambda t: re.sub(r"[`*]", "", t)  # noqa: E731
    char = 112                                    # dxa cho một ký tự cỡ chữ bảng (ước lượng, có dư)
    lo = [max(len(wd) for r in rows for wd in (clean(r[c]).split() or [""])) * char + 320 for c in range(ncol)]
    want = [min(60, max(len(clean(r[c])) for r in rows)) * char + 320 for c in range(ncol)]
    want = [max(a, b) for a, b in zip(lo, want)]
    if sum(lo) >= TEXT_WIDTH:
        w = [int(TEXT_WIDTH * x / sum(lo)) for x in lo]
    else:
        extra = [b - a for a, b in zip(lo, want)]
        room = TEXT_WIDTH - sum(lo)
        tot = sum(extra) or 1
        w = [int(a + min(e, room * e / tot)) for a, e in zip(lo, extra)]
        w = [int(x * TEXT_WIDTH / sum(w)) for x in w]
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


def md_to_xml(md: str, rev: Rev, ctx: "Ctx" = None) -> list:
    """Trả về danh sách phần tử XML (đoạn / bảng) đánh dấu chèn.
    `@@giữ_hình <đầu chú thích>`: giữ nguyên ảnh, chú thích, dòng nguồn cũ (không đánh dấu).
    `@@vẽ_lại <tên> | <chú thích mới> | <dòng nguồn mới>`: giữ khung ảnh cũ, thay tệp ảnh bằng
    docs/review/tamhv14_figures/tamhv14_<tên>.png, chú thích và dòng nguồn mới đánh dấu chèn."""
    out, blocks = [], re.split(r"\n\s*\n", md.strip())
    after_table = False
    for b in blocks:
        lines = b.strip("\n").split("\n")
        first = lines[0].strip()
        if first.startswith("@@giữ_hình "):
            out += ctx.keep(first[len("@@giữ_hình "):].strip())
            after_table = False
            continue
        if first.startswith("@@vẽ_lại "):
            parts = [x.strip().replace("\\|", "|")
                     for x in re.split(r"(?<!\\)\|", " ".join(ln.strip() for ln in lines)[len("@@vẽ_lại "):])]
            name, cap, src = parts[0], parts[1], (parts[2] if len(parts) > 2 else "Nguồn: nhóm thực hiện.")
            out.append(ctx.redraw(name, cap))
            style = "HinhCaption" if cap.startswith("Hình") else "SoDoCaption"
            out.append(_para(cap, rev, f'<w:pStyle w:val="{style}"/>'))
            out.append(_para(src, rev, '<w:pStyle w:val="NoteSmall"/>'))
            after_table = False
            continue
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
        elif first.startswith(">") and not re.search(r"\(\d+\.\d+\)\s*$", first):
            # khối trích (vd luật NẾU … THÌ): một đoạn, thụt trái 1 cm
            out.append(_para(" ".join(ln.lstrip("> ").strip() for ln in lines), rev,
                             '<w:ind w:left="567"/>'))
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


class Ctx:
    """Phần tử cũ của đoạn bị thay. Ảnh / chú thích được dùng lại thì chèn BẢN SAO (đánh dấu chèn), bản gốc vẫn đánh
    dấu xóa như mọi phần tử cũ, để bản đã chấp nhận và bản đã từ chối thay đổi đều đúng."""

    def __init__(self, old: list, tmp: str, rev: Rev):
        self.old, self.tmp, self.rev = old, tmp, rev

    def _caption(self, prefix: str) -> int:
        idx = [i for i, el in enumerate(self.old) if re.search(r'w:val="(HinhCaption|SoDoCaption)"', el)
               and _text(el).strip().startswith(prefix)]
        if len(idx) != 1:
            raise SystemExit(f"chú thích '{prefix}': tìm thấy {len(idx)} chỗ, cần đúng 1")
        i = idx[0]
        if "<w:drawing" not in self.old[i - 1]:
            raise SystemExit(f"chú thích '{prefix}': đoạn trước không phải ảnh")
        return i

    def _copy(self, el: str) -> str:
        el = re.sub(r"<w:bookmark(Start|End)[^>]*/>", "", el)
        el = re.sub(r'( w14:paraId| w14:textId)="[^"]*"', "", el)
        el = re.sub(r'(<wp:docPr id=")\d+(")', lambda m: f"{m.group(1)}{self.rev.next + 50000}{m.group(2)}", el)
        return _mark_pmark(_wrap_runs(el, "ins", self.rev), "ins", self.rev)

    def keep(self, prefix: str) -> list:
        i = self._caption(prefix)
        keep = [i - 1, i] + ([i + 1] if 'w:val="NoteSmall"' in self.old[i + 1] else [])
        return [self._copy(self.old[k]) for k in keep]

    def redraw(self, name: str, caption: str) -> str:
        num = re.match(r"^((?:Hình|Sơ đồ) \d+\.\d+)", caption).group(1)
        img = self.old[self._caption(num + ":") - 1]
        new_png = os.path.join(ROOT, "docs", "review", "tamhv14_figures", f"tamhv14_{name}.png")
        media = f"media/tamhv14_{name}.png"
        shutil.copyfile(new_png, os.path.join(self.tmp, "word", media))
        relp = os.path.join(self.tmp, "word", "_rels", "document.xml.rels")
        rels = open(relp, encoding="utf-8").read()
        rid = f"rIdTamhv14{name.replace('_', '')}"
        if rid not in rels:
            rels = rels.replace("</Relationships>", f'<Relationship Id="{rid}" Type="http://schemas.openxmlformats.org/'
                                f'officeDocument/2006/relationships/image" Target="{media}"/></Relationships>')
            open(relp, "w", encoding="utf-8").write(rels)
        img = re.sub(r'r:embed="[^"]+"', f'r:embed="{rid}"', img)
        w, h = struct.unpack(">II", open(new_png, "rb").read()[16:24])
        cx = 5486400                              # 6,0 inch: hình vẽ lại dùng gần hết bề rộng vùng chữ
        cy = int(cx * h / w)
        img = re.sub(r'(<wp:extent cx=")\d+(")', rf"\g<1>{cx}\2", img)
        img = re.sub(r'(<a:ext cx=")\d+(")', rf"\g<1>{cx}\2", img)
        img = re.sub(r'(<wp:extent cx="\d+" cy=")\d+(")', rf"\g<1>{cy}\2", img)
        img = re.sub(r'(<a:ext cx="\d+" cy=")\d+(")', rf"\g<1>{cy}\2", img)
        return self._copy(img)


def replace_section(body_els: list, heading: str, md: str, rev: Rev, keep_heading: bool = True,
                    stop_heading: str = None, tmp: str = None) -> list:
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
    ctx = Ctx(body_els[start:i1], tmp, rev)
    new = md_to_xml(md, rev, ctx)
    if rev.clean:                                   # bản sạch: bỏ phần cũ, bỏ dấu chèn
        new = [_strip_ins(el) for el in new]
        return body_els[:start] + new + body_els[i1:]
    old = [mark_deleted(el, rev) for el in ctx.old]
    return body_els[:start] + old + new + body_els[i1:]


def _strip_ins(el: str) -> str:
    el = re.sub(r"<w:ins [^>]*/>", "", el)
    el = re.sub(r"<w:ins [^>]*>|</w:ins>", "", el)
    return el.replace("<w:rPr></w:rPr>", "")


def build(src: str, dst: str, plan: list, author: str, clean: bool = False):
    tmp = tempfile.mkdtemp()
    with zipfile.ZipFile(src) as z:
        z.extractall(tmp)
    path = os.path.join(tmp, "word", "document.xml")
    x = open(path, encoding="utf-8").read()
    rev = Rev(author, max(int(i) for i in re.findall(r'w:id="(\d+)"', x)) + 1000, clean)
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
        els = replace_section(els, op["heading"], md, rev, op.get("keep_heading", True), op.get("stop"), tmp)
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
    # Chương 2: thay toàn bộ, nội dung từ bản đã duyệt theo từng mục (2.1, 2.2)
    {"heading": "CHƯƠNG 2: MÔ HÌNH ĐỀ XUẤT", "md": "docs/review/chuong2_ban_chot.md",
     "md_between": ("Mô hình đề xuất gồm hai phần", None)},
    # Chương 3: thay toàn bộ, nội dung từ bản đã duyệt theo từng mục (3.1, 3.2)
    {"heading": "CHƯƠNG 3: KẾT QUẢ THỰC NGHIỆM", "md": "docs/review/chuong3_ban_chot.md",
     "md_between": ("Chương này trình bày kết quả của phần ngoại tuyến", None)},
]

if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("src")
    ap.add_argument("dst")
    ap.add_argument("--author", default="tamhv14 (rà soát)")
    ap.add_argument("--clean", action="store_true", help="ghi bản sạch (đã áp mọi thay đổi), không đánh dấu sửa đổi")
    a = ap.parse_args()
    build(a.src, a.dst, PLAN, a.author, a.clean)
