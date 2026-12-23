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

#include "CallCheck.h"
#include "DeclCheck.h"
#include "DocLinks.h"
#include "Highlight.h"
#include "Interpreter.h"
#include "Lexer.h"
#include "Lsp.h"
#include "Parser.h"
#include "codegen/Js.h"
#include <rakupp/rakupp.h>

#include <emscripten/emscripten.h>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <unistd.h>
#include <vector>

namespace {

// rakupp_transpile_js's results, each valid until the next call.
std::string g_jsOut, g_jsMap, g_jsErr;

// What a build checks before it compiles: an undeclared variable, a call that
// can never work. The command line's declCheckGate, which lives in main.cpp
// and so is not in this build, without its L10N step. The report is the one the
// CLI prints, taken off stderr so that the caller has it as a string. True when
// the program was refused.
bool refusedByChecks(const std::string& src, const std::string& name,
                     const std::vector<std::string>& searchPath, std::string& report) {
    using namespace rakupp;
    if (!declCheckEnabled() && !callCheckEnabled()) return false;
    Program prog;
    try {
        Lexer lexer(src);
        lexer.tolerant_ = true;
        Parser parser(lexer.tokenize());
        parser.libPaths_ = searchPath;
        parser.srcFile_ = name;
        parser.src_ = &src;
        prog = parser.parseProgram();
    } catch (const ParseError&) { return false; }   // the build itself reports it
    std::ostringstream captured;
    std::streambuf* was = std::cerr.rdbuf(captured.rdbuf());
    bool refused = false;
    if (declCheckEnabled()) {
        auto us = findUndeclaredVars(prog, src, searchPath);
        if (!us.empty()) { reportUndeclaredVars(us, name, src); refused = true; }
    }
    if (!refused && callCheckEnabled()) {
        std::unique_ptr<Interpreter> setting;
        auto dc = findDoomedCalls(prog, searchPath, [&](const std::string& n) {
            if (!setting) setting = std::make_unique<Interpreter>();
            return setting->builtinRef(n) != nullptr;
        });
        if (!dc.empty()) { reportDoomedCalls(dc, name, src); refused = true; }
    }
    std::cerr.rdbuf(was);
    report = captured.str();
    return refused;
}

} // namespace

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

// Transpile a Raku program to JavaScript, in the browser: the bytes
// `rakupp --target=js --standalone SRC -o OUT.js` writes, from the same code
// (rakupp::transpileSourceToJs, src/codegen/Js.h). Nothing of the program
// runs, beyond what parsing it runs.
//
//   src        the program, UTF-8
//   src_path   the name the output carries for it; null or "" is "-e"
//   lib_paths  the directories of THIS build's file system to find `use`d
//              modules in, one per line, as -I gives them; null or "" is none.
//              The page writes the modules there first (Module.FS).
//   map_url    the source map's name, which the output's last line then points
//              at, as `-o OUT.js` makes it OUT.js.map; null or "" leaves the
//              line out. The map itself is rakupp_transpile_js_map().
//
// Returns the JavaScript, or "" with the reason in rakupp_transpile_js_error(): the
// CLI's own report when a variable is not declared or a call can never work, a
// parse error, or the construct that is outside the JavaScript core.
//
// A program is tens of kilobytes and the output hundreds, so pass `src` as a
// pointer (stringToNewUTF8, then _free) rather than through ccall's 'string',
// which copies onto the stack.
//
// Deliberately NOT part of rakupp.h, as highlighting is not: a tool built on
// the compiler, not part of embedding the language.
EMSCRIPTEN_KEEPALIVE
const char* rakupp_transpile_js(const char* src, const char* src_path, const char* lib_paths, const char* map_url) {
    using namespace rakupp;
    g_jsOut.clear(); g_jsMap.clear(); g_jsErr.clear();
    const std::string source = src ? src : "";
    const std::string name = src_path && *src_path ? src_path : "-e";
    std::vector<std::string> libs;
    {
        std::istringstream lines(lib_paths ? lib_paths : "");
        for (std::string dir; std::getline(lines, dir); ) if (!dir.empty()) libs.push_back(dir);
    }
    if (refusedByChecks(source, name, libs, g_jsErr)) return g_jsOut.c_str();
    JsOptions jo;
    jo.srcPath = name;
    jo.srcText = source;
    jo.version = RAKUPP_VERSION;
    jo.standalone = true;
    if (map_url && *map_url) jo.mapUrl = map_url;
    try {
        g_jsOut = transpileSourceToJs(source, name, jo, libs, nullptr, &g_jsMap);
    } catch (const ParseError& e) {
        g_jsErr = "===SORRY!=== Parse error at line " + std::to_string(e.line) + ": " + e.what();
    } catch (const CodegenError& e) {
        g_jsErr = e.msg + " — outside the JavaScript core";
    } catch (const std::exception& e) {
        g_jsErr = std::string("internal error: ") + e.what();
    }
    if (!g_jsErr.empty()) { g_jsOut.clear(); g_jsMap.clear(); }
    return g_jsOut.c_str();
}

// Why the last rakupp_transpile_js returned "", or "" when it returned a program.
EMSCRIPTEN_KEEPALIVE
const char* rakupp_transpile_js_error() { return g_jsErr.c_str(); }

// The source map of the last rakupp_transpile_js, as `-o OUT.js` writes OUT.js.map.
EMSCRIPTEN_KEEPALIVE
const char* rakupp_transpile_js_map() { return g_jsMap.c_str(); }

// The Raku++ version string, for the playground footer / cache-busting.
EMSCRIPTEN_KEEPALIVE
const char* rakupp_version() {
    return rk_version();
}

} // extern "C"
