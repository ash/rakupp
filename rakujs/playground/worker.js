// worker.js — runs the Raku.js WebAssembly interpreter off the main thread.
//
// Why a worker: rakupp_run() is a *synchronous* call that runs a whole program
// to completion. On the main thread that freezes the UI — no spinner animates and
// output only appears at the end. In a dedicated worker the main thread stays
// free, so the page can animate a spinner, stream output live (e.g. Game of Life
// frame-by-frame), and terminate a runaway program by killing the worker.

/* global RakuJS */
// The cache-busting tag (e.g. '?v=1a2b3c4d') is inherited from our own URL:
// index.html loads us as worker.js?v=…, and we pass the same tag on to
// rakujs.js and rakujs.wasm, so one release never mixes cached and fresh files.
// When served without a tag (local testing), V is '' and the names stay plain.
const V = self.location.search;
importScripts('rakujs.js' + V); // defines the MODULARIZE factory RakuJS on the worker global

const post = (type, extra = {}) => self.postMessage({ type, ...extra });

let Module = null;
let inRun = false;   // only forward output while rakupp_run is executing

// Build a fresh module instance. Its print/printErr stream straight back to the
// main thread as they fire during a run. Outside a run they are Emscripten's own
// load-time diagnostics (e.g. the wasm-MIME streaming-compile fallback note) —
// keep those in the devtools console, not the user's output pane.
function makeModule() {
  return RakuJS({
    // Version the .wasm request with the same tag as the .js files (see V above).
    locateFile: p => p + V,
    print:    t => { if (inRun) post('out', { text: t + '\n', cls: ''    }); else console.log(t);  },
    printErr: t => { if (inRun) post('out', { text: t + '\n', cls: 'err' }); else console.warn(t); },
  }).then(m => { Module = m; return m; });
}

let ready = makeModule()
  .then(m => post('ready', { version: m.ccall('rakupp_version', 'string', [], []) }))
  .catch(err => post('loaderror', { message: String(err) }));

self.onmessage = async (e) => {
  if (e.data.type === 'docs') return docLinks(e.data.src);
  if (e.data.type === 'tojs') return toJs(e.data.src, e.data.id);
  if (e.data.type !== 'run') return;
  try { await ready; } catch (_) { /* loaderror already posted */ }
  if (!Module) { post('loaderror', { message: 'module not loaded' }); return; }

  post('start');
  const t0 = performance.now();
  let rc;
  inRun = true;
  try {
    rc = Module.ccall('rakupp_run', 'number', ['string', 'string'], [e.data.src, e.data.stdin || '']);
  } catch (err) {
    // A deep-recursion overflow or abort leaves the instance in an unknown
    // state — drop it and rebuild a clean one for the next run. `deep` is the
    // stack overflow in every browser's words: Chrome and Safari throw a
    // RangeError ("Maximum call stack size exceeded"), Firefox an InternalError
    // ("too much recursion"). The page re-runs a deep one on its main thread.
    Module = null;
    ready = makeModule();
    post('runerror', {
      message: String(err),
      deep: /call stack|too much recursion/i.test(String(err)),
    });
    return;
  } finally {
    inRun = false;
  }
  post('done', { rc, ms: Math.round(performance.now() - t0) });
};

// The Docs pane: every construct of `src` linked to its docs.raku.org page, as
// the JSON `rakupp --doc-links --json` prints. It parses and never runs, so it
// is quick — but it is a call into the same instance, so one sent during a run
// waits for the run to finish. The source goes back with the answer: the page
// drops an answer for text that has been edited since.
async function docLinks(src) {
  try { await ready; } catch (_) { return; }
  if (!Module) return;
  let json;
  try { json = Module.ccall('rakupp_doc_links', 'string', ['string'], [src]); }
  catch (err) { post('docs', { src, error: String(err) }); return; }
  post('docs', { src, json });
}

// The DOM playground (dom.html): the program transpiled to JavaScript, as
// `rakupp --target=js --standalone` writes it. The page runs it in an iframe
// beside its HTML, where `use js` reaches the real DOM. `id` pairs the answer
// with its request. rakupp_to_js prefixes 'J' to a program, 'E' to an error.
async function toJs(src, id) {
  try { await ready; } catch (_) { return; }
  if (!Module) { post('tojs', { id, error: 'module not loaded' }); return; }
  let r;
  try { r = Module.ccall('rakupp_to_js', 'string', ['string'], [src]); }
  catch (err) { Module = null; ready = makeModule(); post('tojs', { id, error: String(err) }); return; }
  post('tojs', r[0] === 'J' ? { id, js: r.slice(1) } : { id, error: r.slice(1) });
}
