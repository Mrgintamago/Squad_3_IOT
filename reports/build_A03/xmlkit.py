"""Helpers that emit WordprocessingML snippets in the exact style of BCDK_A02.docx."""
import re
from xml.sax.saxutils import escape

TEXT_W = 9071  # dxa, A4 minus margins 1701 + 1134
EMU_CM = 360000


class Ctx:
    def __init__(self):
        self.bm = 5000          # bookmark ids
        self.toc = 900100000    # _Toc names
        self.docpr = 1000
        self.entries = []       # (kind, level/style, anchor, text)


def esc(s):
    return escape(s, {'"': '&quot;'})


def runs(text, sz=None, bold=False):
    """Text with **bold** and *italic* inline markup -> runs."""
    out = []
    for part in re.split(r'(\*\*.+?\*\*|\*[^*]+?\*)', text):
        if not part:
            continue
        b, i = bold, False
        if part.startswith('**'):
            part, b = part[2:-2], True
        elif part.startswith('*'):
            part, i = part[1:-1], True
        rpr = ''
        if b:
            rpr += '<w:b/>'
        if i:
            rpr += '<w:i/>'
        if sz:
            rpr += f'<w:sz w:val="{sz}"/>'
        rpr = f'<w:rPr>{rpr}</w:rPr>' if rpr else ''
        out.append(f'<w:r>{rpr}<w:t xml:space="preserve">{esc(part)}</w:t></w:r>')
    return ''.join(out)


def p(text):
    return f'<w:p><w:pPr><w:ind w:firstLine="567"/></w:pPr>{runs(text)}</w:p>'


def li(text):
    return p('- ' + text)


def pagebreak():
    return '<w:p><w:r><w:br w:type="page"/></w:r></w:p>'


def bookmarked(ctx, style, text, extra_ppr='', kind=None):
    ctx.bm += 1
    ctx.toc += 1
    name = f'_Toc{ctx.toc}'
    ctx.entries.append((kind or style, name, text))
    return (f'<w:p><w:pPr><w:pStyle w:val="{style}"/>{extra_ppr}</w:pPr>'
            f'<w:bookmarkStart w:id="{ctx.bm}" w:name="{name}"/>'
            f'<w:r><w:t xml:space="preserve">{esc(text)}</w:t></w:r><w:bookmarkEnd w:id="{ctx.bm}"/></w:p>')


def heading(ctx, level, text):
    pbb = '<w:pageBreakBefore/>' if level == 1 and text != 'MỞ ĐẦU' else ''
    return bookmarked(ctx, f'Heading{level}', text, extra_ppr=pbb)


def note(text, center=False):
    jc = '<w:jc w:val="center"/>' if center else ''
    return f'<w:p><w:pPr><w:pStyle w:val="NoteSmall"/>{jc}</w:pPr>{runs(text)}</w:p>'


def cell(text, w, header=False, sz=None, align=None):
    shd = '<w:shd w:val="clear" w:color="auto" w:fill="D9D9D9"/>' if header else ''
    jc = ''
    if header:
        jc = '<w:jc w:val="center"/>'
    elif align:
        jc = f'<w:jc w:val="{align}"/>'
    paras = ''.join(
        f'<w:p><w:pPr><w:pStyle w:val="TableText"/>{jc}</w:pPr>'
        f'{runs(line, sz=22 if header else sz, bold=header)}</w:p>'
        for line in str(text).split('\n'))
    return f'<w:tc><w:tcPr><w:tcW w:w="{w}" w:type="dxa"/>{shd}</w:tcPr>{paras}</w:tc>'


def table(widths, header, rows, sz=None, align=None):
    assert abs(sum(widths) - TEXT_W) < 15, (sum(widths), header)
    align = align or [None] * len(widths)
    grid = ''.join(f'<w:gridCol w:w="{w}"/>' for w in widths)
    out = ['<w:tbl><w:tblPr><w:tblStyle w:val="TableGrid"/><w:tblW w:w="0" w:type="auto"/>'
           '<w:jc w:val="center"/><w:tblLayout w:type="fixed"/>'
           '<w:tblLook w:val="04A0" w:firstRow="1" w:lastRow="0" w:firstColumn="1" w:lastColumn="0" '
           'w:noHBand="0" w:noVBand="1"/></w:tblPr>', f'<w:tblGrid>{grid}</w:tblGrid>']
    out.append('<w:tr><w:trPr><w:cantSplit/><w:tblHeader/><w:jc w:val="center"/></w:trPr>'
               + ''.join(cell(h, w, header=True) for h, w in zip(header, widths)) + '</w:tr>')
    for r in rows:
        out.append('<w:tr><w:trPr><w:cantSplit/><w:jc w:val="center"/></w:trPr>'
                   + ''.join(cell(c, w, sz=sz, align=a) for c, w, a in zip(r, widths, align)) + '</w:tr>')
    out.append('</w:tbl>')
    return ''.join(out)


