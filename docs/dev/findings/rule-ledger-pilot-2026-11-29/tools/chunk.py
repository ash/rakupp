import json, sys, os
S = sys.argv[1]
rows = json.load(open(f'{S}/raw.json'))
rows.sort(key=lambda r: (r['date'] or '9999', r['sha'] or '', r['path']))
N = 10
os.makedirs(f'{S}/chunks', exist_ok=True)
size = -(-len(rows)//N)
for i in range(N):
    part = rows[i*size:(i+1)*size]
    with open(f'{S}/chunks/chunk-{i:02d}.txt', 'w') as o:
        for r in part:
            subj = (r['subject'] or '(untracked)')
            if len(subj) > 500: subj = subj[:500] + ' …'
            o.write(f"##### {r['path']}\ncommit {(r['sha'] or '-')[:8]} {r['date'] or '-'}: {subj}\n")
            if r['kind'] == 'family':
                n = sum(1 for l in open(r['path'], errors='replace') if l.startswith('=== '))
                o.write(f"(sibling family, {n} probes)\n")
            o.write('\n'.join(r['header']) + '\n\n')
    print(i, len(part), os.path.getsize(f'{S}/chunks/chunk-{i:02d}.txt'))
