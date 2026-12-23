// smoke.cjs — run a handful of programs through a Raku.js build and check the
// output, from Node. The point is the class of bug a native test cannot see:
// the WASM build is single-threaded, so anything the engine does with a thread
// behind the scenes fails there and nowhere else. One such path (the grammar
// memo reaper) aborted every non-trivial parse in the browser while every
// native gate stayed green — the showcase interpreters in the playground all
// died on `Aborted()`. This runs the same interpreters the playground ships.
//
//   node --stack-size=6000 rakujs/smoke.cjs <dir-with-rakujs.js>
//
// The build must include `node` in -sENVIRONMENT:
//   RAKUJS_ENV=node,web,worker RAKUJS_OUT=/tmp/rakujs-node rakujs/build.sh
//
// It also checks rakupp_transpile_js, the transpiler this build exports: the programs
// it writes are run by this same Node.
//
// Exits 0 when every case matches, 1 (with a diff) on the first failure.
const path = require('path');
const fs   = require('fs');

const dir = process.argv[2] || path.join(__dirname, 'playground');
const RakuJS = require(path.join(dir, 'rakujs.js'));
const SHOWCASE = path.join(__dirname, '..', 'showcase');

// A showcase interpreter, wired the way gen-examples.raku wires it for the
// playground: no CLI dispatcher, the program to interpret arrives on stdin.
function showcase(relpath, entry) {
    const src = fs.readFileSync(path.join(SHOWCASE, relpath), 'utf8')
                  .replace('sub MAIN', 'sub MAIN-cli');
    return src + '\n' + entry + '\n';
}

const CASES = [
    { name: 'say',   src: 'say "hello";', want: 'hello\n' },
    { name: 'grammar', want: 'ok\n',
      src: 'grammar G { token TOP { <w>+ % "," }; token w { \\w+ } }\n' +
           'say G.parse(("ab" xx 400).join(",")) ?? "ok" !! "no parse";' },
    { name: 'lisp',  src: showcase('lisp/lisp.raku', 'run-source($*IN.slurp, global-env());'),
      stdin: '(display (map (lambda (x) (* x x)) (list 1 2 3)))', want: '(1 4 9)' },
    { name: 'js',    src: showcase('js/js.raku', 'run-program($*IN.slurp);'),
      stdin: 'const a = [{ n: 21 }];\nconsole.log(a[0].n * 2);', want: '42\n' },
    { name: 'perl',  src: showcase('perl/perl.raku', 'run-perl($*IN.slurp);'),
      stdin: 'my @n = (3, 1, 2);\nprint join(",", sort { $a <=> $b } @n), "\\n";', want: '1,2,3\n' },
    { name: 'python', src: showcase('python/python.raku', 'run-python($*IN.slurp);'),
      stdin: 'xs = [3, 1, 2]\nxs.sort()\nprint(xs)', want: '[1, 2, 3]\n' },
];

// One module instance, several programs in a row, as the playground and the
// spreadsheet add-ins run them. A single-threaded build runs a `start` block
// inline, and the block left its dynamic frame on the thread's registers, so
// the NEXT program's `$*` lookup read through a pointer into the freed
// interpreter: memory access out of bounds, and every later run failed.
const SEQUENCE = [
    { name: 'sequence: a start block',            src: 'my $*LEAK = "stale"; await start { 1 }; say "a"', want: 'a\n' },
    { name: 'sequence: the next program\'s $*CWD', src: 'say $*LEAK // "clean"; say "x".IO.e', want: 'clean\nFalse\n' },
];

// rakupp_transpile_js: --target=js from inside the build. Nothing of the program runs
// in the engine, so each program it writes is run here, by this Node, and its
// output checked; a refusal is checked by what rakupp_transpile_js_error says. `mods`
// are written into the build's file system first, where `libs` then finds them.
const TO_JS = [
    { name: 'to_js: a program', src: 'my @n = 3, 1, 2; say @n.sort.join(",");', want: '1,2,3\n' },
    { name: 'to_js: a module from the build\'s file system',
      mods: { '/smoke-lib/Shape.rakumod': 'unit module Shape;\nsub area($w, $h) is export { $w * $h }\n' },
      libs: '/smoke-lib', src: 'use Shape;\nsay area(6, 7);', want: '42\n' },
    { name: 'to_js: the source map is named and written', src: 'say "mapped";', want: 'mapped\n', map: 'out.js.map' },
    { name: 'to_js: an undeclared variable is refused', src: 'my $total = 1;\nsay $totl;', refused: /Variable '\$totl' is not declared/ },
    { name: 'to_js: a parse error is reported', src: 'say "unclosed;', refused: /Parse error at line 1/ },
];

