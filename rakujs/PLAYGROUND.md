# The Raku.js playground

A self-contained editor-and-console page that runs Raku in the browser. It is
what `rakujs/build.sh` builds into [`playground/`](playground), and what each
release attaches as `rakujs-<tag>.zip`.

For *embedding* runnable code in your own pages, you want the widget instead —
see [README.md](README.md#1-put-runnable-raku-on-a-page). This page is the
whole playground: one editor, one output pane, a menu of example programs.

> **Not the same as [raku.online](https://raku.online/).** That site's
> playground grew its own extras (live re-run while typing, a stdin strip, the
> site shell) and is maintained in the
> [raku.online](https://github.com/ash/raku.online) repository. It runs the
> `rakujs.{js,wasm}` built here. The page in this directory is the reference
> one: six files, no site around it, drops anywhere.

## Run it

```sh
cd rakujs/playground
python3 -m http.server 8000
# open http://localhost:8000/
```

Any static server does, as long as it serves `.wasm` as `application/wasm`
(otherwise Emscripten falls back to a slower non-streaming compile). `file://`
will not work at all: the page runs programs in a Web Worker, which a `file://`
document cannot start.

Edit on the left, press **▶ Run** (or ⌘/Ctrl-Enter); stdout and stderr appear on
the right. State resets each run — a fresh `Interpreter` per call. Output
streams as it is produced, so ANSI redraw programs animate live; try `life`
(Conway's Game of Life). Pressing **Run** while a program is still running
**restarts** it with the current source, so edit-then-Run just works; **■ Stop**
(or Escape) kills a runaway program by terminating the worker.

## Deploy it

Six self-contained, same-directory files (~7 MB, dominated by the `.wasm`):

```
index.html   dom.html   worker.js   rakujs.js   rakujs.wasm   examples.js
```

All links are relative, so any path works — `/playground/`, `/raku/`, the site
root. Build them and copy:

```sh
rakujs/build.sh
cp rakujs/playground/{index.html,dom.html,worker.js,rakujs.js,rakujs.wasm,examples.js} \
   /path/to/your-site/playground/
```

Or take a built copy without installing Emscripten: every
[release](https://github.com/ash/rakupp/releases) attaches `rakujs-<tag>.zip`
with exactly those six files, built by that release's CI (see
[`.github/workflows/release.yml`](../.github/workflows/release.yml)).

```sh
gh release download -R ash/rakupp --pattern 'rakujs-v*.zip'
```

Serving requirements are the two above: `application/wasm`, and `http(s)`.

## Shareable links

The playground opens pre-filled from four kinds of URL — none of them store
anything on the server, so there is no code database to spam:

| URL form | Where the code lives |
|---|---|
| `#code=<data>` | in the URL itself (deflate-compressed, base64url) |
| `?gist=<id>[&file=<name>]` | a GitHub gist, fetched client-side |
| `?gh=<owner>/<repo>/<branch>/<path>` | a file in a GitHub repo (raw) |
| `?url=<encoded-url>` | any https URL whose host allows CORS fetches |

The **🔗 Share** button makes the `#code=` form from the current editor
content, copies it to the clipboard, and shows it in a popover (a
"Hello, world" link is ~80 characters; the fragment never reaches the server at
all). The **📂 Open…** button is the reverse: paste a GitHub file URL, a gist
URL, a raw URL — or a bare gist id / `owner/repo/branch/path` — and it loads the
code and rewrites the address bar to the matching `?gist=`/`?gh=` form, so the
address bar becomes the persistent link. Those GitHub forms are the ones to use
for a demo link that lasts: keep the program in a gist or a repo, and edits
there show up at the same URL. `?gist=` picks the first `.raku`/`.rakumod` file
unless `&file=` names one.

Append `&run=1` (`&run` works too in the hash form) to run the code as soon as
the interpreter loads, and `&docs=1` (or `&docs`) to open the
[Docs tab](#the-docs-tab) on the program:

```
https://raku.online/?gh=ash/rakupp/main/examples/anagrams.raku&run=1
```

GitHub fetches happen in the visitor's browser (both `api.github.com` and
`raw.githubusercontent.com` send CORS headers), so the server stays fully
static. Shared programs are capped at 200 KB. Compression uses the native
`CompressionStream` API — in every evergreen browser since 2023.

## The Docs tab

The output pane has a second tab, **Docs**: every construct of the program in
the editor, linked to its page on [docs.raku.org](https://docs.raku.org) — the
same answer `rakupp --doc-links` gives on the command line
([CLI.md](../docs/guide/CLI.md#linking-a-program-to-its-documentation---doc-links)).
With it open:

- the editor underlines each construct that has a page (dashed where the type
  of a method's invocant is not known without running the program, so the link
  is to the page that lists every type's version; dotted for the program's own
  subs, methods and classes);
- the box at the top names the construct under the cursor and links its page;
  ⌘-click (Ctrl-click) in the editor opens it;
- below, the pages are grouped as on the command line, and each line number
  selects that use in the editor.

Nothing runs and nothing is fetched: the worker answers from
`rakupp_doc_links()`, the parser and highlighter over the source and a copy of
the docs site's index compiled into `rakujs.wasm`. The links follow edits a
quarter-second after typing stops. A request made while a program is running
waits for it to finish, and pressing Run switches back to Output.

## The examples

The dropdown is generated from [`../examples/`](../examples) — the same programs
the CLI ships — by [`gen-examples.raku`](gen-examples.raku), run with the native
`rakupp` binary by `build.sh`. Raku.js generates its own playground data with
the interpreter it ships, and `examples/` stays the single source of truth. All
21 run in the browser and match native `rakupp` output exactly (verified),
except `life`, which seeds a **random** board and so differs run to run.

Three concurrency/IO examples are **omitted** — `parallel`, `sleep-sort`
(threads) and `echo-server` (sockets) need real threads or sockets, which the
single-threaded WASM build doesn't have, so running them would hang the page.
Run those with native `rakupp`. See
[INTERNALS.md](INTERNALS.md#known-limitations-single-threaded-browser-build).

To regenerate after adding an example, re-run `build.sh` (or just `rakupp
gen-examples.raku`). The plain examples fit a Web Worker's stack in Chrome and
in Safari.

The dropdown also carries **language showcases** — whole interpreters (Lisp,
Forth, JS/TS, Perl, Python) from [`../showcase/`](../showcase), each running a
sample program in the browser. A Python program interpreted by a Raku program
interpreted by a C++ interpreter compiled to WebAssembly, in a fraction of a
second: [**Interpreters all the way down**](STACKED-INTERPRETERS.md) explains
how that stack works and why it's fast. Most of them are too deep for a Safari
worker's stack, so in Safari they overflow the worker and run again on the
page's main thread — the status line then ends in "main thread", and the page
does not respond until the run is over
([INTERNALS.md](INTERNALS.md#known-limitations-single-threaded-browser-build)).

## The DOM playground

[`dom.html`](playground/dom.html), beside the console playground, is for
programs that work on a web page: the HTML in one editor, the Raku in
another, and the page they make together on the right. Press **▶ Run** (or
⌘/Ctrl-Enter).

The interpreter cannot touch a page's DOM, and `use js` is refused there by
design, so this page does not run the interpreter. The worker compiles the
program to JavaScript with `rakupp_to_js()` — what `rakupp --target=js
--standalone` writes — and the page loads the HTML with that program in it
into a sandboxed iframe. The program then runs against a real DOM, as it would
in the user's own page:

- The program goes where the HTML says `<script src="raku.js"></script>`, so
  a page whose scripts call its `is export` subs can load it first, as a
  real page would load the compiled file. Without that tag it goes at the end
  of `<body>`, after the elements it looks for.
- **Console** shows what the page logs: `say` and `note`, `console.log` from
  the HTML's own scripts, uncaught errors and their stacks, and a compile
  error — a parse error, or the construct outside the JavaScript core — when
  there is one. **JavaScript** shows the program the Raku compiled to, without
  the runtime below it.
- A program that `use`s a module of its own cannot be compiled here: there is
  no `-I` and no files to find it in.
- The examples go from the simplest up: setting one element's text, an
  event handler, a table built from Raku data, page code calling Raku, and
  `data-*` attributes.
- **💻 Run locally** gives one shell command that builds the same page on
  your machine: it writes the editors into `raku-dom/` (`page.raku` and
  `index.html`, the page loading `raku.js` where this page would put the
  program), runs `rakupp --target=js --standalone page.raku -o raku.js`, and
  opens `index.html`, which works from disk.
- **🔗 Share** puts both editors in the link (`#html=…&raku=…`, each
  deflate-compressed as `#code=` is).

The frame is sandboxed without `allow-same-origin`, so a shared link's code
cannot read the playground's storage; the console comes out by `postMessage`.

## Files

Programs in the playground can read and write files. Nothing in the build asks
for a filesystem — it arrives with Emscripten: the interpreter calls
`fopen`/`stat`, so the toolchain links its default filesystem, and the default
backend is **MEMFS**, a tree that lives in the module instance's memory. So
`spurt`, `slurp`, `open`, `dir`, `mkdir` and `unlink` all behave as they do
natively, on this tree:

| Path | |
|---|---|
| `/` | the working directory — `$*CWD` is `/`, so relative paths land here |
| `/home/web_user` | Emscripten's default home directory — `$*HOME` points at it |
| `/tmp` | empty at start; `$*TMPDIR` points at it |
| `/dev`, `/proc` | Emscripten's usual stubs |

```raku
say '/'.IO.dir;                          # (/dev /home /proc /tmp)
'/tmp/note.txt'.IO.spurt: 'some text';
say '/tmp/note.txt'.IO.slurp;            # some text
```

Two things follow from where that tree lives.

**Nothing leaves the page.** MEMFS is a few JavaScript objects on the worker's
heap. The build declares no `IDBFS`, no `NODERAWFS` and no persistence of any
other kind, so a program cannot see the visitor's disk, and what it writes never
reaches IndexedDB, the network or the server that served the page.

**It lasts exactly as long as the module instance.** The page builds one
instance and reuses it, so a file written by one **Run** is still there for the
next **Run** in the same tab. It is gone whenever the instance is replaced: a
page reload, **Stop**, pressing **Run** during a run, `exit` in the program, a
deep-recursion `RangeError`, or the load-stuck retry. A program the page runs on
its main thread (above) has an instance, and so a tree, of its own. This is
scratch space for a program that wants to write a file and read it back — not
storage.

## How the page is put together

| File | Purpose |
|---|---|
| `index.html` | The editor, the output console, the example menu, the share/open plumbing — one file, no framework. |
| `worker.js` | Runs the interpreter in a Web Worker, so the UI stays responsive: a spinner after 300 ms, output streamed live, and a Stop button that actually stops. |
| `rakujs.js` + `rakujs.wasm` | The engine ([README](README.md), [INTERNALS.md](INTERNALS.md)). |
| `examples.js` | The example programs, generated from `../examples/`. |

Why a worker at all, why rendering is timer-coalesced rather than
`requestAnimationFrame`, and what happens when a program blows the stack:
[INTERNALS.md](INTERNALS.md#how-it-works--design-notes).
