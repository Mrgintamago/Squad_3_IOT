"""Build reports/BCDK_A03.docx from BCDK_A02.docx (same styles, sections, front matter)."""
import copy, json, os, re, shutil, sys, zipfile
from lxml import etree
from PIL import Image

sys.path.insert(0, os.path.dirname(__file__))
import xmlkit as X
import content as C

HERE = os.path.dirname(os.path.abspath(__file__))
ORIG = os.path.join(HERE, 'orig')
FIGS = os.path.join(HERE, 'figs')
W = '{http://schemas.openxmlformats.org/wordprocessingml/2006/main}'
NS_DECL = ('xmlns:w="http://schemas.openxmlformats.org/wordprocessingml/2006/main" '
           'xmlns:r="http://schemas.openxmlformats.org/officeDocument/2006/relationships" '
           'xmlns:wp="http://schemas.openxmlformats.org/drawingml/2006/wordprocessingDrawing" '
           'xmlns:w14="http://schemas.microsoft.com/office/word/2010/wordml"')


def frag(xml):
    root = etree.fromstring(f'<w:body {NS_DECL}>{xml}</w:body>')
    return list(root)


def bookmark_name(el):
    b = el.find(f'.//{W}bookmarkStart')
    return b.get(W + 'name')


def text_of(el):
    return ''.join(el.itertext())


REF_NUM = {k: i + 1 for i, (k, _) in enumerate(C.REFS_EN + C.REFS_WEB)}
assert len(REF_NUM) == len(C.REFS_EN) + len(C.REFS_WEB), 'duplicate reference key'
CITE = re.compile(r'\[(@\w+(?:,\s*@\w+)*)\]')


def resolve(obj, used):
    """Replace [@a, @b] citations with reference numbers, recursively."""
    if isinstance(obj, str):
        def sub(m):
            keys = [k.strip()[1:] for k in m.group(1).split(',')]
            for k in keys:
                if k not in REF_NUM:
                    raise KeyError(f'unknown citation key {k}')
                used.add(k)
            return '[' + ', '.join(str(n) for n in sorted(REF_NUM[k] for k in keys)) + ']'
        out = CITE.sub(sub, obj)
        assert '[@' not in out, out
        return out
    if isinstance(obj, (list, tuple)):
        return type(obj)(resolve(x, used) for x in obj)
    return obj


