import re, sys, os, collections
S = sys.argv[1]
commits = []          # (sha, date, subject, [files])
cur = None
for line in open(f'{S}/added.txt', encoding='utf-8', errors='replace'):
    line = line.rstrip('\n')
    if line.startswith('@@'):
        sha, date, subj = line[2:].split('\t', 2)
        cur = [sha, date, subj, []]; commits.append(cur)
    elif line.strip():
        cur[3].append(line.strip())
by_file = {}
for sha, date, subj, files in commits:
    for f in files:
        by_file.setdefault(f, (sha, date, subj))   # log is newest first; keep overwriting -> oldest add
        by_file[f] = (sha, date, subj)
live_reg = sorted(f for f in os.listdir('t/regression') if f.endswith('.raku'))
live_fam = sorted(f for f in os.listdir('t/siblings/families') if f.endswith('.txt'))
def header(path):
    out = []
    for l in open(path, encoding='utf-8', errors='replace'):
        if l.startswith('#!'): continue
        if l.startswith('#'): out.append(l[1:].strip())
        elif out or l.strip(): break
    return out
rows = []
nohdr = 0; nocommit = 0
for kind, d, names in (('regression', 't/regression', live_reg), ('family', 't/siblings/families', live_fam)):
    for n in names:
        p = f'{d}/{n}'
        h = header(p)
        if not h: nohdr += 1
        c = by_file.get(p)
        if not c: nocommit += 1
        rows.append((kind, p, c, h))
print('live regression', len(live_reg), 'families', len(live_fam), 'no header', nohdr, 'untracked/no commit', nocommit)
per_commit = collections.Counter(c[0] for _,_,c,_ in rows if c)
print('distinct adding commits', len(per_commit), 'max files/commit', max(per_commit.values()))
print('commits adding 1 file', sum(1 for v in per_commit.values() if v==1), '2-3', sum(1 for v in per_commit.values() if 2<=v<=3), '4+', sum(1 for v in per_commit.values() if v>=4))
hl = sorted(len(h) for _,_,_,h in rows)
print('header lines median', hl[len(hl)//2], 'p90', hl[int(len(hl)*.9)], 'max', hl[-1])
# header signals
txt = lambda h: ' '.join(h)
sig = collections.Counter()
for k,p,c,h in rows:
    t = txt(h)
    if re.search(r'[Rr]akudo', t): sig['mentions Rakudo'] += 1
    if re.search(r'#\d+', t): sig['cites an issue #N'] += 1
    if re.search(r'--exe|--target|-O\b|JIT|jit|cnp|AOT|aot', t): sig['mentions a rakupp backend/flag'] += 1
    if re.search(r'crash|segfault|SIGSEGV|hang|leak|use-after-free|UAF|race', t, re.I): sig['crash/hang/leak/race'] += 1
    if re.search(r'slow|quadratic|O\(n|perf|faster|seconds', t, re.I): sig['performance'] += 1
    if sum(1 for l in h if re.match(r'^\s*(·|-|\*|\d+[.)])\s', l)) >= 2: sig['bulleted (several rules)'] += 1
for k,v in sig.most_common(): print(f'  {v:5d}  {k}')
by_year = collections.Counter(c[1][:7] for _,_,c,_ in rows if c)
print('added per month:', ' '.join(f'{k}:{v}' for k,v in sorted(by_year.items())))
import json
json.dump([dict(kind=k, path=p, sha=c[0] if c else None, date=c[1] if c else None, subject=c[2] if c else None, header=h) for k,p,c,h in rows], open(f'{S}/raw.json','w'), ensure_ascii=False)
