# Both halves of steps.zsh.
#
# Imported by lldb (`command script import steps.py`) it adds
#   steps N OUT
# which single-steps the stopped thread N instructions and writes one line an
# instruction to OUT: inlined function, file:line, real function, pc.
#
# Run by python3 it reads such a file and cuts it at each arrival at the
# breakpoint (the first pc of the trace), so a period is what ran between two
# calls of that function:
#   python3 -I steps.py TRACE                 every period: its size, its functions
#   python3 -I steps.py TRACE K               period K by function, then in order
#   python3 -I steps.py TRACE K FN [FN…]      period K, the lines of those functions
import collections, os, sys


def steps(debugger, command, result, internal_dict):
    n, out = command.split()
    debugger.SetAsync(False)
    proc = debugger.GetSelectedTarget().GetProcess()
    tid = proc.GetSelectedThread().GetThreadID()
    with open(out, 'w') as f:
        for _ in range(int(n)):
            t = proc.GetThreadByID(tid)
            fr = t.GetFrameAtIndex(0)
            le = fr.GetLineEntry()
            fn = (fr.GetFunctionName() or fr.GetSymbol().GetName() or '?').split('(')[0]
            sym = (fr.GetSymbol().GetName() or '?').split('(')[0]
            f.write('%s\t%s:%d\t%s\t%x\n' % (fn, os.path.basename(le.GetFileSpec().GetFilename() or '?'),
                                             le.GetLine(), sym, fr.GetPC()))
            t.StepInstruction(False)


def __lldb_init_module(debugger, internal_dict):
    debugger.HandleCommand('command script add -f steps.steps steps')


def short(s, n=44):
    return s.replace('rakupp::', '').replace('Interpreter::', 'I::').replace('std::__1::', '')[:n]


def main(argv):
    rows = [l.rstrip('\n').split('\t') for l in open(argv[1])]
    stop = rows[0][3]
    cut = [i for i, r in enumerate(rows) if r[3] == stop]
    cut = [x for j, x in enumerate(cut) if j == 0 or x - cut[j - 1] > 1]   # (the breakpoint's own stop repeats the pc)
    periods = list(zip(cut, cut[1:]))
    if len(argv) == 2:
        for k, (a, b) in enumerate(periods):
            c = collections.Counter(short(r[2]) for r in rows[a:b])
            print('%2d %6d  %s' % (k, b - a, '  '.join('%s %d' % fn for fn in c.most_common(8))))
        return
    a, b = periods[int(argv[2])]
    seg = rows[a:b]
    if len(argv) == 3:
        print('%d instructions' % len(seg))
        for fn, n in collections.Counter(short(r[2], 70) for r in seg).most_common(30):
            print('%6d  %s' % (n, fn))
        print('--- in order')
        cur, n = None, 0
        for r in seg + [[None, None, None]]:
            if r[2] != cur:
                if cur: print('%6d  %s' % (n, short(cur, 70)))
                cur, n = r[2], 0
            n += 1
        return
    src = {}

    def text(f, n):
        if f not in src:
            p = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..', '..', 'src', f)
            src[f] = open(p, errors='replace').read().split('\n') if os.path.exists(p) else None
        return src[f][n - 1].strip()[:110] if src[f] and 0 < n <= len(src[f]) else ''

    for want in argv[3:]:
        c, order = collections.Counter(), []
        for r in seg:
            if not r[2].endswith(want): continue
            key = (r[1], '' if r[0] == r[2] else short(r[0].split('::')[-1], 22))
            if key not in c: order.append(key)
            c[key] += 1
        print('=== %s: %d instructions' % (want, sum(c.values())))
        for key in order:
            f, n = key[0].rsplit(':', 1)
            print('%5d  %-6s %-22s %s' % (c[key], n, key[1], text(f, int(n))))


if __name__ == '__main__':
    main(sys.argv)