def build(out_path, pages=None):
    pages = pages or {}
    used = set()
    parts = {name: resolve(getattr(C, name), used) for name in ('MODAU', 'CH1', 'CH2', 'CH3', 'END')}
    unused = set(REF_NUM) - used
    if unused:
        raise ValueError(f'references never cited: {sorted(unused)}')
    tree = etree.parse(os.path.join(ORIG, 'word', 'document.xml'))
    body = tree.getroot()[0]
    els = list(body)
    final_sect = els[-1]
    ctx = X.Ctx()
    media = []  # (rid, src file, target name)

    def P(anchor):
        return pages.get(anchor, '0')

    # ---------- body content ----------
    def render(items):
        xml = []
        ch = 0
        cnt = {'Bang': 0, 'SoDo': 0, 'Hinh': 0}
        for it in items:
            k = it[0]
            if k == 'CH':
                ch = it[1]
                cnt = {'Bang': 0, 'SoDo': 0, 'Hinh': 0}
            elif k == 'H1':
                xml.append(X.heading(ctx, 1, it[1]))
            elif k == 'H2':
                xml.append(X.heading(ctx, 2, it[1]))
            elif k == 'H3':
                xml.append(X.heading(ctx, 3, it[1]))
            elif k == 'P':
                xml.append(X.p(it[1]))
            elif k == 'LI':
                xml.append(X.li(it[1]))
            elif k == 'PB':
                xml.append(X.pagebreak())
            elif k == 'TBL':
                _, cap, widths, header, rows, note = it[:6]
                sz = it[6] if len(it) > 6 else None
                align = it[7] if len(it) > 7 else None
                cnt['Bang'] += 1
                xml.append(X.bookmarked(ctx, 'BangCaption', f'Bảng {ch}.{cnt["Bang"]}: {cap}'))
                xml.append(X.table(widths, header, rows, sz=sz, align=align))
                xml.append(X.note(note))
            elif k == 'FIG':
                _, kind, fname, wcm, cap, note = it
                cnt[kind] += 1
                im = Image.open(os.path.join(FIGS, fname))
                cx = int(wcm * X.EMU_CM)
                cy = int(cx * im.size[1] / im.size[0])
                rid = f'rIdA03{len(media) + 1}'
                media.append((rid, fname, f'a03_{fname}'))
                xml.append(X.drawing(ctx, rid, cx, cy, fname))
                label = 'Sơ đồ' if kind == 'SoDo' else 'Hình'
                style = 'SoDoCaption' if kind == 'SoDo' else 'HinhCaption'
                xml.append(X.bookmarked(ctx, style, f'{label} {ch}.{cnt[kind]}: {cap}',
                                        extra_ppr='<w:spacing w:after="0"/>'))
                xml.append(X.note(note, center=True))
            else:
                raise ValueError(k)
        return ''.join(xml)

    # Body headings must be registered in document order, with the reused ones in between.
    front_toc = [(1, bookmark_name(els[i]), text_of(els[i]).strip()) for i in (44, 53, 60, 202, 205)]
    ctx.entries = []
    body_modau = render(parts['MODAU'])
    ent_modau = list(ctx.entries)
    ctx.entries = []
    body_rest = []
    for part in (parts['CH1'], parts['CH2'], parts['CH3']):
        body_rest.append(render(part))
    body_end = render(parts['END'])
    ent_rest = list(ctx.entries)

    # references
    old_refs = {}
    for e in els[913:972]:
        m = re.match(r'\[(\d+)\]', text_of(e))
        if m:
            old_refs[int(m.group(1))] = e

    def ref_el(n, spec):
        if isinstance(spec, int):
            e = copy.deepcopy(old_refs[spec])
            t = e.find(f'.//{W}t')
            t.text = f'[{n}]'
            return e
        return frag('<w:p><w:pPr><w:ind w:left="567" w:hanging="567"/><w:jc w:val="left"/></w:pPr>'
                    f'<w:r><w:rPr><w:sz w:val="24"/></w:rPr><w:t>[{n}]</w:t></w:r><w:r><w:rPr><w:sz w:val="24"/></w:rPr>'
                    f'<w:tab/><w:t xml:space="preserve">{X.esc(spec)}</w:t></w:r></w:p>')[0]

    refs = [els[912], els[913]]
    n = 0
    for _, spec in C.REFS_EN:
        n += 1
        refs.append(ref_el(n, spec))
    refs.append(els[957])
    for _, spec in C.REFS_WEB:
        n += 1
        refs.append(ref_el(n, spec))

    # ---------- TOC / lists ----------
    toc_list = front_toc[:]
    toc_list += [(int(s[-1]), a, t) for s, a, t in ent_modau]
    toc_list += [(1, bookmark_name(els[344]), text_of(els[344]).strip())]
    toc_list += [(int(s[-1]), a, t) for s, a, t in ent_rest if s.startswith('Heading')]
    toc_list += [(1, bookmark_name(els[912]), 'DANH MỤC TÀI LIỆU THAM KHẢO')]
    caps = [(s, a, t) for s, a, t in ent_rest if not s.startswith('Heading')]
    bang = [(bookmark_name(els[345]), text_of(els[345]).strip())] + [(a, t) for s, a, t in caps if s == 'BangCaption']
    sodo = [(a, t) for s, a, t in caps if s == 'SoDoCaption']
    hinh = [(a, t) for s, a, t in caps if s == 'HinhCaption']

    toc_xml = ''.join(X.toc_entry(f'TOC{lvl}', a, t, P(a), field='TOC \\o "1-3" \\h \\z \\u' if i == 0 else None)
                      for i, (lvl, a, t) in enumerate(toc_list))

    def lst(items, style):
        return ''.join(X.toc_entry('TOC9', a, t, P(a), field=f'TOC \\h \\z \\t "{style},9"' if i == 0 else None,
                                   kind='LIST') for i, (a, t) in enumerate(items))

    abbr = X.table([1701, 3685, 3685], ['Viết tắt', 'Tiếng Anh', 'Ý nghĩa'], [list(r) for r in C.ABBR])
    # keep the borderless look of the original abbreviation table
    abbr = abbr.replace('<w:tblStyle w:val="TableGrid"/>', '')

    new = els[0:62]
    new += frag(toc_xml)
    new += [els[200], els[201], els[202]]
    new += frag(abbr)
    new += [els[204], els[205], els[206]]
    new += frag(lst(bang, 'BangCaption')) + [els[284]]
    new += frag(lst(sodo, 'SoDoCaption')) + [els[291]]
    new += frag(lst(hinh, 'HinhCaption')) + [els[309]]
    new += [els[310]]
    new += frag(body_modau)
    new += els[343:348]
    new += frag(body_rest[0] + body_rest[1] + body_rest[2] + body_end)
    ppr = els[912].find(W + 'pPr')
    etree.SubElement(ppr, W + 'pageBreakBefore')
    new += refs
    new += [final_sect]

    for e in list(body):
        body.remove(e)
    for e in new:
        body.append(e)

    # ---------- package ----------
    work = os.path.join(HERE, 'build_tmp')
    shutil.rmtree(work, ignore_errors=True)
    shutil.copytree(ORIG, work)
    xml = etree.tostring(tree, xml_declaration=True, encoding='UTF-8', standalone=True)
    open(os.path.join(work, 'word', 'document.xml'), 'wb').write(xml)
    rels_p = os.path.join(work, 'word', '_rels', 'document.xml.rels')
    rels = etree.parse(rels_p)
    used = set(re.findall(rb'r:(?:embed|id)="([^"]+)"', xml))
    for r in list(rels.getroot()):
        if r.get('Type').endswith('/image') and r.get('Id').encode() not in used:
            target = os.path.join(work, 'word', r.get('Target'))
            if os.path.exists(target):
                os.remove(target)
            rels.getroot().remove(r)
    for rid, src, name in media:
        shutil.copy(os.path.join(FIGS, src), os.path.join(work, 'word', 'media', name))
        el = etree.SubElement(rels.getroot(), '{http://schemas.openxmlformats.org/package/2006/relationships}Relationship')
        el.set('Id', rid)
        el.set('Type', 'http://schemas.openxmlformats.org/officeDocument/2006/relationships/image')
        el.set('Target', f'media/{name}')
    rels.write(rels_p, xml_declaration=True, encoding='UTF-8', standalone=True)

    if os.path.exists(out_path):
        os.remove(out_path)
    with zipfile.ZipFile(out_path, 'w', zipfile.ZIP_DEFLATED) as z:
        ct = os.path.join(work, '[Content_Types].xml')
        z.write(ct, '[Content_Types].xml')
        for root, _, files in os.walk(work):
            for f in files:
                full = os.path.join(root, f)
                arc = os.path.relpath(full, work).replace(os.sep, '/')
                if arc != '[Content_Types].xml':
                    z.write(full, arc)
    # entries for page lookup
    meta = {'toc': toc_list, 'bang': bang, 'sodo': sodo, 'hinh': hinh}
    json.dump(meta, open(os.path.join(HERE, 'entries.json'), 'w', encoding='utf8'), ensure_ascii=False)
    return meta


if __name__ == '__main__':
    pages = json.load(open(sys.argv[2], encoding='utf8')) if len(sys.argv) > 2 else None
    build(sys.argv[1], pages)
    print('ok')
