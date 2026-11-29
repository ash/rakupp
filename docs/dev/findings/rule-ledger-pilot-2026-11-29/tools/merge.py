"""Merge the per-chunk rule records, attach commit + Rakudo verdict, cluster duplicates.

usage: merge.py PILOT_DIR [OUT_DIR]
"""
import json, sys, os, re, glob, collections

S = sys.argv[1]
OUT = sys.argv[2] if len(sys.argv) > 2 else None

AREAS = {'syntax', 'operators', 'signatures-dispatch', 'types-coercion', 'containers-assignment',
         'lists-laziness', 'hashes-sets', 'strings-unicode', 'numerics', 'regex-grammar', 'oo-roles-mop',
         'exceptions-control', 'concurrency', 'io-process', 'modules', 'scoping-phasers', 'stringification',
         'compile-time-errors', 'datetime', 'native-ffi', 'rakuast', 'other'}
SCOPES = {'language', 'engine', 'divergence'}

raw = {r['path']: r for r in json.load(open(f'{S}/raw.json'))}
verdict = {}
for vf in (f'{S}/rakudo-out/verdicts.tsv', f'{S}/rakudo-serial/verdicts.tsv'):   # the serial rerun wins
    if os.path.exists(vf):
        for l in open(vf):
            b, v, rc, el = l.rstrip('\n').split('\t')
            verdict[f't/regression/{b}.raku'] = v

recs, bad = [], 0
for f in sorted(glob.glob(f'{S}/rules/rules-*.jsonl*')):
    for ln, l in enumerate(open(f, encoding='utf-8'), 1):
        l = l.strip()
        if not l:
            continue
        try:
            r = json.loads(l)
        except Exception:
            bad += 1
            continue
        if r.get('src') not in raw or not r.get('rule'):
            bad += 1
            continue
        if r.get('scope') not in SCOPES:
            r['scope'] = 'language'
        if r.get('area') not in AREAS:
            r['area'] = 'other'
        r['refs'] = r.get('refs') or []
        r['example'] = r.get('example') or ''
        r['sure'] = bool(r.get('sure', True))
        recs.append(r)

covered = {r['src'] for r in recs}
missing = sorted(set(raw) - covered)

# ---- duplicate clustering: exact after normalisation, then token Jaccard within an area
STOP = set('a an the of to in on is are and or as it its that this with for by be from at into not no does do '
           'when where which what one own any each every than then so also still same other both'.split())
def toks(s):
    s = s.lower()
    s = re.sub(r'[`"“”‘’]', ' ', s)
    return frozenset(t for t in re.findall(r"[a-z0-9_:.^$@%&*+<>=!~|/\\-]+", s) if t not in STOP and len(t) > 1)

parent = list(range(len(recs)))
def find(i):
    while parent[i] != i:
        parent[i] = parent[parent[i]]
        i = parent[i]
    return i
def union(a, b):
    a, b = find(a), find(b)
    if a != b:
        parent[max(a, b)] = min(a, b)

T = [toks(r['rule']) for r in recs]
exact = collections.defaultdict(list)
for i, t in enumerate(T):
    exact[t].append(i)
n_exact = 0
for t, ids in exact.items():
    for j in ids[1:]:
        union(ids[0], j); n_exact += 1

THRESH = float(os.environ.get('JACCARD', '2'))   # off by default: word overlap pairs siblings, not duplicates
inv = collections.defaultdict(list)
for i, t in enumerate(T):
    for w in t:
        inv[w].append(i)
near_pairs = []
for i, t in enumerate(T):
    if len(t) < 4:
        continue
    cand = collections.Counter()
    for w in t:
        if len(inv[w]) > 400:      # too common to discriminate
            continue
        for j in inv[w]:
            if j > i:
                cand[j] += 1
    for j, _ in cand.items():
        u = T[j]
        if recs[i]['scope'] != recs[j]['scope']:
            continue
        jac = len(t & u) / len(t | u)
        if jac >= THRESH and find(i) != find(j):
            near_pairs.append((jac, i, j))
            union(i, j)

clusters = collections.defaultdict(list)
for i in range(len(recs)):
    clusters[find(i)].append(i)