def drawing(ctx, rid, cx, cy, name):
    ctx.docpr += 1
    return (f'<w:p><w:pPr><w:keepNext/><w:jc w:val="center"/></w:pPr><w:r><w:rPr><w:noProof/></w:rPr><w:drawing>'
            f'<wp:inline distT="0" distB="0" distL="0" distR="0"><wp:extent cx="{cx}" cy="{cy}"/>'
            f'<wp:effectExtent l="0" t="0" r="0" b="0"/><wp:docPr id="{ctx.docpr}" name="Picture {ctx.docpr}"/>'
            '<wp:cNvGraphicFramePr><a:graphicFrameLocks xmlns:a="http://schemas.openxmlformats.org/drawingml/2006/main" '
            'noChangeAspect="1"/></wp:cNvGraphicFramePr>'
            '<a:graphic xmlns:a="http://schemas.openxmlformats.org/drawingml/2006/main">'
            '<a:graphicData uri="http://schemas.openxmlformats.org/drawingml/2006/picture">'
            '<pic:pic xmlns:pic="http://schemas.openxmlformats.org/drawingml/2006/picture">'
            f'<pic:nvPicPr><pic:cNvPr id="0" name="{name}"/><pic:cNvPicPr/></pic:nvPicPr>'
            f'<pic:blipFill><a:blip r:embed="{rid}"/><a:stretch><a:fillRect/></a:stretch></pic:blipFill>'
            f'<pic:spPr><a:xfrm><a:off x="0" y="0"/><a:ext cx="{cx}" cy="{cy}"/></a:xfrm>'
            '<a:prstGeom prst="rect"><a:avLst/></a:prstGeom></pic:spPr></pic:pic></a:graphicData></a:graphic>'
            '</wp:inline></w:drawing></w:r></w:p>')


TOC_RPR = {
    'TOC': '<w:rPr><w:rFonts w:asciiTheme="minorHAnsi" w:eastAsiaTheme="minorEastAsia" w:hAnsiTheme="minorHAnsi" '
           'w:cstheme="minorBidi"/><w:b w:val="0"/><w:noProof/><w:color w:val="auto"/><w:kern w:val="2"/>'
           '<w:sz w:val="24"/><w:szCs w:val="24"/></w:rPr>',
    'LIST': '<w:rPr><w:rFonts w:asciiTheme="minorHAnsi" w:hAnsiTheme="minorHAnsi" w:cstheme="minorBidi"/>'
            '<w:noProof/><w:sz w:val="24"/><w:lang w:eastAsia="en-US"/></w:rPr>',
}


def toc_entry(style, anchor, text, page, field=None, kind='TOC'):
    wh = '<w:rPr><w:noProof/><w:webHidden/></w:rPr>'
    begin = ''
    if field:
        begin = (f'<w:r><w:fldChar w:fldCharType="begin"/></w:r><w:r><w:instrText xml:space="preserve"> {field} '
                 '</w:instrText></w:r><w:r><w:fldChar w:fldCharType="separate"/></w:r>')
    return (f'<w:p><w:pPr><w:pStyle w:val="{style}"/><w:tabs><w:tab w:val="right" w:leader="dot" w:pos="9061"/>'
            f'</w:tabs>{TOC_RPR[kind]}</w:pPr>{begin}<w:hyperlink w:anchor="{anchor}" w:history="1">'
            f'<w:r><w:rPr><w:rStyle w:val="Hyperlink"/><w:noProof/></w:rPr><w:t xml:space="preserve">{esc(text)}</w:t></w:r>'
            f'<w:r>{wh}<w:tab/></w:r><w:r>{wh}<w:fldChar w:fldCharType="begin"/></w:r>'
            f'<w:r>{wh}<w:instrText xml:space="preserve"> PAGEREF {anchor} \\h </w:instrText></w:r>'
            f'<w:r>{wh}<w:fldChar w:fldCharType="separate"/></w:r><w:r>{wh}<w:t>{page}</w:t></w:r>'
            f'<w:r>{wh}<w:fldChar w:fldCharType="end"/></w:r></w:hyperlink></w:p>')
