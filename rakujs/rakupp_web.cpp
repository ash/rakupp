// rakupp_web.cpp — Raku.js: WebAssembly entry point for Raku++.
//
// Written against the PUBLIC embedding API (include/rakupp/rakupp.h) rather than against
// the interpreter's insides. That is the point of the file: ABI-PLAN's A2 makes
// the playground the first real consumer of rakupp.h, so anything the API
// cannot express here is a hole in the API rather than a thing to work around
// locally. It found one — a playground needs whole-PROGRAM semantics (MAIN,
// `exit`, errors printed the way the CLI prints them), not expression
// evaluation, which is why rk_run exists alongside rk_eval.
//
// What this file no longer does, because the API does it:
//   * swapping std::cin's rdbuf by hand to feed stdin  -> rk_set_input
//   * reaching for rakupp::rakuppRun() and Interpreter  -> rk_run
//
// Why a fresh interpreter per run: the playground must not leak `my $x` from
// one run into the next. rk_new/rk_free around each program is what gives that,
// and it is cheap next to parsing.
//
// Why the default config (no own_stack): the *BigStack variant spawns a pthread
// with a 1 GiB stack so deep recursion won't overflow the native stack. A
// single-threaded WASM build can't spawn that thread, so we leave own_stack off
// and reserve a large *WASM* stack at link time (-sSTACK_SIZE in build.sh). The
// interpreter's recursion guard measures the real stack and throws X::Recursion
// before it overflows, so this is safe.

#include "DocLinks.h"
#include "Highlight.h"
#include "Lsp.h"
#include "Lexer.h"
#include "Parser.h"
#include "codegen/Js.h"
#include <rakupp/rakupp.h>

#include <emscripten/emscripten.h>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>
#include <unistd.h>

extern "C" {

// Run a Raku program. `src` is UTF-8 Raku source; `stdin_text` (may be null)
// is what the program's standard input contains — `get` / `lines` / `prompt` /
// `$*IN.slurp` read it and then see EOF, so nothing ever blocks. Everything the
// program prints flows to the Module.print / Module.printErr callbacks the host
// page installs, because Raku's output still goes to the process's own streams;
// the API can capture it (rk_set_output) but here Emscripten's are exactly what
// we want.
// Returns the Raku process exit code (0 = ok, 1 = parse/runtime error, 3 =
// internal error) — rk_run reports parse and runtime failures to stderr itself,
// exactly like the native CLI.
EMSCRIPTEN_KEEPALIVE
int rakupp_run(const char* src, const char* stdin_text) {
    RkInterp rk = rk_new(0);            // 0 = default config
    if (!rk) return 3;

    if (stdin_text) rk_set_input(rk, stdin_text, std::strlen(stdin_text));

    int rc = 3;
    rk_run(rk, src ? src : "", "web", &rc);

    rk_free(rk);                        // also restores stdin

    // Push the final (possibly newline-less) line out to the host before we
    // hand control back to JavaScript.
    std::cout.flush();
    std::cerr.flush();
    std::fflush(stdout);
    std::fflush(stderr);
    // Emscripten's TTY only emits a line to Module.print on a newline, so a
    // program ending in `print` (no trailing newline) leaves its last line
    // buffered — and it then leaks onto the FIRST line of the next run.
    // fsync triggers the TTY's flush op (fflush does not), clearing it.
    // Emscripten's own device layer, not something the embedding API owns.
    fsync(STDOUT_FILENO);
    fsync(STDERR_FILENO);
    return rc;
}

// Syntax-highlight Raku source with rakupp's own tokenizer (the same one behind
// `rakupp --highlight`) — so an embed can paint the editor exactly as the CLI
// would, instead of an approximate JS tokenizer. Returns HTML: a
// `<div class="highlight"><pre>…<span class="k">…</span>…</pre></div>` string
// using Pygments token classes. The result lives in a static string valid until
// the next call — the caller (synchronous, single-threaded) copies it out
// immediately, as with rakupp_version().
//
// Deliberately NOT part of rakupp.h: highlighting is a tool built on the lexer,
// not part of embedding a language, and the ABI stays as small as it can be.
EMSCRIPTEN_KEEPALIVE
const char* rakupp_highlight(const char* src) {
    static std::string out;
    out = rakupp::highlight(src ? src : "", "html");
    return out.c_str();
}

// The language server, one message at a time, for the LSP demo page: `body` is
// a JSON-RPC message without its Content-Length header; the result is a JSON
// array of the bodies the server sends back (replies, publishDiagnostics).
// `reference` is docs/guide/REFERENCE.md for hover and completion on built-ins,
// read on the first call only (the CLI bakes it in; the WASM build does not).
// Same static-string lifetime as rakupp_highlight.
EMSCRIPTEN_KEEPALIVE
const char* rakupp_lsp(const char* body, const char* reference) {
    static std::string out;
    out = rakupp::lspExchange(body ? body : "", reference ? reference : "");
    return out.c_str();
}

// Every construct of a program, linked to its page on docs.raku.org: the JSON
// `rakupp --doc-links --json` prints (src/DocLinks.h), for the playground's
// Docs pane. Nothing runs — it is the parser and the highlighter over the
// source — and nothing is fetched: the docs index is compiled in. `from` and
// `to` in each ref are UTF-16 offsets, so the page selects with them as they
// are. Same static-string lifetime as rakupp_highlight.
EMSCRIPTEN_KEEPALIVE
const char* rakupp_doc_links(const char* src) {
    static std::string out;
    const std::string source = src ? src : "";
    out = rakupp::doclinks::renderJson(rakupp::doclinks::analyze(source), "playground");
    return out.c_str();
}

// Transpile a program to JavaScript, as `rakupp --target=js --standalone`
// does, for the DOM playground (playground/dom.html): the result runs in the
// page's own iframe, where `use js` reaches the real DOM — the interpreter
// cannot, by design. The first character says which it is: 'J' and the
// program, or 'E' and the message the CLI would print (a parse error, or the
// construct outside the JavaScript core). No `-I`: a program here `use`s no
// modules of its own. Same static-string lifetime as rakupp_highlight.
EMSCRIPTEN_KEEPALIVE
const char* rakupp_to_js(const char* src) {
    static std::string out;
    const std::string source = src ? src : "";
    try {
        rakupp::Lexer lexer(source);
        lexer.tolerant_ = true;
        rakupp::Parser parser(lexer.tokenize());
        parser.declPod_ = lexer.declPod_;
        parser.leadPod_ = lexer.leadPod_;
        parser.src_ = &source;
        parser.srcFile_ = "playground.raku";
        rakupp::Program prog = parser.parseProgram();
        rakupp::JsOptions jo;
        jo.srcPath = "playground.raku";
        jo.srcText = source;
        jo.version = rk_version();
        jo.standalone = true;
        out = "J" + rakupp::transpileToJs(prog, jo);
    } catch (const rakupp::ParseError& e) {
        out = "E===SORRY!=== Parse error at line " + std::to_string(e.line) + ": " + e.what();
    } catch (const rakupp::CodegenError& e) {
        out = "E" + e.msg + " — outside the JavaScript core";
    } catch (const std::exception& e) {
        out = std::string("E") + e.what();
    }
    return out.c_str();
}

// The Raku++ version string, for the playground footer / cache-busting.
EMSCRIPTEN_KEEPALIVE
const char* rakupp_version() {
    return rk_version();
}

} // extern "C"