# ---- report
def count(pred):
    return sum(1 for r in recs if pred(r))
print(f'records {len(recs)}  unparsable/unknown-src {bad}  sources covered {len(covered)}/{len(raw)}  missing {len(missing)}')
for s in ('language', 'engine', 'divergence'):
    print(f'  scope {s:10s} {count(lambda r: r["scope"] == s):5d}')
print(f'  unsure records {count(lambda r: not r["sure"])}   with example {count(lambda r: r["example"])}   with refs {count(lambda r: r["refs"])}')
per_src = collections.Counter(r['src'] for r in recs)
h = collections.Counter(min(v, 6) for v in per_src.values())
print('  records per source:', ' '.join(f'{k}{"+" if k == 6 else ""}:{h[k]}' for k in sorted(h)))
print(f'exact duplicates merged {n_exact}; near-duplicate merges {len(near_pairs)} at Jaccard >= {THRESH}')
print(f'distinct clusters {len(clusters)}')
lang_clusters = [c for c in clusters.values() if recs[c[0]]['scope'] == 'language']
print(f'  language {len(lang_clusters)}  engine {sum(1 for c in clusters.values() if recs[c[0]]["scope"] == "engine")}'
      f'  divergence {sum(1 for c in clusters.values() if recs[c[0]]["scope"] == "divergence")}')
area = collections.Counter(recs[c[0]]['area'] for c in lang_clusters)
print('language rules by area:')
for a, v in area.most_common():
    print(f'  {v:5d}  {a}')

# Rakudo agreement, per source file and per language rule
if verdict:
    vc = collections.Counter(verdict.values())
    print('rakudo verdict per regression file:', dict(vc))
    src_scope = collections.defaultdict(set)
    for r in recs:
        src_scope[r['src']].add(r['scope'])
    by = collections.Counter()
    for src, v in verdict.items():
        sc = src_scope.get(src, set())
        k = 'language-only' if sc == {'language'} else 'has-engine' if 'engine' in sc else 'has-divergence' if 'divergence' in sc else 'none'
        by[(k, v)] += 1
    for k in sorted(by):
        print(f'  {k[0]:15s} {k[1]:8s} {by[k]}')
    lang = [r for r in recs if r['scope'] == 'language']
    g = sum(1 for r in lang if verdict.get(r['src']) == 'green')
    fam = sum(1 for r in lang if r['src'].startswith('t/siblings'))
    print(f'language records: {len(lang)}; probe green on Rakudo {g}; from sibling families (Rakudo answers committed) {fam}; '
          f'probe not green {len(lang) - g - fam}')

if near_pairs:
    import random
    random.seed(7)
    print('--- sample of near-duplicate merges (for precision check)')
    for jac, i, j in random.sample(near_pairs, min(14, len(near_pairs))):
        print(f'  [{jac:.2f}] {recs[i]["rule"][:150]}\n         {recs[j]["rule"][:150]}')

if OUT:
    os.makedirs(OUT, exist_ok=True)
    order = sorted(clusters.values(), key=lambda c: (recs[c[0]]['scope'], recs[c[0]]['area'], recs[c[0]]['rule'].lower()))
    with open(f'{OUT}/rules.jsonl', 'w', encoding='utf-8') as o:
        for k, c in enumerate(order, 1):
            head = recs[c[0]]
            srcs = sorted({recs[i]['src'] for i in c})
            vs = {verdict.get(s) for s in srcs if s.startswith('t/regression')}
            fam = any(s.startswith('t/siblings') for s in srcs)
            rk = 'agrees' if 'green' in vs or (fam and not vs) else 'timeout' if vs == {'timeout'} else 'differs' if vs else 'unchecked'
            if head['scope'] != 'language' and rk != 'agrees':
                rk = 'n/a' if head['scope'] == 'engine' else rk
            refs = sorted({x for i in c for x in recs[i]['refs']})
            ex = next((recs[i]['example'] for i in c if recs[i]['example']), '')
            commits = sorted({(raw[s]['sha'] or '')[:8] for s in srcs if raw[s]['sha']})
            o.write(json.dumps(dict(id=f'R{k:04d}', scope=head['scope'], area=head['area'], rule=head['rule'],
                                    example=ex, probes=srcs, rakudo=rk, commits=commits, refs=refs,
                                    sure=all(recs[i]['sure'] for i in c)), ensure_ascii=False) + '\n')
    print('wrote', f'{OUT}/rules.jsonl', len(order))
