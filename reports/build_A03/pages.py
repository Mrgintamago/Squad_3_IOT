"""Find the page of every heading/caption in the rendered PDF -> pages.json."""
import json, re, subprocess, sys

pdf, entries_p, out = sys.argv[1:4]
meta = json.load(open(entries_p, encoding='utf8'))
n = int(re.search(r'Pages:\s+(\d+)', subprocess.run(['pdfinfo', pdf], capture_output=True, text=True).stdout).group(1))
pages = []
for i in range(1, n + 1):
    t = subprocess.run(['pdftotext', '-f', str(i), '-l', str(i), '-layout', pdf, '-'], capture_output=True, text=True).stdout
    pages.append([re.sub(r'\s+', ' ', ln).strip() for ln in t.splitlines()])


def norm(s):
    return re.sub(r'\s+', ' ', s).strip()


def find(text, start, exact=False):
    key = norm(text)[:45]
    for pi in range(start, n):
        for ln in pages[pi]:
            if '....' in ln or '…….' in ln:
                continue
            if (ln == norm(text)) if exact else ln.startswith(key):
                return pi
    return None


def roman(k):
    vals = [(10, 'x'), (9, 'ix'), (5, 'v'), (4, 'iv'), (1, 'i')]
    s = ''
    for v, r in vals:
        while k >= v:
            s += r
            k -= v
    return s


res = {}
lc = find('LỜI CẢM ƠN', 0, exact=True)
md = find('MỞ ĐẦU', lc + 1, exact=True)
missing = []


def label(pi):
    return roman(pi - lc + 1) if pi < md else str(pi - md + 1)


cur = lc
for idx, (lvl, a, t) in enumerate(meta['toc']):
    s = cur if idx < 5 else max(cur, md)
    pi = find(t, s, exact=(lvl == 1))
    if pi is None:
        missing.append(t)
        continue
    res[a] = label(pi)
    cur = pi
for key in ('bang', 'sodo', 'hinh'):
    cur = md
    for a, t in meta[key]:
        pi = find(t, cur)
        if pi is None:
            missing.append(t)
            continue
        res[a] = label(pi)
        cur = pi
json.dump(res, open(out, 'w', encoding='utf8'), ensure_ascii=False, indent=0)
print('pages', n, 'lc', lc + 1, 'md', md + 1, 'found', len(res), 'missing', missing)
