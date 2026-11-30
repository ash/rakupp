#include "Runtime.h"
#include "AotModules.h"
#include "CallCheck.h"
#include "CompileTime.h"
#include "DeclCheck.h"
#include "Interpreter.h"
#include "Lexer.h"
#include "Parser.h"
#include "Pod.h"
#include "RatNum.h"
#include <cctype>
#include <cstdio>      // _fileno (Windows console check)
#include <cstdlib>
#include <csignal>
#include <chrono>
#include <functional>
#include <iostream>
#if defined(_WIN32)
#include "Platform.h"   // pulls <windows.h>
#include <process.h>    // _beginthreadex
#include <direct.h>     // _getcwd
#include <io.h>         // _isatty
#else
#include <pthread.h>
#include <unistd.h>     // getcwd
#endif

namespace rakupp {

// InterpreterBinding.cpp: a module's path as the reader should see it
std::string btDisplayPath(const std::string& file, const std::string& srcAbs,
                          const std::string& srcAsGiven);

// $?FILE is the source path as an absolute path: cwd-prefixed when invoked
// relatively (Rakudo keeps the `./` — no realpath canonicalization).
static std::string absSrcPath(const std::string& f) {
    if (f.empty() || programUrl(f)) return f;   // `rakupp https://…`: a URL is absolute already
#if defined(_WIN32)
    if (f[0] == '/' || f[0] == '\\' || (f.size() > 1 && f[1] == ':')) return f;
    char buf[4096]; if (_getcwd(buf, sizeof buf)) return std::string(buf) + "\\" + f;
#else
    if (f[0] == '/') return f;
    char buf[4096]; if (getcwd(buf, sizeof buf)) return std::string(buf) + "/" + f;
#endif
    return f;
}

#if defined(_WIN32)
// Older MinGW-w64 headers predate the flag; its value is fixed in the ABI.
#ifndef ENABLE_VIRTUAL_TERMINAL_PROCESSING
#define ENABLE_VIRTUAL_TERMINAL_PROCESSING 0x0004
#endif

namespace {
// Decided once, by setupConsole(); read afterwards by consoleAnsi().
bool g_vtOut = false, g_vtErr = false;

bool enableVt(DWORD which) {
    HANDLE h = ::GetStdHandle(which);
    if (h == nullptr || h == INVALID_HANDLE_VALUE) return false;
    DWORD mode = 0;
    // Fails outright when the handle is a pipe or a file rather than a console,
    // which is the answer we want: nothing there interprets escapes.
    if (!::GetConsoleMode(h, &mode)) return false;
    if (mode & ENABLE_VIRTUAL_TERMINAL_PROCESSING) return true;   // ConPTY already did it
    return ::SetConsoleMode(h, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING) != 0;
}
}
#endif

void setupConsole() {
#if defined(_WIN32)
    // Console defaults to a legacy OEM codepage; rakupp emits UTF-8 everywhere.
    // Redirected output bypasses the console codepage, so files/pipes are
    // unaffected — this only changes what an interactive console renders.
    ::SetConsoleOutputCP(CP_UTF8);
    ::SetConsoleCP(CP_UTF8);
    // Ask the console to ACT on escape sequences rather than echo them. Windows
    // 10 1511 and later can; on anything older SetConsoleMode fails and the
    // answer sticks as false, which is what turns colour off instead of leaving
    // the prompt reading `ESC[1;32m>ESC[0m`.
    g_vtOut = enableVt(STD_OUTPUT_HANDLE);
    g_vtErr = enableVt(STD_ERROR_HANDLE);
#endif
}

// Whether a glyph outside the BMP — Camelia, in `-V`'s first row — can be
// expected to DRAW here, not merely arrive intact. Two different questions, and
// only the first is answerable: the locale says which encoding the terminal
// reads, and nothing at all says which glyphs its font holds. A Linux virtual
// console, a stripped container image and a strict monospace font with no emoji
// fallback are all UTF-8 and all draw a box.
//
// So the answer is deliberately narrow — a UTF-8 locale AND an interactive
// terminal, and on Windows a terminal known to draw emoji — and RAKUPP_UNICODE=0|1 overrides it in both directions, the way
// RAKUPP_COLOR overrides the colour heuristic. Not a terminal means a pipe, a
// file, a CI log or the test harness: those take the ASCII form, so captured
// output is identical on every machine.
//
// This is stricter than the em-dash in --help, which is printed unconditionally
// and always has been: BMP punctuation is in every font shipped this century,
// and an astral emoji is not the same bet.
bool consoleUnicode(int fd) {
    if (const char* f = std::getenv("RAKUPP_UNICODE"))
        if (*f) return !(f[0] == '0' && f[1] == '\0');
#if defined(_WIN32)
    if (!::_isatty(::_fileno(fd == 2 ? stderr : stdout))) return false;
    // setupConsole() asked for UTF-8; a console that refused it cannot render
    // the bytes at all, never mind the glyph.
    if (::GetConsoleOutputCP() != CP_UTF8) return false;
    // And the code page is no evidence about glyphs, because setupConsole()
    // just set it. The classic console host behind cmd.exe and PowerShell
    // windows decodes the bytes fine and draws a boxed `?`: its cells and its
    // fonts stop at the BMP. Windows Terminal (WT_SESSION) and the editor
    // terminals that set TERM_PROGRAM (VS Code, WezTerm) draw emoji; nothing
    // else is assumed to.
    for (const char* var : {"WT_SESSION", "TERM_PROGRAM"}) {
        const char* s = std::getenv(var);
        if (s && *s) return true;
    }
    return false;
#else
    if (!::isatty(fd)) return false;
    // POSIX precedence: the first of these that is SET decides, even if what it
    // names is not UTF-8 (LC_ALL=C with LANG=en_US.UTF-8 is a C locale).
    for (const char* var : {"LC_ALL", "LC_CTYPE", "LANG"}) {
        const char* s = std::getenv(var);
        if (!s || !*s) continue;
        std::string v(s);
        for (char& c : v) c = (char)std::tolower((unsigned char)c);
        return v.find("utf-8") != std::string::npos || v.find("utf8") != std::string::npos;
    }
    return false;
#endif
}

bool consoleAnsi(int fd) {
#if defined(_WIN32)
    return fd == 2 ? g_vtErr : g_vtOut;
#else
    (void)fd;
    return true;
#endif
}

#if defined(_WIN32)
// Big-stack worker threads on Windows: _beginthreadex with the stack size treated
// as a reservation (STACK_SIZE_PARAM_IS_A_RESERVATION), matching pthread's virtual
// 256 MiB/1 GiB stacks. Declared in Interpreter.h; kept here so <windows.h> stays
// out of the core header.
namespace {
struct BigStackTramp { void (*entry)(void*); void* arg; };
unsigned __stdcall bigStackWinEntry(void* p) {
    BigStackTramp t = *static_cast<BigStackTramp*>(p);
    delete static_cast<BigStackTramp*>(p);
    t.entry(t.arg);
    return 0;
}
}
std::uintptr_t bigStackCreate(void (*entry)(void*), void* arg, std::size_t stackBytes) {
    auto* t = new BigStackTramp{entry, arg};
    std::uintptr_t h = _beginthreadex(nullptr, (unsigned)stackBytes, bigStackWinEntry, t,
                                      STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    if (!h) delete t;
    return h;
}
void bigStackJoin(std::uintptr_t h)  { ::WaitForSingleObject((HANDLE)h, INFINITE); }
void bigStackClose(std::uintptr_t h) { ::CloseHandle((HANDLE)h); }
#endif

static bool g_docMode = false;
extern bool g_docPhasers;   // Parser.cpp: a `DOC` phaser is kept only under --doc
void rakuppSetDocMode(bool on) { g_docMode = on; g_docPhasers = on; } // set by main when --doc is passed
static bool g_llException = false;
void rakuppSetLLException(bool on) { g_llException = on; } // --ll-exception (issue #67)
// --stack-size=N: the big-stack thread's size. 1 GiB unless the CLI says
// otherwise; `explicit` is what earns a note when the OS refuses the ask.
static size_t g_stackBytes = (size_t)1 << 30;
static bool g_stackExplicit = false;
void rakuppSetStackBytes(size_t bytes) { g_stackBytes = bytes; g_stackExplicit = true; }
// What the big-stack threads ask for, so the embed worker asks for the same as
// the CLI's mainline rather than a second, quieter number.
size_t rakuppStackBytes() { return g_stackBytes; }
// --stagestats (Rakudo's flag): how long each phase took, and each module load
// inside the run, on stderr once the run is over. Collected in rakuppRunOn;
// the module loads come from the interpreter's own collector (Interpreter.h).
static bool g_stageStats = false;
void rakuppSetStageStats(bool on) { g_stageStats = on; stageStatsEnable(on); }
// A COMPILED binary records argv[0] here before it enters the runtime: the
// program the user ran is that binary, not the .raku file behind it, and
// $*PROGRAM-NAME (so the MAIN usage text) has to name what they can type
// again. srcFile_ stays the source, which is what a diagnostic and $?FILE
// want. Empty for the interpreter's own runs, where the two are the same.
static std::string g_progName;
void rakuppSetProgramName(const std::string& name) { g_progName = name; }

// a binary's compile-time values (CompileTime.h)
void (*g_ctApply)(Program&) = nullptr;

void rakuppPrepareInterp(Interpreter& interp, const std::string& src, const std::string& fileName,
                         const std::vector<std::string>& libPaths, const std::string& finish) {
    interp.libPaths_.insert(interp.libPaths_.begin(), libPaths.begin(), libPaths.end());
    interp.srcFile_ = fileName;
    interp.srcFileAbs_ = absSrcPath(fileName);
    interp.finishData_ = finish;
    interp.progName_ = g_progName;
    interp.seedSrcLines(fileName, src);
}
namespace {
struct StageClock {
    using clk = std::chrono::steady_clock;
    clk::time_point t0 = clk::now();
    std::vector<std::pair<std::string, double>> stages;
    void lap(const std::string& name) {
        auto t = clk::now();
        stages.emplace_back(name, std::chrono::duration<double, std::milli>(t - t0).count());
        t0 = t;
    }
    ~StageClock() {
        if (!g_stageStats) return;
        std::cout.flush();
        char buf[64];
        for (auto& s : stages) {
            snprintf(buf, sizeof buf, "%9.2f ms", s.second);
            std::cerr << "Stage " << s.first << std::string(s.first.size() < 8 ? 8 - s.first.size() : 0, ' ')
                      << ":" << buf << "\n";
        }
        for (auto& m : stageModuleLoads()) {
            snprintf(buf, sizeof buf, "%9.2f ms", m.ms);
            std::cerr << "  " << std::string((size_t)m.depth * 2, ' ') << "use " << m.name
                      << std::string(m.name.size() + (size_t)m.depth * 2 < 26 ? 26 - m.name.size() - (size_t)m.depth * 2 : 1, ' ')
                      << buf << "\n";
        }
    }
};
} // namespace
static void stackRefusedNote() {
    if (g_stackExplicit)
        std::cerr << "rakupp: could not give the program a " << (g_stackBytes >> 20)
                  << " MiB stack; running on the default one\n";
}

// The search path the PARSER will actually use, in order — which is what decides
// the file a `use` resolves to when scanned for operators, and so belongs in the
// precomp key. It must match how parser.libPaths_ is assembled below, defaults
// included: `.` and `lib` are relative, so they are precisely what makes the
// answer depend on the working directory. Leaving them out gave one entry to two
// directories, and a script cached where an operator existed was replayed where
// it did not.
static std::vector<std::string> precompSearchPath(const std::vector<std::string>&);
std::vector<std::string> effectiveSearchPath(const std::vector<std::string>& dashI) {
    return precompSearchPath(dashI);
}

static std::vector<std::string> precompSearchPath(const std::vector<std::string>& dashI) {
    std::vector<std::string> sp = dashI;
    if (!g_sandboxed) { sp.push_back("lib"); sp.push_back("."); sp.push_back("rakulib"); }   // (defaultCwdLibPaths)
    if (const char* rl = std::getenv("RAKULIB"))
        for (auto& d : splitSearchPath(rl)) sp.push_back(d);
    for (auto& d : rakuppExeRakulibDirs()) sp.push_back(d);   // last, as the interpreter's libPaths_
    return sp;
}

int rakuppRun(const std::string& src, std::vector<std::string> args,
              const std::string& fileName, const std::string& exePath,
              const std::vector<std::string>& libPaths) {
    // The CLI's shape: make an interpreter, then run the program in it.
    Interpreter interp;
    return rakuppRunOn(interp, src, std::move(args), fileName, exePath, libPaths,
                       /*declCheck*/ true);
}

int rakuppRunOn(Interpreter& interp, const std::string& src, std::vector<std::string> args,
                const std::string& fileName, const std::string& exePath,
                const std::vector<std::string>& libPaths, bool declCheck) {
    // Issue #32: an undeclared variable is a compile error, so the whole unit is
    // asked about before ANY of it runs — otherwise `say $x; say $typo;` prints
    // a line first and dies second. Answers -1 when the program may proceed.
    auto declCheckRc = [&](const Program& prog) -> int {
        if (!declCheck) return -1;
        if (declCheckEnabled()) {
            // The loader's own path, so an imported name is looked for where the
            // import will actually find it.
            auto us = findUndeclaredVars(prog, src, effectiveSearchPath(libPaths));
            if (!us.empty()) return reportUndeclaredVars(us, fileName, src);
        }
        // …and so is a call that can never bind: `sub f(Str $x) {}; try f(42)`
        // runs nothing on Rakudo ("Calling f(Int) will never work").
        if (callCheckEnabled()) {
            auto dc = findDoomedCalls(prog, effectiveSearchPath(libPaths),
                                      [&](const std::string& n) { return interp.builtinRef(n) != nullptr; });
            if (!dc.empty()) return reportDoomedCalls(dc, fileName, src);
        }
        return -1;
    };
    StageClock stage;   // --stagestats: reports from its destructor, whichever way this returns
    struct RatReport { ~RatReport() { ratnum::report(); } } ratReport;   // --rat=check: likewise
    try {
        // The main program gets the same precompiled-AST cache its modules do —
        // keyed on this file's path, validated against its contents. A cache hit
        // skips the lexer and parser outright; everything after this point sees a
        // Program indistinguishable from a freshly parsed one. `-e` code has no
        // file behind it, so it is never cached.
        {
            std::vector<std::string> sp = precompSearchPath(libPaths);
            Program cachedProg;
            std::string cachedFinish;
            if (fileName != "-e" && !fileName.empty() &&
                precompLoadProgram(fileName, src, sp, cachedProg, cachedFinish)) {
                stage.lap("precomp (hit)");
                interp.setArgs(std::move(args));
                interp.finishData_ = cachedFinish;
                if (g_docMode) { // pod comes from tokenize(); a fresh Lexer's podData() is empty
                    Lexer plx(src); plx.tokenize();
                    interp.podData_ = plx.podData();
                }
                interp.podDom_ = parsePod(src);
                interp.docMode_ = g_docMode;
                interp.llException_ = g_llException;
                interp.srcFile_ = fileName;
                interp.srcFileAbs_ = absSrcPath(fileName);
                interp.execPath_ = exePath;
                interp.progName_ = g_progName;
                interp.libPaths_.insert(interp.libPaths_.begin(), libPaths.begin(), libPaths.end());
                interp.seedSrcLines(fileName, src);
                if (g_ctApply) g_ctApply(cachedProg);   // a bundled binary's compile-time values
                if (int rc = declCheckRc(cachedProg); rc >= 0) return rc;
                stage.lap("check");
                attachMainAot(cachedProg);   // a bundled --exe binary's own routines, if it carries them
                int rc = interp.run(cachedProg);
                stage.lap("run");
                return rc;
            }
            if (fileName != "-e" && !fileName.empty()) stage.lap("precomp (miss)");
        }
        Lexer lexer(src);
        lexer.tolerant_ = true;   // a slang below a `use` may own syntax this first lex cannot read
        auto tokens = lexer.tokenize();
        stage.lap("lex");
        // `use L10N::XX;` — a whole program written in that language. The
        // localized keywords are rewritten here, between the Lexer and the
        // Parser, because that is where a slang would have acted upstream.
        //
        // The search path has to be on the Interpreter FIRST: the rewrite has
        // to load `L10N::XX` to read its table, and that is a module like any
        // other. It used to be set after the parse, so a `-I` next to the
        // language module silently found nothing and the pragma did nothing.
        interp.libPaths_.insert(interp.libPaths_.begin(), libPaths.begin(), libPaths.end());
        interp.srcFile_ = fileName;
        interp.applyL10NSlang(src, tokens);
        if (std::getenv("RAKUPP_DUMPTOKENS")) {
            for (auto& t : tokens) {
                std::string txt = t.text;
                if (txt.size() > 40) txt = txt.substr(0, 40) + "…";
                for (auto& c : txt) if (c == '\n') c = '|';
                std::cerr << "L" << t.line << " kind=" << (int)t.kind << " [" << txt << "]\n";
            }
        }
        std::string finish = lexer.finishData();
        std::string pod = lexer.podData();
        Parser parser(std::move(tokens));
        parser.declPod_ = lexer.declPod_; // `#=` param descriptions (drives $*USAGE)
        parser.leadPod_ = lexer.leadPod_; // `#|` leading declarator pod (.WHY)
        // the same search path the Interpreter will use, so a `use`d module's
        // operator declarations are found while this file is still being parsed
        parser.libPaths_.insert(parser.libPaths_.begin(), libPaths.begin(), libPaths.end());
        parser.srcFile_ = fileName;   // `use lib $*PROGRAM.sibling('lib')` resolves here too
        parser.src_ = &src;          // a `use Slang::X` re-reads the rest of the file through the slang
        if (const char* rl = std::getenv("RAKULIB"))
            for (auto& d : splitSearchPath(rl)) parser.libPaths_.push_back(d);
        interp.seedSrcLines(fileName, src);   // --trace and the parse-error excerpt for -e code
        Program prog = parser.parseProgram();
        // `CATCH { when X::Y {} }` is refused here as in an EVAL, when no import
        // can bring the name in (it ran, and the `when` never matched)
        if (!parser.importsTypes()) interp.refuseGobbledBlocks(parser.gobbleSites_, prog, /*needOuter=*/false);
        {
            std::vector<std::string> sp = precompSearchPath(libPaths);
            if (fileName != "-e" && !fileName.empty())
                precompStoreProgram(fileName, src, sp, prog, finish, parser.opScanned_);
        }
        parser.releaseTokens();
        stage.lap("parse");
        interp.setArgs(std::move(args));
        interp.finishData_ = finish;
        interp.podData_ = pod;
        interp.podDom_ = parsePod(src);   // $=pod structured DOM
        interp.docMode_ = g_docMode;
        interp.llException_ = g_llException;
        interp.srcFileAbs_ = absSrcPath(fileName);
        interp.execPath_ = exePath;
        interp.progName_ = g_progName;
        // srcFile_, the -I lib dirs and the source lines are set above, before the parse
        if (g_ctApply) g_ctApply(prog);   // …after the cache took the tree as parsed
        if (int rc = declCheckRc(prog); rc >= 0) return rc;
        stage.lap("check");
        attachMainAot(prog);   // a bundled --exe binary's own routines, if it carries them
        int rc = interp.run(prog);
        stage.lap("run");
        return rc;
    } catch (const ParseError& e) {
        // A module that failed during `use` names its own file: the line is
        // the module's, not the loading script's.
        std::string sl = !e.file.empty() ? interp.srcLineOf(e.file, e.line)
                       : interp.srcLineOf(interp.srcFileAbs_.empty() ? fileName : interp.srcFileAbs_, e.line);
        printParseError(e, sl, !e.file.empty() ? btDisplayPath(e.file, interp.srcFileAbs_, fileName) : fileName);
        return 1; // a compile-time (syntax) error exits 1, like Rakudo
    } catch (const RakuError& e) {
        // the same diagnostic the mainline handler prints — this is the path a
        // throw from a BEGIN/CHECK phaser or module load takes, and it used to
        // lose the frames the error was carrying all along
        std::cerr << interp.renderError(e, interp.btStyleForStderr());
        return 1;
    } catch (const std::exception& e) {
        std::cerr << "Internal error: " << e.what() << "\n";
        return 3;
    }
}

void printParseError(const ParseError& e, const std::string& sl, const std::string& at) {
    std::cerr << "===SORRY!=== Parse error at line " << e.line << ": " << e.what() << "\n";
    // …and the line itself. A syntax error names a position the reader has
    // to go and look at; showing it here saves the trip (issue #67).
    if (!sl.empty()) std::cerr << "      " << e.line << " | " << sl << "\n";
    // …with a `^` under the column the error names, when it names one: a
    // tab stays a tab, so the mark lines up however the terminal sets them
    if (!sl.empty() && e.col > 0 && (size_t)e.col <= sl.size() + 1) {
        std::string pad;
        for (size_t i = 0; i + 1 < (size_t)e.col; i++) {
            const unsigned char c = (unsigned char)sl[i];
            if (c == '\t') pad += '\t';
            else if ((c & 0xC0) != 0x80) pad += ' ';   // one per character, not per byte
        }
        std::cerr << "      " << std::string(std::to_string(e.line).size(), ' ') << " | " << pad << "^\n";
    }
    // …and where, as FILE:LINE — the spelling editors and Rakudo's own
    // "at FILE:LINE" both jump to (integration/error-reporting.t)
    std::cerr << "  at " << at << ":" << e.line << "\n";
}

// Interpret an already-parsed Program (used by real AOT: the AST was built at
// this program's startup, so no lexing/parsing happens here).
int rakuppRunProgram(Program& prog, std::vector<std::string> args,
                     const std::string& fileName, const std::string& exePath,
                     const std::string& finish) {
    try {
        Interpreter interp;
        interp.setArgs(std::move(args));
        interp.finishData_ = finish;
        interp.srcFile_ = fileName;
        interp.srcFileAbs_ = absSrcPath(fileName);
        interp.execPath_ = exePath;
        interp.progName_ = g_progName;
        // The binary carries the tree, not the text: the error excerpt has no
        // line to show. Without this it opened `fileName` against the working
        // directory and printed whatever file of that name it found (issue #265).
        interp.seedSrcLines(fileName, "");
        return interp.run(prog);
    } catch (const RakuError& e) {
        std::cerr << e.message << "\n";
        return 1;
    } catch (const std::exception& e) {
        std::cerr << "Internal error: " << e.what() << "\n";
        return 3;
    }
}

// Run `fn` on a large-stack thread (shared by both entry points).
// Flush stdout/stderr on the worker thread itself, before it returns. Otherwise the
// only flush is std::cout's static destructor on the MAIN thread during process exit,
// which can race the C runtime closing fd 1 — dropping the last buffered line when our
// stdout is a pipe (e.g. a parent capturing us). Flushing here makes output complete
// and deterministic regardless of exit ordering.
static int onBigStack(const std::function<int()>& fn) {
#if !defined(_WIN32)
    // Ignore SIGPIPE process-wide: writing to a socket whose peer has closed
    // must raise a catchable error (EPIPE), not terminate the process. Without
    // this a TCP server dies the moment any client disconnects mid-write.
    signal(SIGPIPE, SIG_IGN);
#endif
    // RAKUPP_MAIN_THREAD=1: run the program inline on the calling (process
    // main) thread instead of the spawned 1 GiB one. AppKit refuses to create
    // NSWindows off the main thread, so Cocoa GUI programs need this; the
    // recursion guard reads the real stack size via pthread_get_stacksize_np,
    // so the smaller main stack only lowers the recursion cap, never overflows.
    if (const char* mt = std::getenv("RAKUPP_MAIN_THREAD"))
        if (*mt && std::string(mt) != "0") return fn();
    struct Ctx { const std::function<int()>* fn; int rc; } ctx{&fn, 0};
#if defined(_WIN32)
    auto body = [](void* p) {
        auto* c = static_cast<Ctx*>(p);
        c->rc = (*c->fn)();
        std::cout.flush(); std::cerr.flush();
    };
    std::uintptr_t th = bigStackCreate(body, &ctx, g_stackBytes); // 1 GiB, or --stack-size
    if (th) { bigStackJoin(th); bigStackClose(th); }
    else { stackRefusedNote(); ctx.rc = fn(); } // creation failed: run inline
#else
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    bool sized = pthread_attr_setstacksize(&attr, g_stackBytes) == 0; // 1 GiB, or --stack-size
    pthread_t th;
    auto entry = [](void* p) -> void* {
        auto* c = static_cast<Ctx*>(p);
        c->rc = (*c->fn)();
        std::cout.flush(); std::cerr.flush();
        return nullptr;
    };
    if (!sized) stackRefusedNote(); // the attr keeps its default; the thread still runs
    if (pthread_create(&th, &attr, entry, &ctx) != 0) { stackRefusedNote(); ctx.rc = fn(); } // fallback: run inline
    else pthread_join(th, nullptr);
    pthread_attr_destroy(&attr);
#endif
    return ctx.rc;
}

// A COMPILED binary is NOT the interpreter: it carries one program and runs
// that one. `-e CODE` therefore has nothing to eval — and quietly passing it
// through as an ordinary argument means the binary re-runs its OWN program
// while the caller believes it ran the code it handed over.
//
// That is not theoretical. `t/regression/anton-batch-round2.raku` does
// `run $*EXECUTABLE, '-e', $code`, which under the interpreter is `rakupp -e …`.
// Compiled, `$*EXECUTABLE` is the binary, which re-ran its embedded program,
// reached the same line, and spawned another copy — each generation naming its
// temp dylib after the previous PID. It reached 1,253 processes and load average
// 450 during the v3.21.0 gate-4b run, which then reported ALL SLIM-DIFF CHECKS
// PASSED and left the chain running.
//
// Only the FIRST argument is examined, and only its exact `-e` / `--eval`
// spellings: that is the interpreter-invocation shape, and it leaves a compiled
// program free to take `-e=value` as a MAIN named argument, or its own `-e`
// anywhere else in its argv. Returns 0 to continue, or an exit code to return.
//
// Refusing `-e` is not enough on its own, because the confusion is not about
// `-e`: it is about $*EXECUTABLE. `t/regression/private-call-and-import-shadowing.raku`
// does `run $*EXECUTABLE, '-I', $dir, $prog` — no `-e` anywhere — and compiled
// that re-ran its own program, reached line 68 again, and spawned another copy.
// It reached 2,633 processes and load average 95 in about two minutes, with the
// `-e` guard already in place. So there are two rules here:
//
//   depth 0 — refuse only the unambiguous `-e`/`--eval`, which cannot mean
//             anything to a binary that embeds its program. Everything else a
//             top-level invocation passes is the program's own business: a
//             compiled linter invoked as `mylint foo.raku` must keep working.
//   depth 1 — refuse EVERYTHING. A compiled binary running a copy of ITSELF is
//             the $*EXECUTABLE confusion in every case this corpus contains, and
//             refusing at the first re-entry is what bounds the damage to
//             `1 + spawn-sites` short-lived processes instead of squaring it at
//             every generation.
//
// A program that re-executes itself ON PURPOSE sets RAKUPP_ALLOW_SELF_EXEC=1 and
// is left alone. That opt-out is deliberate: the guard cannot tell intent from
// argv, so the one who knows says so.
//
// Depth rides in the environment as `<count> <realpath>`, keyed to THIS binary,
// so a chain of different programs never accumulates a count.
static const char* kReentryVar = "RAKUPP_EXE_REENTRY";

static std::string selfPath(int argc, char** argv) {
    if (argc <= 0 || !argv[0]) return "";
    char rp[4096];
#ifdef _WIN32
    if (_fullpath(rp, argv[0], sizeof rp)) return rp;
#else
    if (realpath(argv[0], rp)) return rp;
#endif
    return argv[0];
}

static void setEnvVar(const char* name, const std::string& value) {
#ifdef _WIN32
    _putenv_s(name, value.c_str());
#else
    setenv(name, value.c_str(), 1);
#endif
}

// A TEST HARNESS's override of a compiled binary's $*EXECUTABLE: with
// RAKUPP_EXE_INTERPRETER naming an interpreter, a program that spawns
// `$*EXECUTABLE` reaches it rather than re-running itself, so a harness can
// run the same program both ways and compare the two (t/exe/parity.raku).
// Read here, where only a compiled binary passes; rakupp itself ignores it.
std::string g_exeInterpreterOverride;

int rakuppRefuseInterpreterEval(int argc, char** argv) {
    if (const char* o = getenv("RAKUPP_EXE_INTERPRETER"); o && *o) g_exeInterpreterOverride = o;
    std::string me = selfPath(argc, argv);
    // The messages below deliberately do NOT name argv[0]. They are read by
    // tools/slim-diff.raku, which compares two builds of the same program
    // byte-for-byte, and those two builds differ only in their filename — so
    // naming it made every $*EXECUTABLE-spawning program report a spurious
    // "stderr differs (640 vs 640 chars)". The reader already knows what they
    // ran; a fixed prefix says everything the path would.

    // The variable is `<self> <total> <realpath>`: how many copies of THIS
    // binary are already above us, and how many rakupp-compiled binaries of any
    // kind are. The second number exists because the first can be defeated —
    // binary A spawning B spawning A resets A's count every time B rewrites the
    // path — and two programs calling each other is as unbounded as one calling
    // itself. Keying only on the path would have left that open.
    int depth = 0, total = 0;
    if (const char* prev = getenv(kReentryVar)) {
        std::string p = prev;
        size_t s1 = p.find(' ');
        size_t s2 = s1 == std::string::npos ? std::string::npos : p.find(' ', s1 + 1);
        if (s2 != std::string::npos) {
            total = std::atoi(p.substr(s1 + 1, s2 - s1 - 1).c_str());
            if (!me.empty() && p.substr(s2 + 1) == me)
                depth = std::atoi(p.substr(0, s1).c_str());
        }
    }
    // Generous, because a legitimate pipeline of distinct compiled tools could
    // plausibly nest a few deep; a runaway passes it in well under a second.
    const int kMaxTotal = 8;

    const char* allow = getenv("RAKUPP_ALLOW_SELF_EXEC");
    bool selfExecAllowed = allow && *allow && std::string(allow) != "0";

    if ((depth >= 1 || total >= kMaxTotal) && !selfExecAllowed) {
        std::cerr << "rakupp: refusing to run — this is a compiled binary re-running ITSELF.\n"
                  << "Something spawned $*EXECUTABLE expecting the interpreter. Compiled, that is\n"
                  << "this binary, which carries one program, so the spawn re-runs the program that\n"
                  << "did the spawning: a chain that grows until the machine stops. (One such chain\n"
                  << "reached 2,633 processes and load average 95.)\n"
                  << "If the code means `run $*EXECUTABLE, ...` to reach the Raku interpreter, it must\n"
                  << "name it: that is a different program from this one.\n"
                  << "If this program re-executes itself on purpose, set RAKUPP_ALLOW_SELF_EXEC=1.\n";
        // (the same message covers a ring of DISTINCT compiled binaries calling
        // one another, which the per-binary count alone cannot see)
        return 2;
    }

    if (argc >= 2) {
        std::string a1 = argv[1];
        if (a1 == "-e" || a1 == "--eval") {
            std::cerr << "rakupp: " << a1 << " is the INTERPRETER's flag, and this is a compiled binary.\n"
                      << "It carries one program — the one it was built from — so there is nothing to eval,\n"
                      << "and running it anyway would silently run that embedded program instead of your code.\n"
                      << "To evaluate source, use the interpreter: rakupp " << a1 << " 'CODE'\n";
            return 2;
        }
    }

    // record our own generation for any copy of us we go on to spawn
    if (!me.empty()) {
        setEnvVar(kReentryVar, std::to_string(depth + 1) + " "
                             + std::to_string(total + 1) + " " + me);
    }
    return 0;
}

int rakuppRunBigStack(const std::string& src, std::vector<std::string> args,
                      const std::string& fileName, const std::string& exePath,
                      const std::vector<std::string>& libPaths) {
    return onBigStack([&]() { return rakuppRun(src, std::move(args), fileName, exePath, libPaths); });
}

// Generated `--exe` binaries route their whole main() through this, so native
// programs get the same 1 GiB recursion budget as the interpreter on EVERY
// platform — link-time stack flags only cover macOS (-stack_size, capped at
// 512 MiB on arm64) and Windows (/STACK); Linux has no portable equivalent.
int rakuppMainOnBigStack(int (*body)(void*), void* ctx) {
    return onBigStack([&]() { return body(ctx); });
}

int rakuppRunProgramBigStack(Program& prog, std::vector<std::string> args,
                             const std::string& fileName, const std::string& exePath,
                             const std::string& finish) {
    return onBigStack([&]() { return rakuppRunProgram(prog, std::move(args), fileName, exePath, finish); });
}

}