if missing:
    print('missing sources (first 15):', missing[:15])

# ---- the site's data: language rules and divergences, one line each, for
# raku.online's sites/spec/cases.raku (which reads TSV: rakupp has no built-in
# JSON reader). An id is the test's name and the rule's number in its header.
if OUT:
    cause = {}
    cf = f'{OUT}/rakudo-2026.11-verdicts.tsv'
    if os.path.exists(cf):
        for l in list(open(cf))[1:]:
            p = l.rstrip('\n').split('\t')
            cause[f't/regression/{p[0]}.raku'] = p[3]
    def clean(s):
        return re.sub(r'\s+', ' ', s).strip()
    # What Raku++ itself says: the same run of every regression file under the
    # engine (rakupp-out/, with the build's version beside it), and for a
    # sibling family the probes t/siblings/known.txt does not list as diverging.
    own = {}
    for of in (f'{S}/rakupp-out/verdicts.tsv', f'{S}/rakupp-serial/verdicts.tsv'):   # the serial rerun wins
        if os.path.exists(of):
            for l in open(of):
                b, v, rc, el = l.rstrip('\n').split('\t')
                own[f't/regression/{b}.raku'] = v
    known = collections.Counter()
    for l in open('t/siblings/known.txt'):
        l = l.strip()
        if l and not l.startswith('#'):
            known[l.split('/')[0]] += 1
    rows = []
    for c in clusters.values():
        head = recs[c[0]]
        if head['scope'] == 'engine':
            continue
        src = head['src']
        if not raw[src]['sha']:
            continue                      # an untracked file: nothing to link to
        fam = src.startswith('t/siblings')
        name = os.path.basename(src).rsplit('.', 1)[0]
        v = 'family' if fam else {'green': 'pass', 'red': 'fail', 'timeout': 'timeout'}.get(verdict.get(src), 'unrun')
        w = 'family' if fam else {'green': 'pass', 'red': 'fail', 'timeout': 'timeout'}.get(own.get(src), 'unrun')
        # t/run.raku skips a test whose `#?requires` module does not load; so does this.
        if w == 'fail' and any(l.startswith('#?requires ') for l in open(src, errors='replace')):
            w = 'skip'
        nprobes = sum(1 for l in open(src, errors='replace') if l.startswith('=== ')) if fam else 0
        agree = nprobes - known[name] if fam else 0
        also = sorted({os.path.basename(recs[i]['src']).rsplit('.', 1)[0] for i in c} - {name})
        refs = sorted({x for i in c for x in recs[i]['refs']})
        ex = next((recs[i]['example'] for i in c if recs[i]['example']), '')
        rows.append([f"{name}.{head['n']}", head['area'], head['scope'], w, v, cause.get(src, ''),
                     '1' if all(recs[i]['sure'] for i in c) else '0', raw[src]['date'], src, str(nprobes), str(agree),
                     raw[src]['sha'][:8], ' '.join(refs), ' '.join(also), clean(head['rule']), clean(ex)])
    ids = collections.Counter(r[0] for r in rows)
    assert max(ids.values()) == 1, [k for k, v in ids.items() if v > 1][:5]
    rows.sort(key=lambda r: (r[1], r[8], int(r[0].rsplit('.', 1)[1])))
    with open(f'{OUT}/cases.tsv', 'w', encoding='utf-8') as o:
        o.write('id\tarea\tscope\trakupp\trakudo\tcause\tsure\tdate\tprobe\tnprobes\tagree\tcommit\trefs\talso\trule\texample\n')
        for r in rows:
            assert all('\t' not in x for x in r)
            o.write('\t'.join(r) + '\n')
    print('wrote', f'{OUT}/cases.tsv', len(rows), dict(collections.Counter(r[2] for r in rows)), dict(collections.Counter((r[3], r[4]) for r in rows)))