function toJs(m, c) {
    for (const [file, text] of Object.entries(c.mods || {})) {
        const dir = path.dirname(file);
        try { m.FS.mkdir(dir) } catch (e) { /* there already */ }
        m.FS.writeFile(file, text);
    }
    const p = m.stringToNewUTF8(c.src);
    const js = m.UTF8ToString(m.ccall('rakupp_transpile_js', 'number', ['number', 'string', 'string', 'string'],
                                      [p, '/smoke/prog.raku', c.libs || '', c.map || '']));
    m._free(p);
    return { js, error: m.ccall('rakupp_transpile_js_error', 'string', [], []),
             map: m.UTF8ToString(m.ccall('rakupp_transpile_js_map', 'number', [], [])) };
}

(async () => {
    let fails = 0;
    {
        const os = require('os'), { spawnSync } = require('child_process');
        const m = await RakuJS({ print: () => {}, printErr: () => {} });
        const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'rakujs-smoke-'));
        for (const c of TO_JS) {
            let got, why = '';
            try { got = toJs(m, c) } catch (e) { got = { js: '', error: String(e), map: '' } }
            let ok;
            if (c.refused) {
                ok = got.js === '' && c.refused.test(got.error);
                if (!ok) why = `js ${got.js.length} chars, error ${JSON.stringify(got.error.slice(0, 300))}`;
            } else {
                const file = path.join(tmp, 'prog.cjs');
                fs.writeFileSync(file, got.js);
                const run = got.js ? spawnSync(process.execPath, [file], { encoding: 'utf8' }) : { stdout: '', stderr: '', status: -1 };
                ok = got.js !== '' && got.error === '' && run.status === 0 && run.stdout === c.want;
                if (ok && c.map) {
                    let sources; try { sources = JSON.parse(got.map).sources } catch (e) { /* not JSON */ }
                    ok = got.js.trimEnd().endsWith('//# sourceMappingURL=' + c.map) && Array.isArray(sources);
                    if (!ok) why = `map ${JSON.stringify(got.map.slice(0, 120))}, last line ${JSON.stringify(got.js.trimEnd().slice(-60))}`;
                }
                if (!ok && !why) why = `error ${JSON.stringify(got.error.slice(0, 300))}, exit ${run.status}, out ${JSON.stringify((run.stdout || '').slice(0, 200))}, err ${JSON.stringify((run.stderr || '').slice(0, 300))}`;
            }
            console.log(`${ok ? 'ok' : 'not ok'} - ${c.name}`);
            if (!ok) { fails++; console.log(`#   ${why}`) }
        }
        fs.rmSync(tmp, { recursive: true, force: true });
    }
    {
        let out = '', err = '';
        const m = await RakuJS({ print: t => { out += t + '\n' }, printErr: t => { err += t + '\n' } });
        for (const c of SEQUENCE) {
            out = ''; err = '';
            let rc = -1;
            try {
                rc = m.ccall('rakupp_run', 'number', ['string', 'string'], [c.src, '']);
            } catch (e) {
                err += String(e) + '\n';
            }
            const ok = rc === 0 && out === c.want;
            console.log(`${ok ? 'ok' : 'not ok'} - ${c.name}`);
            if (!ok) {
                fails++;
                console.log(`#   exit ${rc}`);
                console.log(`#   want: ${JSON.stringify(c.want)}`);
                console.log(`#   got:  ${JSON.stringify(out.slice(0, 200))}`);
                if (err) console.log(`#   err:  ${JSON.stringify(err.slice(0, 300))}`);
            }
        }
    }
    for (const c of CASES) {
        let out = '', err = '';
        const m = await RakuJS({ print: t => { out += t + '\n' }, printErr: t => { err += t + '\n' } });
        let rc = -1;
        try {
            rc = m.ccall('rakupp_run', 'number', ['string', 'string'], [c.src, c.stdin || '']);
        } catch (e) {
            err += String(e) + '\n';
        }
        const ok = rc === 0 && out.startsWith(c.want);
        console.log(`${ok ? 'ok' : 'not ok'} - ${c.name}`);
        if (!ok) {
            fails++;
            console.log(`#   exit ${rc}`);
            console.log(`#   want: ${JSON.stringify(c.want)}`);
            console.log(`#   got:  ${JSON.stringify(out.slice(0, 200))}`);
            if (err) console.log(`#   err:  ${JSON.stringify(err.slice(0, 300))}`);
        }
    }
    const total = TO_JS.length + SEQUENCE.length + CASES.length;
    console.log(`1..${total}`);
    if (fails) { console.log(`# ${fails} of ${total} failed`); process.exit(1) }
    console.log('# all wasm smoke cases passed');
})();
