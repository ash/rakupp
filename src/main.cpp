#include "AsciiCtype.h"
#include "BuildInfo.h"
#include "Runtime.h"
#include "Profiler.h"
#include "RatNum.h"
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <thread>
#include <cstdint>
#include <cstdio>
#include "Codegen.h"
#include "Jit.h"
#include "Cnp.h"
#include "codegen/Js.h"
#include "codegen/Arduino.h"
#include "codegen/MicroBit.h"
#ifdef _WIN32
#include <io.h>         // _isatty
#include <process.h>
#define getpid _getpid
#else
#include <unistd.h>
#include "ChildSignals.h"
#endif
#include "Lexer.h"
#include "Parser.h"
#include "AstSerial.h"
#include "CompileTime.h"
#include "AotModules.h"
#include "SlimScan.h"
#include "BuiltinRakuSrc.h"
#include "RakuAstClasses.h"
#include "Interpreter.h"
#include "CallCheck.h"
#include "DeclCheck.h"
#include "Lint.h"
#include "Ffi.h"
#include "Fmt.h"
#include "DocLinks.h"
#include "Highlight.h"
#include "Lsp.h"
#include "JupyterKernel.h"
#include "McpServer.h"
#include "Repl.h"
#include "Sandbox.h"
#include "SandboxOs.h"
#include <cstdlib>
#include <cstring>
#include <cctype>
#include <fstream>
#include <filesystem>
#include <functional>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>
#include "Platform.h"
#include "EmbeddedTools.h"
#include <sys/stat.h>
#ifndef _WIN32
#include <dirent.h>
#include <sys/time.h>
#endif
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

using namespace rakupp;

// ---- helpers for the compile modes (--bundle / --aot / --exe) ----------

#ifdef _WIN32
// UTF-8 <-> UTF-16 for the Win32 wide APIs: the narrow (ANSI) functions mangle
// any path character outside the system codepage — e.g. an install under a
// non-Latin user profile — which made the runtime-library probes miss and the
// compile command fail. All path traffic in the compile modes goes wide.
static std::wstring widen(const std::string& utf8) {
    if (utf8.empty()) return L"";
    int n = ::MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, nullptr, 0);
    std::wstring w(n > 0 ? n - 1 : 0, L'\0');
    if (n > 0) ::MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, &w[0], n);
    return w;
}
static std::string narrow(const std::wstring& w) {
    if (w.empty()) return "";
    int n = ::WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string s(n > 0 ? n - 1 : 0, '\0');
    if (n > 0) ::WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, &s[0], n, nullptr, nullptr);
    return s;
}
#endif

// Does a file exist, with the path treated as UTF-8 (wide probe on Windows)?
static bool fileExists(const std::string& path) {
#ifdef _WIN32
    DWORD a = ::GetFileAttributesW(widen(path).c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
#else
    return std::ifstream(path).good();
#endif
}

// Run a compile command with the string treated as UTF-8 end to end.
static int runCommand(const std::string& cmd) {
#ifdef _WIN32
    return ::_wsystem(widen(cmd).c_str());
#else
    return std::system(cmd.c_str());
#endif
}

// Open a file for writing / remove a file, path treated as UTF-8.
static std::ofstream openOut(const std::string& path) {
#ifdef _WIN32
    return std::ofstream(std::filesystem::path(widen(path)));
#else
    return std::ofstream(path);
#endif
}
static void removeFile(const std::string& path) {
#ifdef _WIN32
    ::_wremove(widen(path).c_str());
#else
    std::remove(path.c_str());
#endif
}

// Wrap a string for the shell — single quotes for POSIX shells, double quotes
// for cmd.exe (which has no single-quote syntax).
static std::string shq(const std::string& s) {
#ifdef _WIN32
    std::string out = "\"";
    for (char c : s) { if (c == '"') out += "\"\""; else out += c; }
    out += "\"";
    return out;
#else
    std::string out = "'";
    for (char c : s) { if (c == '\'') out += "'\\''"; else out += c; }
    out += "'";
    return out;
#endif
}

// Does this compiler use MSVC-style options? (cl or clang-cl, by basename)
static bool msvcStyle(const std::string& cxx) {
    std::string b = cxx;
    size_t sl = b.find_last_of("/\\");
    if (sl != std::string::npos) b = b.substr(sl + 1);
    for (auto& ch : b) ch = (char)ascii::tolower((unsigned char)ch);
    if (b.size() > 4 && b.compare(b.size() - 4, 4, ".exe") == 0) b.resize(b.size() - 4);
    return b == "cl" || b == "clang-cl";
}

#ifdef _WIN32
static bool onPathW(const wchar_t* name) {
    wchar_t buf[4096];
    return ::SearchPathW(nullptr, name, L".exe", 4096, buf, nullptr) != 0;
}
static std::string msvcEnvPrefix();
// Is the compiler --exe chose actually there to run? A bare name is looked up
// on PATH; a path is checked as given; `cl` also counts when the vcvars
// bootstrap below can reach it.
static bool compilerFound(const std::string& cxx) {
    if (cxx.find_first_of("/\\") != std::string::npos) return fileExists(cxx);
    if (onPathW(widen(cxx).c_str())) return true;
    return msvcStyle(cxx) && !msvcEnvPrefix().empty();
}
// A compile failed on Windows because the COMPILER was not found: point at the
// likely toolchain mismatch. The runtime archive is toolchain-specific, so the
// MinGW build needs g++ and the MSVC build needs cl — using the wrong build in
// the wrong shell is the usual cause (a MinGW .a handed to cl, or vice versa).
// Only for a compiler that could not run (cmd.exe answers 9009 for an unknown
// command): a compiler that ran and failed has printed its own error, and this
// hint under a link error pointed the reader at the wrong problem (issue #80).
static void winCompilerHint(const std::string& lib, const std::string& cxx, int rc) {
    if (rc != 9009 && compilerFound(cxx)) return;
    bool gnuArchive = lib.size() >= 2 && lib.compare(lib.size() - 2, 2, ".a") == 0;
    if (gnuArchive)
        std::cerr << "(this is the MinGW build: its --exe needs g++ (MSYS2/MinGW-w64) on PATH. "
                     "In a Visual Studio / cl prompt, use the MSVC build instead — or set CXX.)\n";
    else
        std::cerr << "(no working MSVC compiler: open a Developer Command Prompt or install the "
                     "VS Build Tools; or use the MinGW build with g++ on PATH — or set CXX.)\n";
}
#endif

// The native compiler for --exe/--bundle: $CXX wins; otherwise the compiler must
// match the runtime archive we ship, since a static archive is toolchain-specific:
//   rakupp_rt.lib  (MSVC build)  -> cl / clang-cl
//   librakupp_rt.a (MinGW build) -> g++ / clang++   (cl CANNOT link a GNU .a —
//                                   that was the "unrecognized source file type
//                                   …librakupp_rt.a" + LNK2019 failure when --exe
//                                   ran from a VS prompt with cl on PATH.)
// `lib` is the archive path found by findRuntime; its extension picks the family.
// Elsewhere it's always `c++`.
static std::string nativeCxx(const std::string& lib = "") {
    const char* e = std::getenv("CXX");
    if (e && *e) return e;                        // explicit user choice always wins
#ifdef _WIN32
    bool gnuArchive = lib.size() >= 2 && lib.compare(lib.size() - 2, 2, ".a") == 0;
    if (gnuArchive) {                             // MinGW runtime: only a GNU compiler links it
        if (onPathW(L"g++")) return "g++";
        if (onPathW(L"clang++")) return "clang++";
        return "g++";                             // best guess; a clear error if absent
    }
    // MSVC runtime (rakupp_rt.lib), or no archive info yet: prefer cl / clang-cl.
    if (onPathW(L"cl")) return "cl";
    if (onPathW(L"clang-cl")) return "clang-cl";
    if (onPathW(L"g++")) return "g++";            // last resort if no MSVC compiler present
    if (onPathW(L"clang++")) return "clang++";
    return "cl";                                  // vcvars bootstrap below may still find it
#else
    (void)lib; return "c++";
#endif
}

#ifdef _WIN32
// `cl` requested but not on PATH (a plain cmd/PowerShell rather than a
// Developer Command Prompt): locate Visual Studio through vswhere and prefix
// the compile command with vcvars64.bat, so --exe works out of the box on any
// machine with VS or the Build Tools installed.
static std::string msvcEnvPrefix() {
    if (onPathW(L"cl")) return "";
    const char* pf = std::getenv("ProgramFiles(x86)");
    std::string vswhere = std::string(pf ? pf : "C:\\Program Files (x86)") +
                          "\\Microsoft Visual Studio\\Installer\\vswhere.exe";
    if (!fileExists(vswhere)) return "";
    std::string q = shq(vswhere) +
        " -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64"
        " -property installationPath";
    FILE* p = ::_wpopen(widen(q).c_str(), L"r");
    if (!p) return "";
    char line[1024]; std::string vs;
    if (fgets(line, sizeof line, p)) {
        vs = line;
        while (!vs.empty() && (vs.back() == '\n' || vs.back() == '\r')) vs.pop_back();
    }
    ::_pclose(p);
    if (vs.empty()) return "";
    std::string vcvars = vs + "\\VC\\Auxiliary\\Build\\vcvars64.bat";
    if (!fileExists(vcvars)) return "";
    return "call " + shq(vcvars) + " >nul 2>&1 && ";
}
#endif

// CMake defines this from project(VERSION …); the fallback keeps ad-hoc
// compiles of this file honest rather than lying with a real-looking number.
#ifndef RAKUPP_VERSION
#define RAKUPP_VERSION "0.0.0"
#endif

// --slim: how much of itself a compiled binary keeps (docs/dev/plans/SLIM-PLAN.md).
//
// P0 ships the LEVELS, and `safe` becomes the default with no flag: the
// linker drops unreferenced sections and local symbols leave the symbol table.
// That removes no Raku feature and runs no analysis — there is nothing for a
// user to weigh, which is the bar for being a default. Measured on `say
// "Hello"`: 9.86 MB → 8.09 MB. The escapes are `--slim=none` (the old output,
// bit for bit) and `--slim=+symbols` (dead-strip but keep the symbol table,
// for a crash report worth reading).
//
// P3 shipped the EXPLICIT half of the feature grammar: `-feature` swaps that
// feature's real archive for its stub in librakupp_stubs.a, so the tables (or
// the parser) stay out of the binary and the operations that needed them
// throw X::Feature::NotBuilt. `+feature` re-keeps one; `all` is the four as a
// group, `unicode` the three Unicode features, and a named feature beats a
// group — `-all,+eval` is "cut everything except eval".
//
// P4 ships the SCAN and the levels above `safe`: `auto` (what bare `--slim`
// means, and what any level-less SPEC implies) cuts only what the scan PROVES
// no site can reach, and keeps everything — saying so on stderr — when the
// program contains a construct that can run code the scan never saw. `max`
// cuts by the same static evidence but ignores those triggers: unsound by
// design, and a wrong cut throws X::Feature::NotBuilt at run time rather
// than crash or lie. Explicit ±feature beats either level's conclusion.
// Every conflict is an error: two levels, the same name with both signs,
// `none` with any override — SLIM-PLAN's rule is that a wrong ask is loud,
// never last-wins.
enum class SlimLevel { None, Safe, Auto, Max };
// P5: the introspection directives. At most one per SPEC; `help` must stand
// alone. `list`/`why:` analyse without compiling; `verify` compiles twice.
enum class SlimDirective { None, Help, List, Why, Verify };
struct SlimSpec {
    SlimLevel level = SlimLevel::Safe;
    bool deadStrip = true;   // level ≥ safe: unreferenced sections dropped at link
    bool stripSyms = true;   // …and local symbols left out of the symbol table
    int  featSign[4] = {0, 0, 0, 0};             // explicit ± per feature (0 = unsaid)
    bool cut[4] = {false, false, false, false};  // the decision; the scan adds to it
    SlimDirective directive = SlimDirective::None;
    std::string whyFeat;                         // why:FEAT — which feature to explain
};
static SlimSpec g_slim;                 // default = level `safe`, nothing cut
static bool g_slimScanned = false;      // applySlimScan ran, so g_slimBuiltinTags is this program's
static std::set<std::string> g_slimBuiltinTags; // …the builtin Raku it names (SlimScanResult::builtinTags)
static bool g_standalone = false;       // --standalone: an unembeddable module is a build ERROR (MODULES-PLAN B2)
// --static: link the C++ runtime INTO the compiled binary where the platform
// has one to link — libstdc++/libgcc on Linux, the whole MinGW runtime on
// Windows. Opt-in: the default output links the system C++ library, which is
// what every other compiled program on the machine does, and which a machine
// without that library's version cannot run (issue #82). The C library is
// never static: glibc's dlopen and NSS need the shared copy, and NativeCall
// needs dlopen. What each platform's output needs is tabulated in
// docs/guide/COMPILERS.md.
static bool g_static = false;
// -q / --quiet — ONE option, accepted by every mode (issue #50). It drops the
// lines a mode prints about its own progress or success: `Compiled …`,
// `Syntax OK`, the lint summary, the REPL banner, the installer's `already
// installed:`. It never drops a mode's PRODUCT (a program's output, lint
// findings, the AST, `install --list`), a warning, or an error — a quiet run
// that succeeds prints nothing, one that fails prints what it always did.
// A mode with nothing informational to say accepts the flag and changes
// nothing, the way -l does.
static bool g_quiet = false;

// What the program's compile-time code came to (#190): computed ONCE per
// build, at the dispatch, because it runs the program's BEGIN blocks — and a
// build may compile twice (--slim=verify) or fall back from one mode to
// another. Each mode substitutes it in the tree it compiles.
static rakupp::CtTable g_ct;

// --jit[=SPEC] and --cnp[=SPEC] — the two tier-up backends. BOTH ARE WORK IN
// PROGRESS and both spellings are provisional: they are one feature kept behind
// two flags only so that each backend can be measured against the interpreter on
// its own, and the expectation is that --cnp becomes the default and --jit is
// removed. Nothing outside this file should grow a dependency on either name.
// (docs/dev/plans/JIT-PLAN.md, docs/dev/plans/CNP-PLAN.md). They share one
// Options and one harness; the last of the two flags on the command line picks
// the backend. Both OFF unless asked
// for. Like -q it is ONE option accepted by every mode and position-
// independently, but it is only ACTED on where a program is interpreted: the
// compile modes and the source tools never tier-walk anything, so they parse it
// and ignore it. `g_jitAsked` keeps "the user typed --jit" apart from "the spec
// turned it on", so `--jit=off` is not mistaken for silence.
static rakupp::jit::Options g_jitOpt;
static bool g_jitAsked = false;
// Whether stdout is a terminal rather than a pipe, a file or a CI log. A line
// written only when this is true is addressed to the person reading it, and
// cannot change what a script captures.
static bool stdoutIsTty() {
#ifdef _WIN32
    return ::_isatty(::_fileno(stdout)) != 0;
#else
    return ::isatty(1) != 0;
#endif
}
// `rakupp install` / `rakupp doc`: the sub-program's name as it appears in argv
// after the rewrite, and the source the binary carries for it. Both are cleared
// the moment the argument scan consumes them.
static std::string g_embeddedTool;
static std::string g_embeddedSrc;

// MODULES-PLAN B1: every compile mode says what it embedded and — one line
// each, with the reason — what it could NOT. B2: under --standalone the
// skips are fatal. B5: the native libraries the binary will still dlopen
// are named; they cannot be embedded and must not be hidden.
// Returns false when --standalone must fail the build.
// -q keeps the skips and the natives: both say the binary will need the
// disk, which is a caveat about the product, not narration.
static bool reportModuleEmbedding(const char* mode,
                                  const std::vector<rakupp::BundledModule>& mods,
                                  const std::vector<rakupp::ModuleSkip>& skips,
                                  const std::set<std::string>& natives) {
    if (!mods.empty() && !g_quiet) {
        std::cerr << mode << ": embedded " << mods.size() << " module"
                  << (mods.size() == 1 ? "" : "s") << ":";
        for (auto& m : mods) std::cerr << " " << m.name;
        std::cerr << "\n";
        // B3: the resource files that travelled with them. Reported because a
        // binary carrying resources is a different product from one that will
        // look for them on disk, and B1's contract is to say which this is.
        size_t nres = 0;
        for (auto& m : mods) nres += m.resources.size();
        if (nres) {
            std::cerr << mode << ": embedded " << nres << " resource file"
                      << (nres == 1 ? "" : "s") << ":";
            for (auto& m : mods)
                for (auto& r : m.resources) std::cerr << " " << r.key;
            std::cerr << "\n";
        }
    }
    bool missing = false;
    for (auto& s : skips) {
        std::cerr << mode << ": not embedded: " << s.name << " — " << s.reason
                  << (g_standalone ? "" : " (the binary will need the disk at run time)") << "\n";
        missing |= s.reason == "not found on the module search path";
    }
    // DEPS-PLAN: a module nobody has can be fetched while compiling
    if (missing && !g_depsFetch && g_depsHints)
        std::cerr << mode << ": to install what is missing first and embed it: "
                  << g_depsCmd << " --auto " << mode << " "
                  << (g_depsProgram.empty() || g_depsProgram == "-e" ? std::string("-e '…'") : g_depsProgram)
                  << " -o OUT\n";
    if (!natives.empty()) {
        std::cerr << mode << ": native libraries the binary will dlopen at run time:";
        for (auto& n : natives) std::cerr << " " << n;
        std::cerr << "\n";
    }
    if (g_standalone && !skips.empty()) {
        std::cerr << mode << ": --standalone: the modules above cannot be embedded — refusing to build a binary that needs the disk\n";
        return false;
    }
    return true;
}
static bool     g_slimExplicit = false; // a --slim flag was given (mode validation)

// The cuttable features and their archives, index-aligned with SlimSpec::cut.
// The names are the user-facing grammar; the archives are what findRuntimeSet
// swaps. `eval` is index 3 — compileToExe checks it by name kSlimEval.
static const char* kSlimFeatures[4] = {"unicode-names", "unicode-collation",
                                       "unicode-props", "eval"};
static const char* kSlimArchives[4] = {"ucd_names", "ucd_coll", "ucd_props", "parse"};
static const int   kSlimEval = 3;
static const char* kSlimValid =
    "none, safe, auto, max, +symbols, and ±feature of: unicode-names, "
    "unicode-collation, unicode-props, eval, unicode, all";

static bool slimScans() {
    return g_slim.level == SlimLevel::Auto || g_slim.level == SlimLevel::Max;
}

// Parse a --slim SPEC into g_slim. Returns "" on success, else the error text.
// Grammar: at most one level (`none` | `safe` | `auto` | `max`), `±symbols`,
// `±feature` with the groups `unicode` and `all`. A SPEC that names no level
// means `auto` — so bare `--slim` is the button, and `--slim=+eval` is
// "automatic pruning, but keep eval". Conflicts are errors that name the
// valid alternatives.
static std::string parseSlimSpec(const std::string& spec) {
    SlimSpec out;
    bool haveLevel = false, levelNone = false, anyOverride = false;
    int symSign = 0, allSign = 0, uniSign = 0;   // ±symbols / ±all / ±unicode
    int featSign[4] = {0, 0, 0, 0};              // ±feature, by kSlimFeatures index
    size_t pos = 0;
    while (pos <= spec.size()) {
        size_t comma = spec.find(',', pos);
        std::string tok = spec.substr(pos, comma == std::string::npos ? std::string::npos
                                                                      : comma - pos);
        pos = comma == std::string::npos ? spec.size() + 1 : comma + 1;
        if (tok.empty()) continue;
        if (tok == "help" || tok == "list" || tok == "verify" || tok.rfind("why:", 0) == 0) {
            if (out.directive != SlimDirective::None)
                return "--slim takes one directive at a time (got '" + tok + "' after another)";
            if (tok == "help") out.directive = SlimDirective::Help;
            else if (tok == "list") out.directive = SlimDirective::List;
            else if (tok == "verify") out.directive = SlimDirective::Verify;
            else {
                out.directive = SlimDirective::Why;
                out.whyFeat = tok.substr(4);
                bool known = false;
                for (int i = 0; i < 4; i++) if (out.whyFeat == kSlimFeatures[i]) known = true;
                if (!known)
                    return "--slim=why: takes a feature name (unicode-names, "
                           "unicode-collation, unicode-props, eval); got '" + out.whyFeat + "'";
            }
            continue;
        }
        if (tok == "none" || tok == "safe" || tok == "auto" || tok == "max") {
            if (haveLevel) return "--slim takes at most one level (got a second: '" + tok + "')";
            haveLevel = true;
            if (tok == "none") { levelNone = true; out.level = SlimLevel::None;
                                 out.deadStrip = out.stripSyms = false; }
            else if (tok == "safe") out.level = SlimLevel::Safe;
            else if (tok == "auto") out.level = SlimLevel::Auto;
            else out.level = SlimLevel::Max;
            continue;
        }
        if (tok[0] == '+' || tok[0] == '-') {
            int sign = tok[0] == '+' ? 1 : -1;
            std::string name = tok.substr(1);
            int* slot = nullptr;
            if (name == "symbols") slot = &symSign;
            else if (name == "all") slot = &allSign;
            else if (name == "unicode") slot = &uniSign;
            else
                for (int i = 0; i < 4; i++)
                    if (name == kSlimFeatures[i]) { slot = &featSign[i]; break; }
            if (!slot)
                return "Unknown --slim feature '" + name + "' (available: " + kSlimValid + ")";
            if (*slot && *slot != sign)
                return "--slim got both +" + name + " and -" + name + " — pick one";
            *slot = sign;
            anyOverride = true;
            continue;
        }
        return "Unknown --slim token '" + tok + "' (available: " + std::string(kSlimValid) + ")";
    }
    if (levelNone && anyOverride)
        return "--slim=none already keeps everything; combining it with a ±symbols "
               "or ±feature override is a conflict, not a refinement";
    if (out.directive == SlimDirective::Help && (haveLevel || anyOverride))
        return "--slim=help stands alone (it documents the whole grammar)";
    // A SPEC that names no level means `auto` — including the empty SPEC
    // (bare `--slim`). `safe` with overrides stays explicit-only, no scan.
    if (!haveLevel) out.level = SlimLevel::Auto;
    if (symSign) out.stripSyms = symSign < 0;
    // Group resolution, most specific wins: a named feature beats `unicode`
    // beats `all` (so `-all,+eval` cuts three, and `-all,+unicode` cuts
    // exactly eval). The resolved sign is remembered: under auto/max an
    // explicit ± also beats whatever the scan concludes.
    for (int i = 0; i < 4; i++) {
        int g = (i < 3 && uniSign) ? uniSign : allSign;
        out.featSign[i] = featSign[i] ? featSign[i] : g;
        out.cut[i] = out.featSign[i] < 0;
    }
    g_slim = out;
    return "";
}

static std::string cppstr(const std::string& s);  // defined below (C string literal)

// The marker in front of the embedded manifest. Built by concatenation at run
// time so the contiguous byte sequence exists in COMPILED programs but never
// in rakupp's own binary — otherwise `--exe-info rakupp` would find this very
// string constant and report the scanner's scaffolding as a manifest.
static std::string slimMarker() { return std::string("RAKUPP-EXE-") + "MANIFEST "; }

// The build manifest (SLIM-PLAN P3): appended to every generated translation
// unit, so each compiled binary carries one greppable line saying what it is
// and what was cut — readable with `rakupp --exe-info BIN` (or strings|grep).
// A dynamic initializer keeps it alive: initializer arrays are dead-strip
// roots on every linker we drive (.init_array is KEEP in ELF scripts,
// mod_init_func on ld64, CRT$XCU on MSVC), where plain unreferenced data
// would be exactly what --slim's own dead-strip removes. The initializer
// hands the pointer to an rt function rather than touching a volatile local:
// clang at -O2 elides an unescaped volatile local, initializer and all —
// measured, not hypothetical — but a call into another TU with the address
// as argument is beyond any optimizer's reach.
// A binary with `eval` cut has no parser, so the builtin Raku the runtime
// compiles on first use (BuiltinRakuSrc.h: the Supply combinators,
// Channel.Supply, and IO::CatHandle / IO::Notification when the program names
// them) travels PRE-PARSED: each snippet parsed here as evalString parses it,
// serialized, and registered by the binary's start-up, where evalString finds
// it by its text. One that will not parse or serialize is left out, and its
// first use throws X::Feature::NotBuilt as it did before. Without a scan
// (explicit cuts only), every snippet travels.
static std::string slimPreparsedTU() {
    static std::string memo;
    static bool done = false;
    if (done) return memo;
    done = true;
    std::ostringstream d, c;
    for (size_t i = 0; i < kBuiltinRakuSrcsN; i++) {
        const BuiltinRakuSrc& b = kBuiltinRakuSrcs[i];
        if (b.needs && g_slimScanned && !g_slimBuiltinTags.count(b.needs)) continue;
        std::string blob;
        try {
            const std::string src = b.src;
            Lexer lx(src);
            lx.tolerant_ = true;
            Parser ps(lx.tokenize());
            ps.src_ = &src;
            ps.strictSep_ = true;
            Program p = ps.parseProgram();
            blob = serializeAst(p);
        } catch (...) {
            if (!g_quiet) std::cerr << "--slim: the builtin " << b.name << " does not pre-parse; "
                                       "a binary without `eval` cannot run it\n";
            continue;
        }
        d << "static const unsigned char kPreparsed" << i << "[] = {";
        for (size_t k = 0; k < blob.size(); k++) d << (k ? "," : "") << (unsigned)(unsigned char)blob[k];
        d << "};\n";
        c << "    rakupp::rakuppRegisterPreparsed(" << i << ", reinterpret_cast<const char*>(kPreparsed"
          << i << "), sizeof kPreparsed" << i << ");\n";
    }
    if (c.str().empty()) return memo;
    // size_t spelled as sizeof's own type: the generated file includes no
    // header, and `unsigned long` is 32 bits on 64-bit Windows (issue #80)
    memo = "\n// The builtin Raku, pre-parsed: this binary has no parser (BuiltinRakuSrc.h).\n" + d.str() +
           "namespace rakupp { void rakuppRegisterPreparsed(decltype(sizeof 0), const char*, decltype(sizeof 0)); }\n"
           "namespace { struct RkPreparsed { RkPreparsed() {\n" + c.str() + "} } rk_preparsed; }\n";
    return memo;
}

static std::string slimManifestTU(const char* how) {
    std::string cut;
    for (int i = 0; i < 4; i++)
        if (g_slim.cut[i]) cut += std::string(cut.empty() ? "" : ",") +
                                  "\"" + kSlimFeatures[i] + "\"";
    const char* lvl = g_slim.level == SlimLevel::None ? "none"
                    : g_slim.level == SlimLevel::Safe ? "safe"
                    : g_slim.level == SlimLevel::Auto ? "auto" : "max";
    std::string json = std::string("{\"rakupp\":\"") + RAKUPP_VERSION +
        "\",\"mode\":\"" + how +
        "\",\"slim\":\"" + lvl +
        "\",\"symbols\":\"" + (g_slim.stripSyms ? "stripped" : "kept") +
        "\",\"static\":\"" + (g_static ? "yes" : "no") +
        "\",\"cut\":[" + cut + "]}";
    return "\nextern \"C\" const char rakupp_exe_manifest[] = " +
           cppstr(slimMarker() + json) + ";\n"
           "namespace rakupp { void rakuppKeepManifest(const char*); }\n"
           "namespace { struct RkKeepManifest { RkKeepManifest() {\n"
           "    rakupp::rakuppKeepManifest(rakupp_exe_manifest);\n"
           "} } rk_keep_manifest; }\n" +
           (g_slim.cut[kSlimEval] ? slimPreparsedTU() : std::string());
}

// The ONE place a feature's fate is decided from (spec, scan) — the compile
// path (applySlimScan) and the `list`/`why:` directives both read it, so what
// `list` prints is what a compile does, by construction.
struct SlimDecision {
    bool cut;
    std::string why;        // human-readable reason, in list's column style
};
static void slimDecide(const SlimScanResult& sr, SlimDecision d[4]) {
    bool scans = slimScans();
    bool full  = g_slim.level == SlimLevel::Auto && !sr.triggers.empty();
    for (int i = 0; i < 4; i++) {
        if (g_slim.featSign[i] > 0) { d[i] = {false, std::string("kept by +") + kSlimFeatures[i]}; continue; }
        if (g_slim.featSign[i] < 0) { d[i] = {true,  std::string("cut by -") + kSlimFeatures[i]}; continue; }
        // first recorded use, for the reason column
        std::string firstUse;
        for (const auto& site : sr.sites)
            if (site.feat == i) {
                firstUse = "used: " + site.what;
                if (!site.where.empty()) firstUse += " (module " + site.where + ")";
                else if (site.line)      firstUse += " (line " + std::to_string(site.line) + ")";
                break;
            }
        if (!scans) {
            const char* lvl = g_slim.level == SlimLevel::None ? "none" : "safe";
            d[i] = {false, std::string("level ") + lvl + " keeps everything" +
                           (sr.used[i] ? "; also " + firstUse
                                       : std::string("; bare --slim would cut it"))};
        }
        else if (full)
            d[i] = {false, sr.used[i] ? firstUse
                                      : "kept: a dynamic construct keeps everything (see below)"};
        else if (sr.used[i])
            d[i] = {false, firstUse};
        else
            d[i] = {true, g_slim.level == SlimLevel::Max && !sr.triggers.empty()
                              ? "proven unused (dynamic constructs ignored)"
                              : "proven unused"};
    }
}

// Fold the scan's verdict into g_slim (SLIM-PLAN P4). Under `auto` a trigger
// keeps everything and says so — the program can run code the scan never saw,
// and the default answer to uncertainty is "keep". Under `max` the triggers
// are ignored by design (a wrong cut throws X::Feature::NotBuilt at run
// time), but they are still WORTH a line: the user should know the binary is
// trusting static evidence alone. An explicit ±feature beats both.
static void applySlimScan(const SlimScanResult& sr) {
    bool full = g_slim.level == SlimLevel::Auto && !sr.triggers.empty();
    if (full) {
        std::cerr << "--slim: this program can run code the scan cannot see — keeping every feature.\n";
        size_t show = sr.triggers.size() < 4 ? sr.triggers.size() : 4;
        for (size_t i = 0; i < show; i++)
            std::cerr << "        " << sr.triggers[i] << "\n";
        if (sr.triggers.size() > show)
            std::cerr << "        … and " << (sr.triggers.size() - show) << " more\n";
        std::cerr << "        (--slim=max cuts on static evidence anyway; ±feature overrides either)\n";
    }
    else if (g_slim.level == SlimLevel::Max && !sr.triggers.empty()) {
        std::cerr << "--slim=max: ignoring " << sr.triggers.size()
                  << " dynamic construct(s) the scan cannot see — a feature they need "
                     "at run time will throw X::Feature::NotBuilt.\n";
    }
    SlimDecision d[4];
    slimDecide(sr, d);
    for (int i = 0; i < 4; i++)
        if (d[i].cut) g_slim.cut[i] = true;
    g_slimScanned = true;
    g_slimBuiltinTags = sr.builtinTags;
}

// --exe-info FILE: print the embedded manifest of a rakupp-compiled binary.
// A byte scan, on purpose: it needs no symbol table (--slim strips those), no
// object-format parsing, and works on a binary for another platform.
static int exeInfo(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) { std::cerr << "Cannot read " << path << "\n"; return 5; }
    std::string bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    std::string marker = slimMarker();
    size_t at = bytes.find(marker);
    if (at == std::string::npos) {
        std::cerr << path << ": no build manifest — not a rakupp-compiled "
                  "executable (or one from before v3.14)\n";
        return 1;
    }
    size_t end = bytes.find_first_of(std::string("\0\n", 2), at);   // a .js carries it in a comment line
    std::cout << bytes.substr(at, end == std::string::npos ? std::string::npos : end - at)
              << "\n";
    return 0;
}

// Build the compile-and-link command for a generated source + the runtime
// archive, in the dialect of the chosen compiler. `opt` is the Unix-style
// optimization flag ("-O2", "-O0", …); it is translated for cl.
// Does this program host a native extension? `rakupp-ext-load` is the only
// door in (BuiltinsRegister.cpp), and a program that opens it must NAME it — through
// `&::('rakupp-ext-load')`, the portable spelling EXTENSIONS.md teaches, or as a
// plain call. A text scan is enough to decide a LINK FLAG: a false positive
// costs some bytes, and a false negative is caught at run time by the loader's
// own check, which refuses rather than crashing.
static bool programHostsExtension(const std::string& src) {
    return src.find("rakupp-ext-load") != std::string::npos;
}

// Write the linker's export list for the `rk_*` ABI and answer the flag that
// uses it, or "" where the platform needs none. Mach-O and ELF hide these
// symbols from a dlopen'ed extension unless asked; Windows already carries them
// through RK_API's dllexport, so there is nothing to do there.
static std::string extExportFlag(const std::string& outPath, std::string& listPath) {
#if defined(_WIN32)
    (void)outPath; (void)listPath; return "";
#else
    listPath = outPath + ".rakupp.exports";
    std::ofstream f = openOut(listPath);
    if (!f) { listPath.clear(); return ""; }   // not fatal: the loader still refuses cleanly
  #if defined(__APPLE__)
    f << "_rk_*\n";
    return " -Wl,-exported_symbols_list," + shq(listPath);
  #else
    f << "{ rk_*; };\n";
    return " -Wl,--dynamic-list=" + shq(listPath);
  #endif
#endif
}

// The flags a native compile of generated C++ is made with, ahead of its
// include path — shared with the precompiled header below, which a compiler
// accepts only when it was built with the same ones.
static std::string nativeCflags(const std::string& opt) {
    // -ffp-contract=off: the interpreter rounds every Num operation on its
    // own, and so must the compiled program. Left to itself the compiler
    // fuses `a * b + c` in one expression into a single FMA — the -O F64
    // loop lanes emit exactly that, and `0.1e0 * 10e0 + -1e0` printed
    // 5.55e-17 compiled where Rakudo and the interpreter print 0 (GCC fuses
    // across statements by default, too). Before the level, so an explicit
    // -Ofast keeps meaning fast-math.
    std::string c = " -std=c++17 -ffp-contract=off " + (opt.empty() ? std::string("-O2") : opt) + " -w -pthread";
    // --slim ≥ safe (the default): let the linker see section granularity in
    // the one TU we compile here, and drop what nothing references. The big
    // win is symbol stripping — the runtime archive's reachability is real
    // (SLIM-PLAN measured dead-strip alone at −2%, symbols at −16%) — but
    // dead-strip is free and it is what the later phases' stubs lean on.
    if (g_slim.deadStrip) c += " -ffunction-sections -fdata-sections";
    return c;
}

// ---- the precompiled runtime header (--exe) ---------------------------------
// Every --exe compile starts by parsing Interpreter.h and all it includes:
// about 82,000 lines with the C++ standard library, a third of the time a
// small program takes to compile. The compiler can save that parse and load
// it instead — a precompiled header. clang takes one as a `.pch` named with
// -include-pch; GCC finds an `Interpreter.h.gch` in a directory searched ahead
// of the real headers. It is built on the user's machine (it is tied to the
// exact compiler), once per rakupp build, compiler, flag set and target, in the cache
// (~37 MB with clang); the three most recently used are kept. The compiler's
// own --version is part of the key, so an
// upgraded compiler gets a new header rather than refusing a stale one.
// RAKUPP_NO_PCH=1 compiles without it. Returns the flags to add ("" for none).
static std::string pchFnv(const std::string& s) {
    unsigned long long h = 1469598103934665603ULL;
    for (unsigned char c : s) { h ^= c; h *= 1099511628211ULL; }
    char buf[17];
    std::snprintf(buf, sizeof buf, "%016llx", h);
    return buf;
}
static std::string exePchFlags(const std::string& cxx, const std::string& cflags,
                               const std::string& inc, const std::string& selfExe) {
#ifdef _WIN32
    (void)cxx; (void)cflags; (void)inc; (void)selfExe;
    return "";
#else
    if (const char* e = std::getenv("RAKUPP_NO_PCH"); e && *e && std::string(e) != "0") return "";
    if (msvcStyle(cxx) || inc.empty()) return "";
    std::string version;
    if (FILE* p = ::popen((cxx + " --version 2>&1").c_str(), "r")) {
        char buf[512];
        size_t n;
        while ((n = std::fread(buf, 1, sizeof buf, p)) > 0) version.append(buf, n);
        ::pclose(p);
    }
    const bool clang = version.find("clang") != std::string::npos;
    const bool gcc = !clang && (version.find("Free Software Foundation") != std::string::npos ||
                                version.find("g++") != std::string::npos || version.find("GCC") != std::string::npos);
    if (!clang && !gcc) return "";
    // The target a header is built for is more than the command line names:
    // clang takes the macOS deployment target from MACOSX_DEPLOYMENT_TARGET
    // in the environment too, and a header built for 11.0 is refused by a
    // compile for 13.0 ("PCH file was compiled for the target …", issue #199).
    // The compiler's predefined macros carry the target, the architecture and
    // the minimum OS version wherever they came from, so they join the key.
    std::string macros;
    if (FILE* p = ::popen((cxx + cflags + " -x c++ -E -dM /dev/null 2>&1").c_str(), "r")) {
        char buf[4096];
        size_t n;
        while ((n = std::fread(buf, 1, sizeof buf, p)) > 0) macros.append(buf, n);
        ::pclose(p);
    }
    std::string dir;
    if (const char* d = std::getenv("RAKUPP_PCH_DIR"); d && *d) dir = d;
    else if (const char* x = std::getenv("XDG_CACHE_HOME"); x && *x) dir = std::string(x) + "/rakupp/pch";
    else if (std::string h = platHomeDir(); !h.empty()) dir = h + "/.cache/rakupp/pch";
    else return "";
    // the rakupp build (version, headers, the binary's size and mtime) and the
    // compiler with its flags — the first half names the build, to prune by
    std::string self = std::string(RAKUPP_VERSION) + "|" + inc;
    struct stat st {};
    if (::stat(selfExe.c_str(), &st) == 0)
        self += "|" + std::to_string((long long)st.st_size) + "|" + std::to_string((long long)st.st_mtime);
    const std::string build = pchFnv(self).substr(0, 8);
    const std::string stem = "exe-" + build + "-" + pchFnv(cxx + "|" + version + "|" + cflags + "|" + macros);
    const std::string target = clang ? dir + "/" + stem + ".pch" : dir + "/" + stem + "/Interpreter.h.gch";
    const std::string flags = clang ? " -include-pch " + shq(target) : " -I " + shq(dir + "/" + stem);
    // (a use marks it recent: the pruning below keeps the most recently used)
    if (::stat(target.c_str(), &st) == 0) { ::utimes(target.c_str(), nullptr); return flags; }
    // built under a temporary name and moved into place, so a compile
    // running beside this one sees no header or a whole one
    runCommand("mkdir -p " + shq(clang ? dir : dir + "/" + stem));
    const std::string tmp = target + "." + std::to_string((long long)::getpid()) + ".tmp";
    if (!g_quiet)
        std::cerr << "Precompiling the C++ runtime header for --exe (" << (clang ? "clang" : "GCC")
                  << "): once for this rakupp and compiler, in " << dir << " (RAKUPP_NO_PCH=1 skips it)\n";
    const std::string cmd = cxx + cflags + " -I " + shq(inc) + " -x c++-header " + shq(inc + "/Interpreter.h") +
                            " -o " + shq(tmp) + " >/dev/null 2>&1 && mv -f " + shq(tmp) + " " + shq(target);
    if (runCommand(cmd) != 0 || ::stat(target.c_str(), &st) != 0) {
        removeFile(tmp);
        if (!g_quiet) std::cerr << "(the precompiled header did not build; compiling without it)\n";
        return "";
    }
    // Headers of earlier rakupp builds are not read again — but a machine can
    // hold several rakupp builds in use at once (an installed one and a
    // checkout's), and deleting each other's would rebuild them in turn. So
    // the three most recently used are kept (a compile that uses one touches
    // it) and the rest, the leftovers of builds gone by, are removed.
    if (DIR* h = ::opendir(dir.c_str())) {
        std::vector<std::pair<long long, std::string>> entries;
        while (struct dirent* e = ::readdir(h)) {
            std::string n = e->d_name;
            if (n.rfind("exe-", 0) != 0 || n.find(".tmp") != std::string::npos) continue;
            std::string full = dir + "/" + n;
            // (GCC's entry is a directory: its header inside says when it was used)
            std::string probe = n.size() > 4 && n.compare(n.size() - 4, 4, ".pch") == 0 ? full : full + "/Interpreter.h.gch";
            struct stat es {};
            if (::stat(probe.c_str(), &es) == 0) entries.push_back({(long long)es.st_mtime, full});
        }
        ::closedir(h);
        std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        for (size_t i = 3; i < entries.size(); i++) runCommand("rm -rf " + shq(entries[i].second));
    }
    return flags;
#endif
}

static std::string compileCmd(const std::string& cxx, const std::string& opt,
                              const std::string& inc, const std::string& in,
                              const std::vector<std::string>& libs, const std::string& out,
                              const std::string& extraLink = "", const std::string& pchFlags = "") {
    if (msvcStyle(cxx)) {
        std::string o = opt == "-O0" ? "/Od" : opt == "-O1" ? "/O1" : "/O2";
        // /MT: static CRT, matching the /MT-built runtime archive (mixing
        // /MD stub objects with an /MT library is a link error).
        // /bigobj for the same reason the engine's own build sets it: a large
        // program transpiles to a large TU, and the section cap is per object,
        // not per project. Free to set, so it is not worth waiting for someone
        // to hit C1128 with a big --exe program.
        // (--static asks for nothing more here: /MT is already the static CRT.)
        std::string c = cxx + " /nologo /std:c++17 /EHsc /MT /w /bigobj " + o;
        if (!inc.empty()) c += " /I " + shq(inc);
        c += " " + shq(in);
        // link.exe resolves symbols across libraries iteratively, so the
        // rt<->parse cycle needs no grouping here.
        for (const auto& l : libs) c += " " + shq(l);
        c += " /Fe:" + shq(out) + " ws2_32.lib bcrypt.lib";
        // 256 MiB main-thread stack: Windows defaults to 1 MB, which is under
        // the recursion guard's 2 MiB headroom reserve — the first guarded
        // call in a natively-compiled program threw X::Recursion immediately
        c += " /link /STACK:268435456";
        // --slim ≥ safe: /OPT:REF drops unreferenced COMDATs. It is link.exe's
        // default without /DEBUG, so this is mostly documentation-by-command —
        // but it stays explicit so the two toolchains read the same. Symbol
        // stripping has no MSVC arm: symbols live in a PDB we never emit.
        if (g_slim.deadStrip) c += " /OPT:REF";
#ifdef _WIN32
        c = msvcEnvPrefix() + c; // bootstrap vcvars when cl isn't in this shell
#endif
        return c;
    }
    std::string c = cxx + nativeCflags(opt);
#ifdef __APPLE__
    // ld64's warnings off. Apple only: GNU ld has -w from binutils 2.40
    // (2023), and an older one refuses the whole link over it, so --exe
    // failed on Ubuntu 22.04 (2.38) and RHEL 8 (2.30), inside the glibc floor
    // the Linux archives promise.
    c += " -Wl,-w";
#endif
    // (the precompiled header's flags go first: GCC's is a directory that has
    // to be searched ahead of the real headers)
    c += pchFlags;
    if (!inc.empty()) c += " -I " + shq(inc);
    c += " " + shq(in);
    // rt and parse reference each other (the runtime drives the Parser; the
    // Parser leans on runtime helpers), which a single-pass GNU ld only
    // resolves inside a group. ld64 iterates archives on its own and has no
    // --start-group at all, so macOS takes the plain list.
#ifdef __APPLE__
    for (const auto& l : libs) c += " " + shq(l);
#else
    c += " -Wl,--start-group";
    for (const auto& l : libs) c += " " + shq(l);
    c += " -Wl,--end-group";
#endif
    c += " -o " + shq(out);
#ifdef _WIN32
    c += " -lws2_32 -lbcrypt";        // MinGW: Winsock for sockets, bcrypt for
                                      // the runtime's BCryptGenRandom
    c += " -Wl,--stack,268435456";    // and the same 256 MiB main stack as MSVC
    if (g_slim.deadStrip) c += " -Wl,--gc-sections";
    if (g_slim.stripSyms) c += " -s"; // GNU ld on PE: strip at link
    // --static: libstdc++, libgcc and winpthread go into the exe, as they do
    // into rakupp.exe itself; without it the output needs the three MinGW
    // DLLs beside it or on PATH.
    if (g_static) c += " -static";
#elif defined(__APPLE__)
    // The generated main() runs on the process main thread, whose default 8 MiB
    // stack gives natively-compiled recursion a far smaller budget than the
    // interpreter's 1 GiB big-stack thread. 512 MiB is the arm64 ld cap; the
    // recursion guard reads it via pthread_get_stacksize_np automatically.
    c += " -Wl,-stack_size,0x20000000";
    c += " -liconv";   // the CJK encodings (gb2312, gb18030, windows-932) — iconv is its own library here
    if (g_slim.deadStrip) c += " -Wl,-dead_strip";
    // ld64's -x keeps local symbols out of the output — the same table
    // `strip -x` would remove, without a second process.
    if (g_slim.stripSyms) c += " -Wl,-x";
    // --static has nothing to link here: libc++ is part of the OS and Apple
    // ships no static copy. The output already runs on any macOS at or above
    // the deployment target it was built with.
    if (g_static && !g_quiet)
        std::cerr << "--static: nothing to link statically on macOS (libc++ is part of the OS)\n";
#else
    if (g_slim.deadStrip) c += " -Wl,--gc-sections";
    if (g_slim.stripSyms) c += " -Wl,-s"; // ELF: no symbol table in the output
  #ifdef __linux__
    // -ldl AFTER the archives, because the runtime dlopen()s: FFI libraries,
    // rk_* extensions, NativeCall. glibc 2.34 moved dlopen/dlsym into libc and
    // left libdl.so an empty stub, so on a current distro this changes nothing
    // — but the release's runtime archive asks for glibc 2.18 and up, and on
    // any machine below 2.34 --exe linked with dlopen undefined. The stub keeps the flag
    // valid from 2.34 on, so it is unconditional rather than probed.
    c += " -ldl";
    // --static: the same two flags the Linux release links rakupp itself
    // with. The output then needs only glibc: the runtime archive's floor, or
    // the versions the glibc of the machine that ran --exe binds, if newer.
    if (g_static) c += " -static-libstdc++ -static-libgcc";
  #else
    if (g_static && !g_quiet)
        std::cerr << "--static: no static C++ runtime link on this platform; the output links the system one\n";
  #endif
#endif
    c += extraLink;   // the rk_* export list, when this program hosts an extension
    return c;
}

// On Windows the produced binary must carry .exe (cl's /Fe would add it anyway,
// leaving our messages and default-output logic out of sync).
static void ensureExeSuffix(std::string& outPath) {
#ifdef _WIN32
    if (outPath.size() < 4 || outPath.compare(outPath.size() - 4, 4, ".exe") != 0)
        outPath += ".exe";
#endif
    (void)outPath;
}

// An output path naming an existing directory (say `-o t` beside the t/ test
// tree) can never take the binary; caught here it earns a plain message where
// the linker would only say "Is a directory".
static bool outIsDirectory(const std::string& outPath) {
    struct stat st;
    return stat(outPath.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

// Emit a C++ string literal for `s` (used for the embedded program name).
static std::string cppstr(const std::string& s) {
    std::string out = "\"";
    for (unsigned char c : s) {
        if (c == '\\' || c == '"') { out += '\\'; out += (char)c; }
        else if (c == '\n') out += "\\n";
        else if (c < 0x20) { char b[8]; snprintf(b, sizeof b, "\\x%02x", c); out += b; }
        else out += (char)c;
    }
    out += "\"";
    return out;
}

static std::string dirOf(const std::string& path) {
    auto p = path.find_last_of("/\\"); // Windows binaries report backslashed paths
    return p == std::string::npos ? "." : path.substr(0, p);
}
static std::string baseOf(const std::string& path) {
    auto p = path.find_last_of("/\\");
    return p == std::string::npos ? path : path.substr(p + 1);
}

// The absolute path of *this* rakupp binary. argv[0] is unreliable — when rakupp
// is on $PATH it is just "rakupp", so the compile modes couldn't find their
// runtime library. Resolve the real executable: OS-specific first, then argv[0]
// (as a path, or searched on $PATH), so `--exe` works from any directory.
static std::string selfExePath(const char* argv0) {
    char buf[4096], rp[4096];
#if defined(_WIN32)
    wchar_t wbuf[4096];
    DWORD wn = ::GetModuleFileNameW(nullptr, wbuf, 4096); // wide: survives non-ANSI install paths
    if (wn > 0 && wn < 4096) return narrow(wbuf);
    (void)buf;
#elif defined(__APPLE__)
    uint32_t sz = sizeof(buf);
    if (_NSGetExecutablePath(buf, &sz) == 0 && realpath(buf, rp)) return rp;
#else
    ssize_t n = ::readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n > 0) { buf[n] = '\0'; return buf; }
#endif
    if (argv0 && *argv0) {
        if (std::strchr(argv0, '/')) { if (realpath(argv0, rp)) return rp; return argv0; }
        if (const char* path = std::getenv("PATH")) {           // bare name: search $PATH
            std::string p(path);
            for (size_t s = 0; s <= p.size(); ) {
                size_t e = p.find(':', s);
                std::string d = p.substr(s, e == std::string::npos ? std::string::npos : e - s);
                if (!d.empty()) {
                    std::string cand = d + "/" + argv0;
                    if (::access(cand.c_str(), X_OK) == 0) { if (realpath(cand.c_str(), rp)) return rp; return cand; }
                }
                if (e == std::string::npos) break;
                s = e + 1;
            }
        }
    }
    return argv0 && *argv0 ? argv0 : "rakupp";
}

// Locate the runtime static library and its headers relative to the binary,
// trying: $RAKUPP_HOME, the build tree (lib beside the binary, headers in
// ../src), and an installed prefix (bin/ + lib/ + include/rakupp). Returns the
// first that has the library; `lib` is set to the best guess for error messages.
static bool findRuntime(const std::string& selfExe, std::string& lib, std::string& inc) {
    std::string d = dirOf(selfExe);
    std::vector<std::pair<std::string, std::string>> dirs;
    if (const char* home = std::getenv("RAKUPP_HOME"))
        dirs.push_back({std::string(home) + "/lib", std::string(home) + "/include/rakupp"});
    dirs.push_back({d, d + "/../src"});                    // build tree (MSVC: Release/ beside the exe)
    dirs.push_back({d + "/../lib", d + "/../include/rakupp"}); // installed prefix (bin/ + lib/)
    dirs.push_back({d + "/lib", d + "/include/rakupp"});   // exe at the package ROOT, lib/ beside it
    // the archive is librakupp_rt.a (Unix toolchains) or rakupp_rt.lib (MSVC) —
    // accept whichever is present (github issue #1)
    for (auto& c : dirs)
        for (const char* nm : {"/librakupp_rt.a", "/rakupp_rt.lib"})
            if (fileExists(c.first + nm)) {
                lib = c.first + nm;
                // validate the header guess — multi-config generators (MSVC)
                // put the exe in build\Release\, one level deeper than the
                // single-config layouts the pairs above assume
                inc = c.second;
                if (!fileExists(inc + "/Interpreter.h"))
                    for (const std::string cand : {d + "/../../src", d + "/../include/rakupp",
                                                   d + "/include/rakupp", d + "/../src"})
                        if (fileExists(cand + "/Interpreter.h")) { inc = cand; break; }
                return true;
            }
    // not found: report EVERY probed path, so a failure diagnoses itself
    lib.clear();
    for (auto& c : dirs)
        for (const char* nm : {"/librakupp_rt.a", "/rakupp_rt.lib"})
            lib += (lib.empty() ? "" : "\n                 ") + c.first + nm;
    return false;
}

// The runtime is a SET of archives since the SLIM split (SLIM-PLAN P2): the
// core plus the four feature groups. `rtLib` is the core archive findRuntime()
// located; the rest ship beside it with the same prefix/extension family.
// On a missing member this fails with the member's expected path, in
// findRuntime()'s own error style, so a half-copied installation diagnoses
// itself rather than surfacing as an undefined ucd:: symbol from the linker.
//
// P3: a feature cut by --slim drops its real archive from the line, and the
// stub archive is appended once, LAST — every linker we drive resolves in
// scan order (ld64 and link.exe lazily, GNU ld within the group), so a real
// archive always beats its stub, and only the cut features' symbols fall
// through to the throwing doubles. Only what THIS link needs is checked: a
// missing archive the link would not touch is a fact, not an error.
static bool findRuntimeSet(const std::string& rtLib, std::vector<std::string>& libs,
                           std::string& missing) {
    libs.clear();
    bool msvcFamily = rtLib.size() >= 4 &&
                      rtLib.compare(rtLib.size() - 4, 4, ".lib") == 0;
    std::string dir = dirOf(rtLib);
    auto member = [&](const std::string& f) {
        return dir + (msvcFamily ? "/rakupp_" + f + ".lib" : "/librakupp_" + f + ".a");
    };
    libs.push_back(rtLib);
    bool anyCut = false;
    for (int i = 0; i < 4; i++) {
        if (g_slim.cut[i]) { anyCut = true; continue; }
        std::string p = member(kSlimArchives[i]);
        if (!fileExists(p)) { missing = p; return false; }
        libs.push_back(p);
    }
    if (anyCut) {
        std::string p = member("stubs");
        if (!fileExists(p)) { missing = p; return false; }
        libs.push_back(p);
    }
    return true;
}

// Default output path for a compiled program: the source name minus a Raku
// extension, or `a.out` for `-e` code.
static std::string defaultOut(const std::string& srcName) {
    if (srcName == "-e") return "a.out";
    if (programUrl(srcName)) {   // a fetched program compiles to its file's name, here
        std::string path = srcName.substr(0, srcName.find_first_of("?#"));
        std::string base = path.substr(path.rfind('/') + 1);
        return base.empty() ? "a.out" : defaultOut(base);
    }
    for (const char* ext : {".rakumod", ".raku", ".p6", ".pl6"}) {
        size_t n = std::string(ext).size();
        if (srcName.size() > n && srcName.compare(srcName.size() - n, n, ext) == 0)
            return srcName.substr(0, srcName.size() - n);
    }
    return srcName + ".out";
}

// Native bodies for the routines of the modules an `--exe` binary embeds
// (AotModules.h). Each module's blob is read back into the very AST the binary
// will load, so the walk that numbers its routines here is the walk the loader
// repeats. A routine the emitter declines keeps its interpreted body; so does
// every routine of a module whose AST cannot be read back. RAKUPP_NO_AOT=1
// leaves them all interpreted, here and in a binary at run time.
struct AotRoutine {
    size_t mod; int index; std::string name, fn, code; bool dropped = false;
    int line = 0; bool method = false;
    std::vector<int> delegated;   // lines of the statements its body hands to the interpreter
};
struct AotSkipped { size_t mod; int index; std::string name; int line; bool method; std::string why; };
struct ModuleAot {
    std::vector<AotRoutine> routines;   // the ones the emitter compiled
    std::vector<AotSkipped> skipped;    // …and the ones it declined, with the reason
    int total = 0;                      // …out of this many
    bool disabled = false;              // RAKUPP_NO_AOT=1 at compile time
    // A bundled program's own routines ride along as the module kMainAotKey;
    // this is the fingerprint of the tree they were compiled from (attachMainAot)
    uint64_t mainFp = 0;
    int live() const { int n = 0; for (auto& r : routines) n += !r.dropped; return n; }
};
// The program as a bundled binary will parse it when it runs (Runtime.cpp's
// rakuppRunOn): the same lexer and parser settings and the name it will run
// under, so that the two trees serialize alike and attachMainAot takes the
// bodies compiled from this one. (A localized program is rewritten at run
// time only; its trees differ, and it runs interpreted.)
static bool parseAsBundled(const std::string& src, const std::string& runName,
                           const std::vector<std::string>& libPaths, Program& out) {
    try {
        Lexer lexer(src);
        lexer.tolerant_ = true;
        auto tokens = lexer.tokenize();
        Parser parser(std::move(tokens));
        parser.declPod_ = lexer.declPod_;
        parser.leadPod_ = lexer.leadPod_;
        parser.libPaths_ = effectiveSearchPath(libPaths);   // a `use`d module's operators, as embedded
        parser.srcFile_ = runName;
        parser.src_ = &src;
        if (const char* rl = std::getenv("RAKULIB"))
            for (auto& d : splitSearchPath(rl)) parser.libPaths_.push_back(d);
        out = parser.parseProgram();
        return true;
    } catch (...) {
        return false;
    }
}
static bool aotEnvOn(const char* name) { const char* e = std::getenv(name); return e && *e && *e != '0'; }
// RAKUPP_AOT_FAULT_CXX=NAME[,NAME…] (test-only, t/aot/): the native body of each
// routine so named gets a line the C++ compiler rejects, to prove that a body
// which does not compile costs that routine alone.
static bool aotFaultCxx(const std::string& name) {
    const char* e = std::getenv("RAKUPP_AOT_FAULT_CXX");
    if (!e || !*e) return false;
    std::string list = std::string(",") + e + ",";
    return list.find("," + name + ",") != std::string::npos;
}
// RAKUPP_AOT_REPORT=FILE: what became of every module routine, written once the
// binary is built — one tab-separated row per routine, then one per statement a
// native body hands to the interpreter. t/aot/run.raku checks the `#aot:`
// annotations of its cases against it.
//   routine    MODULE  LINE  sub|method NAME  native
//   routine    MODULE  LINE  sub|method NAME  interpreted  REASON
//   delegated  MODULE  LINE  sub|method NAME
static void writeAotReport(const ModuleAot& a, const std::vector<BundledModule>& mods, int rc) {
    const char* path = std::getenv("RAKUPP_AOT_REPORT");
    if (!path || !*path) return;
    std::ofstream o(path, std::ios::binary);
    if (!o) { std::cerr << "RAKUPP_AOT_REPORT: cannot write " << path << "\n"; return; }
    o << "# rakupp --exe module routine report\n";
    if (a.disabled) { o << "disabled\tRAKUPP_NO_AOT\n"; return; }
    if (rc != 0) o << "failed\tcompiler exit " << rc << "\n";
    struct Row { size_t mod; int index; std::string text; };
    std::vector<Row> rows;
    auto who = [&](size_t mod, int line, bool method, const std::string& name) {
        return mods[mod].name + "\t" + std::to_string(line) + "\t" + (method ? "method " : "sub ") + name;
    };
    for (auto& r : a.routines) {
        std::string t = "routine\t" + who(r.mod, r.line, r.method, r.name) +
                        (r.dropped ? "\tinterpreted\tits native body did not compile\n" : "\tnative\n");
        if (!r.dropped)
            for (int ln : r.delegated) t += "delegated\t" + who(r.mod, ln, r.method, r.name) + "\n";
        rows.push_back({r.mod, r.index, t});
    }
    for (auto& s : a.skipped)
        rows.push_back({s.mod, s.index, "routine\t" + who(s.mod, s.line, s.method, s.name) + "\tinterpreted\t" + s.why + "\n"});
    std::sort(rows.begin(), rows.end(), [](const Row& x, const Row& y) {
        return x.mod != y.mod ? x.mod < y.mod : x.index < y.index;
    });
    for (auto& r : rows) o << r.text;
}
static std::string aotStrLit(const std::string& v) {
    std::string o = "\"";
    for (unsigned char ch : v) {
        if (ch == '\\' || ch == '"') { o += '\\'; o += (char)ch; }
        else if (ch < 0x20 || ch >= 0x7f) { char b[8]; std::snprintf(b, sizeof b, "\\%03o", ch); o += b; }
        else o += (char)ch;
    }
    return o + "\"";
}
static ModuleAot buildModuleAot(const std::vector<BundledModule>& mods,
                                const std::set<std::string>& exports, bool optimize = false) {
    ModuleAot r;
    if (aotEnvOn("RAKUPP_NO_AOT")) { r.disabled = true; return r; }
    const bool verbose = aotEnvOn("RAKUPP_AOT_VERBOSE");
    // every module's AST, read back once: the routines that write back through
    // a parameter are a property of the whole graph (a call can reach any of them)
    std::vector<std::unique_ptr<Program>> progs(mods.size());
    AotNames rw;
    for (size_t mi = 0; mi < mods.size(); mi++) {
        auto p = std::make_unique<Program>();
        try { deserializeAst(mods[mi].blob, *p); } catch (...) { continue; }
        std::function<void(std::vector<StmtPtr>&)> types = [&](std::vector<StmtPtr>& ss) {
            for (auto& st : ss)
                if (st && st->kind == NK::ClassDecl) {
                    auto* cd = static_cast<ClassDecl*>(st.get());
                    if (!cd->name.empty()) {
                        rw.types.insert(cd->name);
                        size_t c = cd->name.rfind("::");
                        if (c != std::string::npos) rw.types.insert(cd->name.substr(c + 2));
                    }
                    types(cd->body);
                }
        };
        types(p->stmts);
        for (const std::string& n : declaredOperatorNames(*p)) rw.ops.insert(n);
        forEachAotRoutine(*p, [&](SubDecl* sd) {
            for (auto& pa : sd->params) {
                if (pa.named) continue;
                const bool sigilless = !pa.name.empty() && !std::strchr("$@%&", pa.name[0]);
                if (pa.isRw || pa.isRaw || sigilless) {
                    (sd->isMethod ? rw.rwMethods : rw.rwSubs).insert(sd->name);
                    break;
                }
            }
        });
        progs[mi] = std::move(p);
    }
    for (const std::string& n : exports)
        if (n.rfind("infix:<", 0) == 0 || n.rfind("prefix:<", 0) == 0 || n.rfind("postfix:<", 0) == 0) rw.ops.insert(n);
    for (size_t mi = 0; mi < mods.size(); mi++) {
        if (!progs[mi] || mods[mi].interpretOnly) continue;   // a builtin's fallback stays interpreted
        Program& prog = *progs[mi];
        std::vector<SubDecl*> routines;
        forEachAotRoutine(prog, [&](SubDecl* sd) { routines.push_back(sd); });
        AotNames names = rw;
        names.callEnv = exports;
        names.nativeArrays = nativeArrayNames(prog);
        names.whereScalars = whereScalarNames(prog);
        names.subsets = inlineSubsets(prog);
        // (#307) a `use` of an embedded module that exports through `sub EXPORT`
        for (auto& st : prog.stmts)
            if (st && st->kind == NK::UseStmt)
                for (auto& m : mods)
                    if (m.name == static_cast<UseStmt*>(st.get())->module && m.src.find("sub EXPORT") != std::string::npos)
                        names.dynImports = true;
        for (SubDecl* sd : routines) if (!sd->isMethod && !sd->name.empty()) names.callEnv.insert(sd->name);
        for (size_t k = 0; k < routines.size(); k++) {
            const std::string fn = "__aot" + std::to_string(mi) + "_" + std::to_string(k);
            r.total++;
            SubDecl* sd = routines[k];
            try {
                std::vector<int> delegated;
                std::string code = transpileModuleRoutine(sd, fn, names, &delegated, optimize);
                if (aotFaultCxx(sd->name)) {   // after the function's opening line, inside its `// aot:` region
                    size_t nl = code.find('\n', code.find("static bool " + fn + "("));
                    if (nl != std::string::npos) code.insert(nl + 1, "    rakupp_aot_injected_fault();\n");
                }
                r.routines.push_back({mi, (int)k, sd->name, fn, std::move(code), false, sd->line, sd->isMethod,
                                      std::move(delegated)});
            } catch (const CodegenError& e) {
                r.skipped.push_back({mi, (int)k, sd->name, sd->line, sd->isMethod, e.msg});
                if (verbose)
                    std::cerr << "--exe: " << mods[mi].name << " " << (routines[k]->isMethod ? "method " : "sub ")
                              << routines[k]->name << " stays interpreted: " << e.msg << "\n";
            }
        }
    }
    return r;
}
// The declarations and the startup registrations for the routines not dropped.
// Each routine's code opens with a `// aot:FN` marker line, which is how a C++
// error is traced back to the routine it is in (see aotRoutinesAt).
static void assembleModuleAot(const std::vector<BundledModule>& mods, const ModuleAot& a,
                              std::string& decls, std::string& calls) {
    decls.clear(); calls.clear();
    if (a.live() == 0) return;
    std::ostringstream d, c;
    d << "\n// Native bodies for the embedded modules' routines (AotModules.h).\n"
         "#include \"AotModules.h\"\n"
         "namespace rakupp {\n"
         "Value* rtAotOuter(Env*, const char*);\n"
         "Value* rtAotOuterOpt(Env*, const char*);\n"
         "Value rtAotParam(Env*, const char*);\n"
         "Value rtAotParamAt(Env*, const std::string&, std::atomic<uint64_t>&);\n"
         "void rtAotParamBack(Env*, const std::string&, const Value&);\n"
         "struct AotParamBack { Env* e; const std::string& k; Value& v;\n"
         "    ~AotParamBack() { rtAotParamBack(e, k, v); } };\n"
         "Value rtAotSelf(Env*);\n"
         "Value& rtAotDeclDyn(Env*, const char*);\n"
         "Expr* rtAotNode(const unsigned char*, std::size_t);\n"
         "Value rtAotAttr(Interpreter&, const Value&, Expr*, bool);\n"
         "Value& rtAotAttrRef(Interpreter&, const Value&, Expr*, bool);\n"
         "Value rtAotAttrAssign(Interpreter&, const Value&, Expr*, bool, Value);\n"
         "Stmt* rtAotStmt(const unsigned char*, std::size_t);\n"
         "Value rtAotExec(Interpreter&, Stmt*, const char* const*, Value**, std::size_t, const Value*, bool);\n"
         "}\n"
         // inside a body, RT is the interpreter that called it (a bundled
         // binary has no __rakupp_RT() to name)
         "#pragma push_macro(\"RT\")\n#undef RT\n#define RT (*__RTp)\n";
    for (size_t mi = 0; mi < mods.size(); mi++) {
        std::vector<const AotRoutine*> mine;
        for (auto& r : a.routines) if (r.mod == mi && !r.dropped) mine.push_back(&r);
        if (mine.empty()) continue;
        d << "\n// " << mods[mi].name << "\n";
        for (auto* r : mine) d << "// aot:" << r->fn << "\n" << r->code;
        d << "// aot:end\nstatic const rakupp::AotEntry kAot" << mi << "[] = {\n";
        for (auto* r : mine) d << "    {" << r->index << ", " << aotStrLit(r->name) << ", &" << r->fn << "},\n";
        d << "};\n";
        c << "  rakupp::rakuppRegisterModuleAot(" << aotStrLit(mods[mi].name) << ", kAot" << mi
          << ", sizeof kAot" << mi << " / sizeof kAot" << mi << "[0]);\n";
        if (mods[mi].name == kMainAotKey)   // the program's own: the tree they fit
            c << "  rakupp::rakuppRegisterMainAot(" << a.mainFp << "ULL);\n";
    }
    d << "#pragma pop_macro(\"RT\")\n";
    decls = d.str();
    calls = c.str();
}
// The routines the compiler's diagnostics point into: `GEN:LINE:COL: error:`
// lines, each mapped to the `// aot:FN` region of the generated file holding
// it. Empty when an error lies outside every region — then it is not a module
// body's, and dropping bodies would not help.
static std::set<std::string> aotRoutinesAt(const std::string& genText, const std::string& genPath,
                                           const std::string& diag) {
    std::vector<std::pair<size_t, std::string>> marks;   // line → routine ("" ends the last one)
    size_t line = 1;
    for (size_t i = 0; i < genText.size(); i++) {
        if (genText[i] != '\n') continue;
        line++;
        if (genText.compare(i + 1, 7, "// aot:") == 0) {
            size_t e = genText.find('\n', i + 1);
            std::string fn = genText.substr(i + 8, e - (i + 8));
            marks.push_back({line, fn == "end" ? "" : fn});
        }
    }
    std::set<std::string> hit;
    bool outside = false;
    const std::string key = genPath + ":";
    for (size_t p = diag.find(key); p != std::string::npos; p = diag.find(key, p + 1)) {
        size_t q = p + key.size();
        size_t ln = 0;
        while (q < diag.size() && diag[q] >= '0' && diag[q] <= '9') ln = ln * 10 + (diag[q++] - '0');
        size_t eol = diag.find('\n', q);
        if (diag.substr(q, eol == std::string::npos ? std::string::npos : eol - q).find("error") == std::string::npos)
            continue;
        std::string owner;
        for (auto& m : marks) { if (m.first > ln) break; owner = m.second; }
        if (owner.empty()) outside = true; else hit.insert(owner);
    }
    if (outside) hit.clear();
    return hit;
}

// Run the compile `cmd` over `genPath`, whose text is `render()`. The module
// bodies are an addition to a program that builds without them, so a C++ error
// in one must not cost the binary — nor the other bodies: the compiler's
// diagnostics name the lines, the routines holding them go back to their
// interpreted bodies, and the file is rendered and built again. An error
// outside every body, or a third failure, builds with no module body at all.
// Only the last attempt's diagnostics are shown.
static int compileDroppingAot(const std::string& cmd, const std::string& genPath, const std::string& outPath,
                              ModuleAot& aot, const std::vector<BundledModule>& mods,
                              const std::function<std::string()>& render, const char* mode,
                              bool fallsBack = false) {
    const std::string diagPath = outPath + ".rakupp.diag";
    const bool verbose = aotEnvOn("RAKUPP_AOT_VERBOSE");
    // (`fallsBack`: a failure is followed by another attempt, which reports its
    // own; the compiler's errors for this one are noise then, unless asked for)
    if (aot.live() == 0 && !fallsBack) { int rc = runCommand(cmd); writeAotReport(aot, mods, rc); return rc; }
    std::string text = render();
    int rc;
    for (int attempt = 0;; attempt++) {
        { std::ofstream g = openOut(genPath); g << text; }
        rc = runCommand(cmd + " 2> " + shq(diagPath));
        std::string diag;
        { std::ifstream in(diagPath, std::ios::binary); std::ostringstream ss; ss << in.rdbuf(); diag = ss.str(); }
        if (rc == 0 || aot.live() == 0) { if (rc != 0 && (!fallsBack || verbose)) std::cerr << diag; break; }
        std::set<std::string> bad = attempt < 2 ? aotRoutinesAt(text, genPath, diag) : std::set<std::string>{};
        if (verbose) std::cerr << diag;
        for (auto& r : aot.routines)
            if (bad.empty() || bad.count(r.fn)) {
                if (!r.dropped && verbose)
                    std::cerr << mode << ": " << mods[r.mod].name << " " << r.name
                              << " stays interpreted: its native body did not compile\n";
                r.dropped = true;
            }
        text = render();
    }
    removeFile(diagPath);
    writeAotReport(aot, mods, rc);
    if (aot.total > 0 && !g_quiet) {
        // the program's own routines (a bundled one's) apart from its modules'
        int progTotal = 0, progLive = 0;
        for (auto& r : aot.routines)
            if (mods[r.mod].name == kMainAotKey) { progTotal++; progLive += !r.dropped; }
        for (auto& s : aot.skipped)
            if (mods[s.mod].name == kMainAotKey) progTotal++;
        if (progTotal > 0)
            std::cerr << mode << ": " << progLive << " of " << progTotal << " program routines compiled natively\n";
        if (aot.total > progTotal)
            std::cerr << mode << ": " << aot.live() - progLive << " of " << aot.total - progTotal
                      << " module routines compiled natively\n";
    }
    return rc;
}

// Bundle a Raku program into a standalone native executable: generate a
// small C++ stub that embeds the program source and calls the runtime, then
// link it against librakupp_rt.a (statically, so the result needs no rakupp).
// `moduleBodies`: also compile the routines of the modules it embeds, and the
// program's own, to native bodies (AotModules.h) — for the `--exe` fallback,
// which was asked for speed (`optimize`: its -O). A plain `--bundle` keeps its
// fast build and interprets them.
static int compileToExe(const std::string& src, const std::string& srcName, std::string outPath, const std::string& selfExe,
                        const std::vector<std::string>& libPaths = {}, bool moduleBodies = false,
                        bool optimize = false) {
    if (outPath.empty()) outPath = defaultOut(srcName);
    ensureExeSuffix(outPath);
    if (outIsDirectory(outPath)) { std::cerr << "Cannot write " << outPath << ": is a directory\n"; return 5; }

    // A bundled binary embeds its SOURCE and parses it at run time — cut the
    // parser and its first act would be X::Feature::NotBuilt. Native and AOT
    // binaries carry the program pre-compiled, so `-eval` is fine THERE; this
    // is the one mode the cut contradicts outright, and it is refused loudly
    // (SLIM-PLAN's rule) instead of producing a binary that cannot run.
    // Reached directly via --bundle, or as the fallback when a program is
    // outside the natively-compilable subset.
    if (g_slim.cut[kSlimEval]) {
        std::cerr << "--slim=-eval is incompatible with bundling: a bundled binary parses its\n"
                     "embedded source at run time, which IS the eval feature. Natively compiled\n"
                     "programs (--exe, when the program stays in the compilable subset) can cut\n"
                     "eval; this one cannot. Drop -eval, or drop --bundle.\n";
        return 5;
    }
    // The scan never applies here: a bundled binary embeds SOURCE and parses
    // it at run time, so nothing can be proven unused. Loud, per SLIM-PLAN
    // trigger 5 — whether --bundle was asked for or codegen fell back to it.
    if (slimScans())
        std::cerr << "--slim: a bundled binary parses its source at run time — nothing can be "
                     "proven unused; keeping every feature (explicit -feature still applies).\n";

    // The runtime static library sits next to this rakupp binary.
    std::string lib, inc;
    if (!findRuntime(selfExe, lib, inc)) {
        std::cerr << "Cannot find runtime library. Looked for:\n                 " << lib << "\n"
                  << "(build rakupp first: cmake --build build; or set RAKUPP_HOME)\n";
        return 5;
    }

    // Generate the stub. The program source is embedded as a raw byte array so
    // that any content (quotes, delimiters, binary) round-trips exactly.
    std::string stubPath = outPath + ".rakupp.stub.cpp";
    // The stub in three parts, so the native bodies of its modules' routines
    // (AotModules.h) can be spliced in — and taken out again, one routine at a
    // time, if one of them does not compile (compileDroppingAot).
    std::ostringstream stub, stubMain, stubTail;
    ModuleAot aot;
    std::vector<BundledModule> aotMods;
    {
        if (!openOut(stubPath)) { std::cerr << "Cannot write " << stubPath << "\n"; return 5; }
        stub << "// Generated by `rakupp --bundle`. Embeds a Raku program and runs it\n"
                "// via the linked-in Raku++ runtime.\n"
                "#include <string>\n#include <vector>\n#include <cstdlib>\n#include <cstddef>\n"
                "#ifdef _WIN32\n"
                "#define RAKUPP_REALPATH(p, r) _fullpath((r), (p), 4096)\n"
                "#else\n"
                "#define RAKUPP_REALPATH(p, r) realpath((p), (r))\n"
                "#endif\n"
                "namespace rakupp { int rakuppRunBigStack(const std::string&, std::vector<std::string>,"
                " const std::string&, const std::string&, const std::vector<std::string>&); void setupConsole();"
                " void rakuppSetProgramName(const std::string&);"
                " int rakuppRefuseInterpreterEval(int, char**); void rakuppCnpBundled(bool, const std::string&); }\n";
        stub << "static const unsigned char SRC[] = {";
        for (size_t i = 0; i < src.size(); i++) { if (i) stub << ","; stub << (int)(unsigned char)src[i]; }
        if (src.empty()) stub << "0"; // avoid zero-size array; length tracked separately
        stub << "};\n";
        stub << "static const unsigned long SRC_LEN = " << src.size() << "UL;\n";
        // …and what its compile-time code came to, which the runtime applies to
        // the tree it parses (CompileTime.h)
        std::string ctCall;
        if (!g_ct.empty()) {
            std::string ct = encodeCtTable(g_ct);
            stub << "static const unsigned char CT[] = {";
            for (size_t i = 0; i < ct.size(); i++) { if (i) stub << ","; stub << (int)(unsigned char)ct[i]; }
            stub << "};\n";
            stub << "namespace rakupp { void rakuppSetCtTable(const char*, std::size_t); }\n";
            ctCall = "  rakupp::rakuppSetCtTable(reinterpret_cast<const char*>(CT), sizeof CT);\n";
        }
        // …and the modules it uses, as parsed ASTs, so a bundled binary is as
        // self-sufficient as an --exe or --aot one. Bundling only the mainline
        // left it needing the module tree at run time, which defeats the point of
        // a single-file deliverable. A program whose source will not even parse
        // still bundles (that is this mode's job — it parses at run time), and
        // then simply carries no modules.
        std::string bundleModuleCalls; // filled while emitting the stub
        {
            std::vector<BundledModule> mods;
            try {
                Lexer lx(src);
                Parser ps(lx.tokenize());
                ps.libPaths_ = effectiveSearchPath(libPaths); // find a `use`d module's operators
                ps.srcFile_ = srcName;                        // (a `use lib $?FILE.IO.parent…`)
                Program pr = ps.parseProgram();
                std::vector<ModuleSkip> skips;
                std::set<std::string> natives;
                std::set<std::string> exports;
                mods = collectModuleGraph(pr, ps.libPaths_, &exports,
                                          &skips, &natives);
                if (!reportModuleEmbedding("--bundle", mods, skips, natives)) return 4;
                if (moduleBodies) {
                    aotMods = mods;
                    // …and the program's own routines, as a module of its own:
                    // one construct outside the native subset no longer costs
                    // every routine its native body (attachMainAot)
                    uint64_t fp = 0;
                    if (Program mp; !aotEnvOn("RAKUPP_NO_AOT") && parseAsBundled(src, baseOf(srcName), libPaths, mp)) {
                        applyCompileTimeValues(mp, g_ct);   // as the binary will, before it attaches these
                        BundledModule mm;
                        mm.name = kMainAotKey;
                        mm.blob = serializeAst(mp);
                        // A program that reads call frames (`callframe`, an
                        // exception's or Failure's `.backtrace` / `.mess`) reads the
                        // interpreter's, which a native routine neither pushes nor
                        // gives a line — and one that wraps a routine needs every call
                        // to see the wrapper, where a native call goes straight to the
                        // body: its routines all stay interpreted. So do those of one
                        // that reads its callers' lexicals: a native routine's `$_` is
                        // a native local, which `CALLERS::<$_>` cannot reach
                        for (const char* w : {"callframe", ".backtrace", ".mess", ".wrap", "CALLER"})
                            if (src.find(w) != std::string::npos) mm.interpretOnly = true;
                        fp = aotFingerprint(mm.blob);
                        aotMods.push_back(std::move(mm));
                    }
                    aot = buildModuleAot(aotMods, exports, optimize);
                    aot.mainFp = fp;
                }
            } catch (const ParseError&) {}
            std::ostringstream decls, calls;
            emitModuleTable(mods, decls, calls, /*withSources=*/true);
            stub << decls.str();
            bundleModuleCalls = calls.str();
        }
        // Declared by hand rather than through Interpreter.h (the stub compiles
        // without the headers), so the types must match the runtime's EXACTLY:
        // the length is size_t there. Written as `unsigned long` it mangled to
        // a different symbol on 64-bit Windows, where that type is 32 bits —
        // MSVC could not link and a MinGW binary found none of its modules
        // (issue #80). POSIX never noticed: the two types are the same there.
        stub << "namespace rakupp { void rakuppRegisterModule(const std::string&, const char*, std::size_t, const std::string&);\n"
                "                  void rakuppRegisterModuleSource(const std::string&, const char*, std::size_t);\n"
                "                  void rakuppRegisterModuleDist(const std::string&, const std::string&);\n"
                "                  void rakuppRegisterModuleTags(const std::string&, const std::string&);\n"
                "                  void rakuppRegisterSlangModule(const std::string&);\n"
                "                  void rakuppRegisterDistResource(const std::string&, const std::string&,"
                " const std::string&, const char*, std::size_t);\n"
                "                  void rakuppRegisterDistMeta(const std::string&, const char*, std::size_t); }\n";
        stubMain << "int main(int argc, char** argv) {\n"
             // a bundled binary embeds ONE program: `-e` has nothing to eval here
             << "  if (int rc = rakupp::rakuppRefuseInterpreterEval(argc, argv)) return rc;\n"
             << bundleModuleCalls;
        stubTail << "  rakupp::setupConsole();\n"
                "  std::string src(reinterpret_cast<const char*>(SRC), SRC_LEN);\n"
                "  std::vector<std::string> args; for (int i = 1; i < argc; i++) args.push_back(argv[i]);\n"
                "  std::string exe = argc > 0 ? argv[0] : \"program\";\n"
                "  rakupp::rakuppSetProgramName(exe);\n"
                "  char rp[4096]; if (RAKUPP_REALPATH(exe.c_str(), rp)) exe = rp;\n"
             // A bundled binary interprets its embedded source, so the
             // copy-and-patch backend works inside one exactly as it does here
             // — and it is the only backend that can, because it needs no
             // compiler on the machine running the bundle. `rakupp --bundle
             // --cnp` bakes it in; RAKUPP_CNP steers a single run either way.
             << "  rakupp::rakuppCnpBundled("
             << ((g_jitAsked && g_jitOpt.on && g_jitOpt.backend == rakupp::jit::Backend::Cnp)
                     ? "true" : "false")
             << ", exe);\n"
             << ctCall
             << "  return rakupp::rakuppRunBigStack(src, args, " << cppstr(baseOf(srcName)) << ", exe, {});\n"
                "}\n";
        stubTail << slimManifestTU("bundle");
    }
    auto renderStub = [&]() {
        std::string ad, ac;
        assembleModuleAot(aotMods, aot, ad, ac);
        // a native body needs the runtime's headers; a stub without one does not
        if (!ad.empty()) ad = "#include \"Interpreter.h\"\nusing namespace rakupp;\n" + ad;
        return stub.str() + ad + stubMain.str() + ac + stubTail.str();
    };
    { std::ofstream g = openOut(stubPath); g << renderStub(); }

    std::vector<std::string> rtLibs; std::string missingLib;
    if (!findRuntimeSet(lib, rtLibs, missingLib)) {
        std::cerr << "Runtime archive set is incomplete. Missing:\n                 " << missingLib
                  << "\n(the archives ship together — rebuild rakupp: cmake --build build; or reinstall)\n";
        return 5;
    }
    std::string expList, extra;
    if (programHostsExtension(src)) extra = extExportFlag(outPath, expList);
    std::string cxx = nativeCxx(lib);
    std::string cmd = compileCmd(cxx, "-O2", aot.live() > 0 ? inc : "", stubPath, rtLibs, outPath, extra);
    int rc = compileDroppingAot(cmd, stubPath, outPath, aot, aotMods, renderStub, "--exe");
    if (!std::getenv("RAKUPP_KEEPGEN")) removeFile(stubPath);  // as the other two paths honour it
    if (!expList.empty()) removeFile(expList);
    if (rc != 0) {
        std::cerr << "Compilation failed (compiler exit " << rc << ")\n";
#ifdef _WIN32
        winCompilerHint(lib, cxx, rc);
#endif
        return 5;
    }
    if (!g_quiet) std::cerr << "Compiled " << srcName << " -> " << outPath << "\n";
    return 0;
}

// Fully compile a Raku program to a native executable by transpiling its AST to
// C++ (no interpreter embedded) and linking against the runtime library. Falls
static std::string absPath(const std::string& p) {
    char rp[4096];
    if (!p.empty() && realpath(p.c_str(), rp)) return rp;
    return p;
}

// Splice the embedded-module table into codegen's output: the byte arrays go
// just above `int main`, the registration calls just inside it, so every module
// is in place before the program body starts. Codegen owns the shape of that
// function, so this keys on it rather than on a marker Codegen would have to
// remember to emit; if it ever stops looking like this, the modules are simply
// not embedded and the binary loads them from disk.
static std::string injectModuleTable(const std::string& cpp, const std::string& decls,
                                     const std::string& calls) {
    const std::string mainSig = "int main(int argc, char** argv) {";
    auto at = cpp.find(mainSig);
    if (at == std::string::npos) return cpp;
    return cpp.substr(0, at) + decls + "\n" + mainSig + "\n" + calls +
           cpp.substr(at + mainSig.size());
}

// The undeclared-variable gate (DeclCheck.h) for the modes that parse the whole
// unit before producing anything: --cpp and the three compile modes. `--exe`
// used to hand this straight to the C++ compiler, which reported it as
// `use of undeclared identifier 'v_sy'` against generated code the author never
// wrote (issue #32). Answers -1 when the program may proceed; a parse error is
// left for the caller, which reports it in its own shape.
// A program may be written in a LOCALIZED Raku (`use L10N::DE;` and the rest of
// the file is German). The run path rewrites those keywords between the Lexer
// and the Parser; every mode that parses a program as a program has to see the
// same thing, or `-c` says "Syntax OK" about a file it has misread.
//
// It builds an Interpreter because reading a language's table means loading
// `L10N::<lang>` like any other module — which is why it first asks whether the
// source mentions L10N at all. A token's text comes from the source bytes, so
// that one `find` keeps all of this off the path of every ordinary program.
static void applyL10N(const std::string& src, std::vector<Token>& toks,
                      const std::vector<std::string>& searchPath) {
    if (src.find("L10N::") == std::string::npos) return;
    Interpreter I;
    I.libPaths_.insert(I.libPaths_.begin(), searchPath.begin(), searchPath.end());
    I.applyL10NSlang(src, toks);
}

// The compile-time call check for the modes that run nothing. They have no
// interpreter of their own, so one is made only when a finding needs the
// setting asked whether it has a routine of that name.
static std::vector<DoomedCall> doomedCallsOf(const Program& prog, const std::vector<std::string>& searchPath) {
    if (!callCheckEnabled()) return {};
    std::unique_ptr<Interpreter> setting;
    return findDoomedCalls(prog, searchPath, [&](const std::string& n) {
        if (!setting) setting = std::make_unique<Interpreter>();
        return setting->builtinRef(n) != nullptr;
    });
}

// the rule a finding of the call check is filed under, by --lint and -c --json
static const char* callRule(const DoomedCall& d) { return d.undeclared ? "undeclared-routine" : "will-never-work"; }

static int declCheckGate(const std::string& src, const std::string& fileName,
                         const std::vector<std::string>& searchPath) {
    if (!declCheckEnabled() && !callCheckEnabled()) return -1;
    Program prog;
    try {
        Lexer lexer(src);
        lexer.tolerant_ = true;
        auto toks = lexer.tokenize();
        applyL10N(src, toks, searchPath);
        Parser parser(std::move(toks));
        parser.libPaths_ = searchPath;
        parser.srcFile_ = fileName;
        parser.src_ = &src;
        prog = parser.parseProgram();
    } catch (const ParseError&) { return -1; }
    if (declCheckEnabled()) {
        auto us = findUndeclaredVars(prog, src, searchPath);
        if (!us.empty()) return reportUndeclaredVars(us, fileName, src);
    }
    auto dc = doomedCallsOf(prog, searchPath);
    return dc.empty() ? -1 : reportDoomedCalls(dc, fileName, src);
}

// What a build checks before it compiles — and then what the program's
// compile-time code comes to (g_ct), which runs its BEGIN blocks, so it waits
// for the checks to pass
static int buildGate(const std::string& src, const std::string& fileName, const std::vector<std::string>& libPaths) {
    if (int rc = declCheckGate(src, fileName, effectiveSearchPath(libPaths)); rc >= 0) return rc;
    g_ct = computeCompileTimeValues(src, fileName, libPaths);
    return -1;
}

// ---- --target=js ------------------------------------------------------------
static bool g_jsVerify = false;
static bool g_jsModule = false;         // --module: emit an ES module that exports instead of running
static bool g_jsRuntimeOnly = false;
static std::string g_jsFallback;

static std::string jsHostCommand() {
    if (const char* h = std::getenv("RAKUPP_JS")) if (*h) return h;
    // Bun first. It runs an ES module `.js` unconditionally, where node decides
    // by walking up to the nearest package.json: one without a `"type"` field
    // anywhere above the output — a stray `~/package.json` will do — makes node
    // either refuse the `import` outright or, from 24 on, print four lines of
    // warning around the program's own output. Bun has no such rule, and it is
    // the runtime the docs and examples use.
    for (const char* c : { "bun", "node", "deno" }) {
        std::string probe = std::string("command -v ") + c + " >/dev/null 2>&1";
#ifdef _WIN32
        probe = std::string("where ") + c + " >NUL 2>&1";
#endif
        if (runCommand(probe) == 0) return c == std::string("deno") ? "deno run -A" : c;
    }
    return "";
}

// Run the program under the interpreter and under the JS host; true when
// stdout, stderr and the exit status agree byte for byte (the --slim=verify
// protocol). `jsPath` is the emitted program; it must be runnable as is.
static bool jsVerify(const std::string& src, const std::string& srcName, const std::string& jsPath,
                     const std::string& selfExe, const std::vector<std::string>& libPaths, std::string& why) {
    std::string host = jsHostCommand();
    if (host.empty()) { why = "no JavaScript host found (set RAKUPP_JS, or put bun/node on PATH)"; return false; }
    std::string base = jsPath + ".verify";
    std::string rakuFile = srcName == "-e" ? base + ".raku" : srcName;
    if (srcName == "-e") { std::ofstream f = openOut(rakuFile); f << src; }
    std::string io = base + ".i-out", ie = base + ".i-err", jo = base + ".j-out", je = base + ".j-err";
    std::string incs; for (auto& p : libPaths) incs += " -I " + shq(p);
    int xi = runCommand(shq(selfExe) + incs + " " + shq(rakuFile) + " < /dev/null > " + shq(io) + " 2> " + shq(ie));
    int xj = runCommand(host + " " + shq(jsPath) + " < /dev/null > " + shq(jo) + " 2> " + shq(je));
    auto slurp = [](const std::string& p) { std::ifstream f(p, std::ios::binary); return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>()); };
    std::string so = slurp(io), sj = slurp(jo), eo = slurp(ie), ej = slurp(je);
#ifndef _WIN32
    if (xi > 255) xi >>= 8;
    if (xj > 255) xj >>= 8;
#endif
    bool agree = xi == xj && so == sj && eo == ej;
    if (!agree) {
        why = "exit " + std::to_string(xi) + " vs " + std::to_string(xj);
        if (so != sj) why += "; stdout differs (" + std::to_string(so.size()) + " vs " + std::to_string(sj.size()) + " bytes)";
        if (eo != ej) why += "; stderr differs (" + std::to_string(eo.size()) + " vs " + std::to_string(ej.size()) + " bytes)";
        if (!ej.empty() && eo != ej) why += "\n  js stderr: " + ej.substr(0, 300);
    }
    for (auto& p : { io, ie, jo, je }) removeFile(p);
    if (srcName == "-e") removeFile(rakuFile);
    return agree;
}

// The modules a --target=js program `use`s, parsed and in an order the output
// can run them in: each after every module it `use`s itself. collectModuleGraph
// found them and their sources; its order is only roughly dependencies-first,
// and here a class or a constant must exist before the module that names it
// runs. `JS` is the interop stub the emitter answers itself.
static void jsUseNames(const std::vector<StmtPtr>& ss, std::vector<std::string>& out) {
    for (auto& sp : ss) {
        if (sp->kind == NK::UseStmt) { auto* u = static_cast<UseStmt*>(sp.get()); if (!u->isNo && !u->module.empty()) out.push_back(u->module); }
        if (sp->kind == NK::ClassDecl) jsUseNames(static_cast<ClassDecl*>(sp.get())->body, out);
    }
}
static std::vector<JsModuleUnit> jsModuleUnits(const Program& prog, const std::vector<BundledModule>& mods,
                                               const std::vector<std::string>& searchPath) {
    std::map<std::string, Program> parsed;
    for (auto& m : mods) {
        if (m.name == "JS" || m.src.empty()) continue;
        Lexer lx(m.src);
        Parser parser(lx.tokenize());
        parser.libPaths_ = searchPath;
        parser.srcFile_ = m.name;
        parsed[m.name] = parser.parseProgram();
    }
    std::vector<JsModuleUnit> out;
    std::set<std::string> done, onPath;
    std::function<void(const std::string&)> visit = [&](const std::string& name) {
        auto it = parsed.find(name);
        if (it == parsed.end() || done.count(name) || onPath.count(name)) return;   // a cycle: Raku refuses it, the loader reports it
        onPath.insert(name);
        std::vector<std::string> uses;
        jsUseNames(it->second.stmts, uses);
        for (auto& u : uses) visit(u);
        onPath.erase(name);
        done.insert(name);
        out.push_back({ name, std::move(it->second) });
    };
    std::vector<std::string> top;
    jsUseNames(prog.stmts, top);
    for (auto& u : top) visit(u);
    for (auto& m : mods) visit(m.name);   // anything reached only through a nested `use`
    return out;
}

// The JS backend's driver: parse, transpile (or wrap for the WASM tier), verify
// when asked, then write the program — to stdout without -o, else to OUT.js plus
// the runtime sidecar rakupp-rt.js (unless --standalone inlined it).
static int compileJs(const std::string& src, const std::string& srcName, std::string outPath,
                     const std::string& selfExe, const std::vector<std::string>& libPaths) {
    if (!outPath.empty() && outIsDirectory(outPath)) { std::cerr << "Cannot write " << outPath << ": is a directory\n"; return 5; }
    if (int rc = declCheckGate(src, srcName, effectiveSearchPath(libPaths)); rc >= 0) return rc;
    JsOptions jo;
    jo.srcPath = srcName == "-e" ? "-e" : absPath(srcName);
    jo.srcText = src;
    jo.version = RAKUPP_VERSION;
    jo.standalone = g_standalone;
    jo.module = g_jsModule;
    if (g_jsModule && g_standalone) { std::cerr << "--module writes an ES module; --standalone cannot export (drop one of them)\n"; return 5; }
    if (g_jsModule && g_jsVerify) { std::cerr << "--verify runs a program; a --module has nothing to run\n"; return 5; }
    std::string js, dts, srcMap;
    bool wasm = false;
    if (!outPath.empty()) { std::string base = outPath; size_t sl = base.find_last_of("/\\"); if (sl != std::string::npos) base = base.substr(sl + 1); jo.mapUrl = base + ".map"; }
    try {
        Lexer lexer(src);
        lexer.tolerant_ = true;
        Parser parser(lexer.tokenize());
        parser.declPod_ = lexer.declPod_;  // `#=` param descriptions — the usage option list
        parser.leadPod_ = lexer.leadPod_;  // `#|` leading declarator pod (.WHY, MAIN's description)
        parser.src_ = &src;
        parser.libPaths_ = effectiveSearchPath(libPaths);
        parser.srcFile_ = srcName;
        Program prog = parser.parseProgram();
        std::vector<ModuleSkip> skips; std::set<std::string> natives;
        auto mods = collectModuleGraph(prog, parser.libPaths_, &jo.moduleExports, &skips, &natives, nullptr, nullptr, /*evalUses=*/false);
        std::vector<JsModuleUnit> units = jsModuleUnits(prog, mods, effectiveSearchPath(libPaths));
        js = transpileToJs(prog, jo, &dts, &srcMap, &units);
    } catch (const ParseError& e) {
        std::cerr << "===SORRY!=== Parse error at line " << e.line << ": " << e.what() << "\n";
        return 2;
    } catch (const CodegenError& e) {
        if (g_jsFallback != "wasm") {
            std::cerr << "note: " << e.msg << " — outside the JavaScript core; --fallback=wasm runs it on the WebAssembly engine instead\n";
            return 5;
        }
        if (!g_quiet) std::cerr << "note: " << e.msg << " — outside the JavaScript core; emitting the WebAssembly-engine wrapper\n";
        js = jsWasmWrapper(src, jo);
        wasm = true;
    }
    if (g_jsVerify) {
        // verify runs a file: the standalone form, which every host runs as a plain
        // script (an ES module needs the host's module detection or a package.json)
        std::string vpath = (outPath.empty() ? std::string(".rakupp-verify-") + std::to_string((long long)getpid()) : outPath) + ".verify.js";
        std::string runnable = js;
        if (!wasm && !g_standalone) { JsOptions so = jo; so.standalone = true; so.mapUrl.clear();
            Lexer lexer(src); lexer.tolerant_ = true; Parser parser(lexer.tokenize()); parser.declPod_ = lexer.declPod_; parser.leadPod_ = lexer.leadPod_; parser.src_ = &src; parser.libPaths_ = effectiveSearchPath(libPaths); parser.srcFile_ = srcName;
            Program prog = parser.parseProgram();
            // its modules afresh too: the first pass renamed theirs in place
            auto vmods = collectModuleGraph(prog, parser.libPaths_, nullptr, nullptr, nullptr, nullptr, nullptr, /*evalUses=*/false);
            std::vector<JsModuleUnit> vunits = jsModuleUnits(prog, vmods, effectiveSearchPath(libPaths));
            runnable = transpileToJs(prog, so, nullptr, nullptr, &vunits); }
        { std::ofstream f = openOut(vpath); if (!f) { std::cerr << "Cannot write " << vpath << "\n"; return 5; } f << runnable; }
        std::string why;
        bool ok = jsVerify(src, srcName, vpath, selfExe, libPaths, why);
        removeFile(vpath);
        if (!ok) {
            std::cerr << "--verify: the interpreter and the JavaScript program DISAGREE — nothing emitted.\n(" << why << "; if the program is nondeterministic, verify cannot judge it.)\n";
            return 6;
        }
        if (!g_quiet) std::cerr << "verified: interpreter and JavaScript agree" << (outPath.empty() ? "" : " — emitting " + outPath) << "\n";
    }
    if (outPath.empty()) { std::cout << js; return 0; }
    { std::ofstream f = openOut(outPath); if (!f) { std::cerr << "Cannot write " << outPath << "\n"; return 5; } f << js; }
    if (!wasm && !g_standalone) {
        std::string dir = outPath; size_t sl = dir.find_last_of("/\\"); dir = sl == std::string::npos ? "" : dir.substr(0, sl + 1);
        std::string rtPath = dir + "rakupp-rt.js";
        std::ofstream f = openOut(rtPath); if (!f) { std::cerr << "Cannot write " << rtPath << "\n"; return 5; }
        f << jsRuntimeModule();
    }
    if (!wasm && !srcMap.empty()) {   // the source map beside the program: OUT.js.map, named by the program's last line
        std::ofstream f = openOut(outPath + ".map"); if (!f) { std::cerr << "Cannot write " << outPath << ".map\n"; return 5; }
        f << srcMap;
    }
    if (g_jsModule && !dts.empty()) {   // the TypeScript declarations beside the module: X.js → X.d.ts
        std::string dpath = outPath; if (dpath.size() > 3 && dpath.compare(dpath.size() - 3, 3, ".js") == 0) dpath = dpath.substr(0, dpath.size() - 3); else if (dpath.size() > 4 && dpath.compare(dpath.size() - 4, 4, ".mjs") == 0) dpath = dpath.substr(0, dpath.size() - 4);
        dpath += ".d.ts";
        std::ofstream f = openOut(dpath); if (!f) { std::cerr << "Cannot write " << dpath << "\n"; return 5; }
        f << dts;
    }
    if (!g_quiet) std::cerr << "Compiled (js" << (wasm ? ", wasm wrapper" : "") << ") " << srcName << " -> " << outPath << "\n";
    return 0;
}

// ---- --target=arduino and --target=microbit (ARDUINO-PLAN.md, MICROBIT-PLAN.md)
// The sketch (or the micro:bit's CODAL program) goes to stdout or -o. With
// --sim it is compiled for THIS computer, against the host core embedded from
// src/codegen/ArduinoSim.h (MicroBitSim.h), into an executable that runs the
// program on a simulated board and writes what the interpreter's `use Arduino`
// (`use MicroBit`) writes — so a program can be tried, and its C++ checked
// against its source, with no board attached.
static bool g_arduinoSim = false;        // --sim
static int compileBoard(bool microbit, const std::string& src, const std::string& srcName, std::string outPath,
                        const std::vector<std::string>& libPaths) {
    const std::string target = microbit ? "rakupp --target=microbit" : "rakupp --target=arduino";
    if (!outPath.empty() && outIsDirectory(outPath)) { std::cerr << "Cannot write " << outPath << ": is a directory\n"; return 5; }
    // the declaration check, then what the program's compile-time code comes
    // to (g_ct): BEGIN and EVERY constant run here, and the board gets values
    if (int rc = declCheckGate(src, srcName, effectiveSearchPath(libPaths)); rc >= 0) return rc;
    g_ct = computeCompileTimeValues(src, srcName, libPaths, /*everyConstant=*/true);
    if (g_ct.failed) {
        std::cerr << target << ": " << srcName << ": the program's compile-time code died (above) — "
                     "the board gets only what the build computes, so there is nothing to build\n";
        return 5;
    }
    std::string sketch;
    try {
        Lexer lexer(src);
        lexer.tolerant_ = true;
        Parser parser(lexer.tokenize());
        parser.src_ = &src;
        parser.libPaths_ = effectiveSearchPath(libPaths);
        parser.srcFile_ = srcName;
        Program prog = parser.parseProgram();
        applyCompileTimeValues(prog, g_ct);
        std::string name = srcName == "-e" ? std::string("-e") : std::filesystem::path(srcName).filename().string();
        if (microbit) {
            MicroBitOptions mo;
            mo.srcName = name;
            mo.version = RAKUPP_VERSION;
            sketch = transpileToMicroBit(prog, mo);
        } else {
            ArduinoOptions ao;
            ao.srcName = name;
            ao.version = RAKUPP_VERSION;
            sketch = transpileToArduino(prog, ao);
        }
    } catch (const ParseError& e) {
        std::cerr << "===SORRY!=== Parse error at line " << e.line << ": " << e.what() << "\n";
        return 2;
    } catch (const CodegenError& e) {
        std::cerr << target << ": " << srcName << ", " << e.msg << "\n";
        return 5;
    }
    if (!g_arduinoSim) {
        if (outPath.empty()) { std::cout << sketch; return 0; }
        std::ofstream f = openOut(outPath);
        if (!f) { std::cerr << "Cannot write " << outPath << "\n"; return 5; }
        f << sketch;
        if (!g_quiet) std::cerr << "Compiled (" << (microbit ? "micro:bit program" : "arduino sketch") << ") " << srcName << " -> " << outPath << "\n";
        return 0;
    }
    if (outPath.empty()) outPath = defaultOut(srcName);
    ensureExeSuffix(outPath);
    if (outIsDirectory(outPath)) { std::cerr << "Cannot write " << outPath << ": is a directory\n"; return 5; }
    namespace fs = std::filesystem;
    fs::path dir = fs::path(outPath).parent_path() / (".rakupp-sim-" + std::to_string((long long)getpid()));
    std::error_code ec;
    fs::create_directories(dir, ec);
    std::string h = (dir / (microbit ? "MicroBit.h" : "Arduino.h")).string(), cpp = (dir / "sketch.cpp").string();
    { std::ofstream f = openOut(h); if (!f) { std::cerr << "Cannot write " << h << "\n"; return 5; } f << (microbit ? microbitSimCore() : arduinoSimCore()); }
    // the Uno R4 WiFi's matrix and network libraries: their classes are in the host core above
    if (!microbit) for (const char* lib : {"Arduino_LED_Matrix.h", "WiFiS3.h"}) {
        std::string mh = (dir / lib).string();
        std::ofstream f = openOut(mh); if (!f) { std::cerr << "Cannot write " << mh << "\n"; return 5; }
        f << "#include \"Arduino.h\"\n";
    }
    { std::ofstream f = openOut(cpp); if (!f) { std::cerr << "Cannot write " << cpp << "\n"; return 5; } f << sketch; }
    std::string cxx = nativeCxx();
    std::string cmd = (cxx == "cl" || cxx == "clang-cl")
        ? cxx + " /nologo /EHsc /O1 /w /I " + shq(dir.string()) + " " + shq(cpp) + " /Fe:" + shq(outPath)
        : cxx + " -std=c++11 -O1 -w -I " + shq(dir.string()) + " " + shq(cpp) + " -o " + shq(outPath);
#ifdef _WIN32
    if (cxx == "cl") cmd = msvcEnvPrefix() + cmd;
#endif
    if (int rc = runCommand(cmd); rc != 0) {
        std::cerr << target << " --sim: the program did not compile for this computer (compiler exit "
                  << rc << ") — that is a Raku++ bug; the C++ is kept in " << dir.string() << "\n";
        return 5;
    }
    fs::remove_all(dir, ec);
    if (!g_quiet) std::cerr << "Compiled (" << (microbit ? "micro:bit program" : "arduino sketch") << ", simulated board) " << srcName << " -> " << outPath << "\n";
    return 0;
}

// back with a clear message if the program uses an unsupported construct.
// --rat=fat --exe: the binary keeps the setting. It is a default the run reads
// at an overflow, not a change to the tree, so it is compiled in as the
// statement that sets it for the process.
static void ratFatInto(Program& prog) {
    if (rakupp::ratnum::mode() != rakupp::ratnum::Mode::Fat) return;
    Lexer lx("PROCESS::<$RAT-OVERFLOW> = FatRat;");
    Parser ps(lx.tokenize());
    Program pre = ps.parseProgram();
    prog.stmts.insert(prog.stmts.begin(), std::make_move_iterator(pre.stmts.begin()), std::make_move_iterator(pre.stmts.end()));
}

static int compileNative(const std::string& src, const std::string& srcName, std::string outPath, const std::string& selfExe, bool optimize = false, const std::string& ccOpt = "-O2",
                         const std::vector<std::string>& libPaths = {}) {
    if (outPath.empty()) outPath = defaultOut(srcName);
    ensureExeSuffix(outPath);
    if (outIsDirectory(outPath)) { std::cerr << "Cannot write " << outPath << ": is a directory\n"; return 5; }

    std::string cpp;
    // the native module bodies (AotModules.h), and what re-assembling the file
    // without some of them needs
    ModuleAot aot;
    std::vector<BundledModule> aotMods;
    std::string cppProgram, modDecls, modCalls;
    try {
        Lexer lexer(src);
        lexer.tolerant_ = true;
        Parser parser(lexer.tokenize());
        parser.declPod_ = lexer.declPod_;  // `#=` param descriptions — the usage option list
        parser.leadPod_ = lexer.leadPod_;  // `#|` leading declarator pod (.WHY, MAIN's description)
        parser.src_ = &src;
        parser.libPaths_ = effectiveSearchPath(libPaths); // find a `use`d module's operators
        parser.srcFile_ = srcName;
        Program prog = parser.parseProgram();
        rakupp::ratnum::compileUnit(prog, srcName);   // --rat=num
        ratFatInto(prog);                             // --rat=fat
        applyCompileTimeValues(prog, g_ct);
        // The program is compiled; its MODULES ride along as parsed ASTs, so the
        // binary is self-sufficient. (Natively compiling module code is a separate
        // step — most module files declare a package, which codegen does not take.)
        // The graph is walked BEFORE transpiling because codegen needs the names
        // those modules export: it resolves calls by name, so an exported sub that
        // collides with a built-in has to be known to reach it at all.
        std::set<std::string> moduleExports;
        std::vector<ModuleSkip> skips;
        std::set<std::string> natives, engineAnswered;
        // (the parser's search path: the command line's, and what the program's
        // own `use lib` added — a module found there is embedded too, #189)
        auto mods = collectModuleGraph(prog, parser.libPaths_, &moduleExports,
                                       &skips, &natives, nullptr, &engineAnswered);
        if (!reportModuleEmbedding("--exe", mods, skips, natives)) return 4;
        aotMods = mods;
        // A module that supplies a metaclass (EXPORTHOW) builds the program's
        // classes itself, and a slang's EXPORT runs under the parse's $*LANG:
        // neither happens to a natively registered class or a run-time `use`.
        for (auto& m : mods)
            for (const char* w : {"EXPORTHOW", "$*LANG"})
                if (m.src.find(w) != std::string::npos)
                    throw CodegenError{"a module (" + m.name + ") that " +
                                       (w[0] == 'E' ? "supplies a metaclass (EXPORTHOW)" : "is a slang ($*LANG)")};
        cpp = transpileToCpp(prog, optimize, absPath(srcName), moduleExports, src, g_slim.cut[kSlimEval]);
        if (!mods.empty()) {
            std::ostringstream decls, calls;
            // (an EVAL parses at run time, and reads a `use`d module's operators off its source)
            bool evals = src.find("EVAL") != std::string::npos;
            for (auto& m : mods) evals = evals || m.src.find("EVAL") != std::string::npos;
            emitModuleTable(mods, decls, calls, /*withSources=*/evals && !g_slim.cut[kSlimEval]);
            aot = buildModuleAot(mods, moduleExports, optimize);
            modDecls = decls.str(); modCalls = calls.str(); cppProgram = cpp;
            std::string ad, ac;
            assembleModuleAot(mods, aot, ad, ac);
            cpp = injectModuleTable(cpp, modDecls + ad, modCalls + ac);
        }
        // The scan (SLIM-PLAN P4), over the same Program and the same module
        // graph codegen just compiled — and only AFTER transpile succeeded:
        // the CodegenError fallback above bundles an interpreter, where
        // nothing can be proven unused (compileToExe says so itself).
        if (slimScans()) applySlimScan(slimScan(prog, mods, engineAnswered));
    } catch (const ParseError& e) {
        std::cerr << "===SORRY!=== Parse error at line " << e.line << ": " << e.what() << "\n";
        return 2;
    } catch (const CodegenError& e) {
        // Any construct outside the native subset: fall back to AOT bundling so
        // `--exe` still produces a correct binary for the full language.
        std::cerr << "note: " << e.msg << (e.line ? " (line " + std::to_string(e.line) + ")" : std::string())
                  << " — not yet natively compiled; bundling the program with the interpreter "
                     "instead, its routines compiled natively where they can be.\n";
        return compileToExe(src, srcName, outPath, selfExe, libPaths, /*moduleBodies=*/true, optimize); // keep -I modules bundled
    }

    std::string lib, inc;
    if (!findRuntime(selfExe, lib, inc)) {
        std::cerr << "Cannot find runtime library. Looked for:\n                 " << lib << "\n"
                  << "(build rakupp first: cmake --build build; or set RAKUPP_HOME)\n";
        return 5;
    }

    std::string genPath = outPath + ".rakupp.gen.cpp";
    cpp += slimManifestTU("native");
    { std::ofstream g = openOut(genPath); if (!g) { std::cerr << "Cannot write " << genPath << "\n"; return 5; } g << cpp; }

    std::vector<std::string> rtLibs; std::string missingLib;
    if (!findRuntimeSet(lib, rtLibs, missingLib)) {
        std::cerr << "Runtime archive set is incomplete. Missing:\n                 " << missingLib
                  << "\n(the archives ship together — rebuild rakupp: cmake --build build; or reinstall)\n";
        return 5;
    }
    std::string expList, extra;
    if (programHostsExtension(src)) extra = extExportFlag(outPath, expList);
    std::string cxx = nativeCxx(lib);
    std::string cmd = compileCmd(cxx, ccOpt, inc, genPath, rtLibs, outPath, extra,
                                 exePchFlags(cxx, nativeCflags(ccOpt), inc, selfExe));
    int rc = compileDroppingAot(cmd, genPath, outPath, aot, aotMods, [&]() {
        if ((size_t)aot.live() == aot.routines.size() && !cpp.empty()) return cpp;   // the first attempt, as written
        std::string ad, ac;
        assembleModuleAot(aotMods, aot, ad, ac);
        return injectModuleTable(cppProgram, modDecls + ad, modCalls + ac) + slimManifestTU("native");
    }, "--exe", /*fallsBack=*/true);
    if (!std::getenv("RAKUPP_KEEPGEN")) removeFile(genPath);
    if (!expList.empty()) removeFile(expList);
    if (rc != 0) {
        // The backend took the program and the C++ it wrote does not compile —
        // its bug, not the program's: bundle, as for a construct it refuses,
        // rather than leave the user without a binary (a bundle that fails to
        // compile as well is a toolchain problem, and says so itself).
        std::cerr << "note: the C++ for " << srcName << " did not compile (compiler exit " << rc
                  << "); bundling the program with the interpreter instead, its routines compiled natively "
                     "where they can be.\n";
#ifdef _WIN32
        winCompilerHint(lib, cxx, rc);
#endif
        return compileToExe(src, srcName, outPath, selfExe, libPaths, /*moduleBodies=*/true, optimize);
    }
    if (!g_quiet) std::cerr << "Compiled (native) " << srcName << " -> " << outPath << "\n";
    return 0;
}

// Real AOT: parse ahead of time, then emit C++ that rebuilds the AST at startup
// and interprets it (no lexing/parsing in the produced binary). Falls back to
// source bundling for any construct the AST emitter can't reconstruct.
static int compileAotAst(const std::string& src, const std::string& srcName, std::string outPath, const std::string& selfExe,
                         const std::vector<std::string>& libPaths = {}) {
    if (outPath.empty()) outPath = defaultOut(srcName);
    ensureExeSuffix(outPath);
    if (outIsDirectory(outPath)) { std::cerr << "Cannot write " << outPath << ": is a directory\n"; return 5; }
    // The scan is `--exe`-only until SLIM-PLAN P7 (an AOT binary interprets a
    // rebuilt AST; the same scan APPLIES in principle, it just is not wired).
    // Loud rather than quietly weaker; explicit ±feature still works here.
    if (slimScans())
        std::cerr << "--slim: the feature scan covers --exe only (SLIM-PLAN P7); --aot keeps "
                     "every feature (explicit ±feature still applies).\n";
    std::string cpp, finish;
    try {
        Lexer lexer(src);
        lexer.tolerant_ = true;
        Parser parser(lexer.tokenize());
        parser.declPod_ = lexer.declPod_;  // `#=` param descriptions — the usage option list
        parser.leadPod_ = lexer.leadPod_;  // `#|` leading declarator pod (.WHY, MAIN's description)
        parser.src_ = &src;
        parser.libPaths_ = effectiveSearchPath(libPaths); // find a `use`d module's operators
        parser.srcFile_ = srcName;
        finish = lexer.finishData();
        Program prog = parser.parseProgram();
        rakupp::ratnum::compileUnit(prog, srcName);   // --rat=num
        ratFatInto(prog);                             // --rat=fat
        applyCompileTimeValues(prog, g_ct);
        // Everything the program `use`s, resolved and parsed NOW, so the binary
        // carries it. Anything unresolvable is simply absent and falls back to a
        // run-time load — see collectModuleGraph.
        std::vector<ModuleSkip> skips;
        std::set<std::string> natives;
        auto mods = collectModuleGraph(prog, parser.libPaths_, nullptr,
                                       &skips, &natives);
        if (!reportModuleEmbedding("--aot", mods, skips, natives)) return 4;
        std::ostringstream ss;
        emitAstProgram(prog, ss, baseOf(srcName), finish, mods);
        cpp = ss.str();
    } catch (const ParseError& e) {
        std::cerr << "===SORRY!=== Parse error at line " << e.line << ": " << e.what() << "\n";
        return 2;
    } catch (const AstEmitError& e) {
        std::cerr << "note: " << e.msg << " — falling back to source bundling.\n";
        return compileToExe(src, srcName, outPath, selfExe, libPaths); // keep -I modules bundled
    }

    std::string lib, inc;
    if (!findRuntime(selfExe, lib, inc)) {
        std::cerr << "Cannot find runtime library. Looked for:\n                 " << lib << "\n"
                  << "(build rakupp first: cmake --build build; or set RAKUPP_HOME)\n";
        return 5;
    }
    std::string genPath = outPath + ".rakupp.ast.cpp";
    cpp += slimManifestTU("aot");
    { std::ofstream g = openOut(genPath); if (!g) { std::cerr << "Cannot write " << genPath << "\n"; return 5; } g << cpp; }
    std::vector<std::string> rtLibs; std::string missingLib;
    if (!findRuntimeSet(lib, rtLibs, missingLib)) {
        std::cerr << "Runtime archive set is incomplete. Missing:\n                 " << missingLib
                  << "\n(the archives ship together — rebuild rakupp: cmake --build build; or reinstall)\n";
        return 5;
    }
    std::string expList, extra;
    if (programHostsExtension(src)) extra = extExportFlag(outPath, expList);
    std::string cxx = nativeCxx(lib);
    std::string cmd = compileCmd(cxx, "-O2", inc, genPath, rtLibs, outPath, extra);
    int rc = runCommand(cmd);
    if (!std::getenv("RAKUPP_KEEPGEN")) removeFile(genPath);
    if (!expList.empty()) removeFile(expList);
    if (rc != 0) {
        std::cerr << "Compilation failed (compiler exit " << rc << ")\n";
#ifdef _WIN32
        winCompilerHint(lib, cxx, rc);
#endif
        return 5;
    }
    if (!g_quiet) std::cerr << "Compiled (AOT) " << srcName << " -> " << outPath << "\n";
    return 0;
}

// ---- the --slim directives (SLIM-PLAN P5) ---------------------------------

static long long slimFileBytes(const std::string& p) {
    std::ifstream f(p, std::ios::binary | std::ios::ate);
    return f ? (long long)f.tellg() : -1;
}
static std::string slimHuman(long long b) {
    if (b < 0) return "?";
    char buf[32];
    if (b >= 1024 * 1024) snprintf(buf, sizeof buf, "%.1f MB", b / 1048576.0);
    else                  snprintf(buf, sizeof buf, "%lld KB", b / 1024);
    return buf;
}
// What an archive holds that can reach a binary is less than its file size:
// symbol and string tables, relocation records and the archive index never
// do. For unicode-names they were 1.6 MB of a 3.5 MB file, so the file sizes
// promised 8.3 MB from a cut that saved 5.0 (issue #166). What does reach a
// binary is the members' allocated sections — code, constant tables,
// initialised data — and that is what these sum. Against real cuts (arm64
// macOS, 2026-10-18; SLIM-PLAN) the three Unicode features land within 1%,
// and eval reads 17% over: dead-strip drops some parser code that nothing
// reaches, even when eval is kept.
static uint64_t slimLE(const unsigned char* p, int n) {
    uint64_t v = 0;
    for (int i = n - 1; i >= 0; i--) v = (v << 8) | p[i];
    return v;
}

// One object file's allocated section bytes: Mach-O, ELF, or COFF (plain or
// /bigobj, as MSVC compiles here). -1 for anything else (LTO bitcode, say).
static long long slimObjectBytes(const unsigned char* p, size_t n) {
    auto in = [&](size_t off, size_t len) { return off <= n && len <= n - off; };
    if (n >= 4 && (slimLE(p, 4) == 0xfeedfacf || slimLE(p, 4) == 0xfeedface)) {
        bool w = slimLE(p, 4) == 0xfeedfacf;
        size_t off = w ? 32 : 28, segHdr = w ? 72 : 56, secLen = w ? 80 : 68;
        if (!in(0, off)) return -1;
        long long sum = 0;
        for (uint64_t c = 0, ncmds = slimLE(p + 16, 4); c < ncmds; c++) {
            if (!in(off, 8)) return -1;
            uint64_t cmd = slimLE(p + off, 4), cmdsize = slimLE(p + off + 4, 4);
            if (cmdsize < 8 || !in(off, cmdsize)) return -1;
            if (cmd == (w ? 0x19u : 0x1u)) {                 // LC_SEGMENT(_64)
                if (cmdsize < segHdr) return -1;
                uint64_t nsects = slimLE(p + off + (w ? 64 : 48), 4);
                if (nsects > (cmdsize - segHdr) / secLen) return -1;
                for (uint64_t s = 0; s < nsects; s++) {
                    const unsigned char* q = p + off + segHdr + s * secLen;
                    uint64_t size  = w ? slimLE(q + 40, 8) : slimLE(q + 36, 4);
                    uint64_t flags = slimLE(q + (w ? 64 : 56), 4);
                    uint64_t type  = flags & 0xff;
                    bool zerofill = type == 0x1 || type == 0xc || type == 0x12;
                    // S_ATTR_DEBUG marks __DWARF and __LD,__compact_unwind,
                    // which the linker folds into a far smaller __unwind_info
                    if (!zerofill && !(flags & 0x02000000)) sum += (long long)size;
                }
            }
            off += cmdsize;
        }
        return sum;
    }
    if (n >= 6 && memcmp(p, "\x7f" "ELF", 4) == 0) {
        bool w = p[4] == 2;
        if (p[5] != 1) return -1;                            // no big-endian target ships
        if (!in(0, w ? 64 : 52)) return -1;
        uint64_t shoff = w ? slimLE(p + 0x28, 8) : slimLE(p + 0x20, 4);
        uint64_t shentsize = slimLE(p + (w ? 0x3a : 0x2e), 2);
        uint64_t shnum = slimLE(p + (w ? 0x3c : 0x30), 2);
        uint64_t sizeAt = w ? 0x20 : 0x14;
        if (shoff == 0) return 0;
        if (shentsize < sizeAt + (w ? 8 : 4) || !in(shoff, shentsize)) return -1;
        if (shnum == 0) shnum = slimLE(p + shoff + sizeAt, w ? 8 : 4);  // the count overflowed into section 0
        if (shnum > (n - shoff) / shentsize) return -1;
        long long sum = 0;
        for (uint64_t s = 0; s < shnum; s++) {
            const unsigned char* q = p + shoff + s * shentsize;
            uint64_t type = slimLE(q + 4, 4), flags = slimLE(q + 8, w ? 8 : 4);
            if ((flags & 0x2) && type != 8)                  // SHF_ALLOC, not SHT_NOBITS
                sum += (long long)slimLE(q + sizeAt, w ? 8 : 4);
        }
        return sum;
    }
    uint64_t nsec = 0, table = 0;
    static const unsigned char kBigObj[16] = {0xc7, 0xa1, 0xba, 0xd1, 0xee, 0xba, 0xa9, 0x4b,
                                              0xaf, 0x20, 0xfa, 0xf6, 0x6a, 0xa4, 0xdc, 0xb8};
    if (n >= 56 && slimLE(p, 2) == 0 && slimLE(p + 2, 2) == 0xffff) {
        if (slimLE(p + 4, 2) < 2 || memcmp(p + 12, kBigObj, 16) != 0) return -1;
        nsec = slimLE(p + 44, 4);
        table = 56;
    }
    else if (n >= 20) {
        uint64_t machine = slimLE(p, 2);
        if (machine != 0x8664 && machine != 0xaa64 && machine != 0x14c &&
            machine != 0x1c4 && machine != 0xa641) return -1;
        nsec = slimLE(p + 2, 2);
        table = 20 + slimLE(p + 16, 2);
    }
    else return -1;
    if (!in(table, 0) || nsec > (n - table) / 40) return -1;
    long long sum = 0;
    for (uint64_t s = 0; s < nsec; s++) {
        const unsigned char* q = p + table + s * 40;
        // uninitialised data, linker directives, removed and discardable
        // (.debug$S) sections never take bytes in the image
        if (slimLE(q + 36, 4) & (0x80 | 0x200 | 0x800 | 0x02000000)) continue;
        sum += (long long)slimLE(q + 16, 4);
    }
    return sum;
}

// Sum slimObjectBytes over every member of an ar archive — BSD, GNU and the
// MSVC .lib share the container. -1 if the file is not one, or any member is
// unreadable: then nothing it says can be trusted.
static long long slimArchiveCodeBytes(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return -1;
    std::string buf((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    const unsigned char* p = (const unsigned char*)buf.data();
    size_t n = buf.size(), off = 8;
    if (n < 8 || memcmp(p, "!<arch>\n", 8) != 0) return -1;
    long long sum = 0;
    int objects = 0;
    while (off + 60 <= n) {
        const char* h = (const char*)p + off;
        if (h[58] != '`' || h[59] != '\n') return -1;
        std::string name(h, 16);
        size_t size = strtoull(std::string(h + 48, 10).c_str(), nullptr, 10);
        size_t data = off + 60;
        if (size > n - data) return -1;
        size_t skip = 0;                                     // BSD: a long name leads the data
        if (name.compare(0, 3, "#1/") == 0) skip = strtoul(name.c_str() + 3, nullptr, 10);
        if (skip > size) return -1;
        if (skip) name.assign((const char*)p + data, skip);
        // the indexes: BSD's __.SYMDEF, GNU's "/" "//" "/SYM64/", the .lib's
        // linker members — a "/" with a digit after it is a long-named object
        bool index = name.compare(0, 9, "__.SYMDEF") == 0 ||
                     (name[0] == '/' && !(name.size() > 1 && name[1] >= '0' && name[1] <= '9'));
        if (!index) {
            long long b = slimObjectBytes(p + data + skip, size - skip);
            if (b < 0) return -1;
            sum += b;
            objects++;
        }
        off = data + size + (size & 1);
    }
    return objects ? sum : -1;
}

// The four features' weight: their archives' code and data where every
// archive reads (true), else the archive file sizes, an overestimate (false).
static bool slimArchiveBytes(const std::string& selfExe, long long out[4]) {
    std::string lib, inc;
    for (int i = 0; i < 4; i++) out[i] = -1;
    if (!findRuntime(selfExe, lib, inc)) return false;
    bool msvcFamily = lib.size() >= 4 && lib.compare(lib.size() - 4, 4, ".lib") == 0;
    std::string dir = dirOf(lib), path[4];
    bool code = true;
    for (int i = 0; i < 4; i++) {
        path[i] = dir + (msvcFamily ? "/rakupp_" + std::string(kSlimArchives[i]) + ".lib"
                                    : "/librakupp_" + std::string(kSlimArchives[i]) + ".a");
        out[i] = slimArchiveCodeBytes(path[i]);
        if (out[i] < 0) code = false;
    }
    if (!code)
        for (int i = 0; i < 4; i++) out[i] = slimFileBytes(path[i]);
    return code;
}

// --slim=help: the key documents itself — grammar, feature table with the
// REAL archive sizes beside this rakupp, directives. Needs no source file.
static int slimHelp(const std::string& selfExe) {
    long long b[4];
    bool code = slimArchiveBytes(selfExe, b);
    std::cout <<
        "--slim[=SPEC] — how much of itself a compiled binary keeps (docs/guide/CLI.md)\n"
        "\n"
        "SPEC is comma-separated: one LEVEL, ±symbols, ±FEATURE, or a DIRECTIVE.\n"
        "\n"
        "levels (at most one; no --slim flag at all = safe):\n"
        "  none      nothing at all: no dead-strip, symbols kept (for debugging)\n"
        "  safe      dead-strip + strip symbols; no feature removed, no analysis\n"
        "  auto      what bare --slim means: safe, plus cut every feature the scan\n"
        "            PROVES unused; any dynamic construct (EVAL, ::($name), <$re>, …)\n"
        "            keeps everything, and stderr says which construct\n"
        "  max       auto, but ignoring those constructs — a wrong cut throws\n"
        "            X::Feature::NotBuilt at run time, never crashes or lies\n"
        "\n"
        "features (+keep / -cut, overriding the level; a named feature beats a group),\n"
        << (code ? "with the code and data each one adds to a binary:\n"
                 : "with their archive file sizes, an overestimate of what each adds:\n");
    const char* what[4] = {"uniname/uniparse/unival",
                           "unicmp, coll, .collate (DUCET)",
                           "uniprop by name, <:Prop> regexes",
                           "EVAL, require, regex code blocks"};
    for (int i = 0; i < 4; i++) {
        char line[128];
        snprintf(line, sizeof line, "  %-18s %-33s %s\n",
                 kSlimFeatures[i], what[i], slimHuman(b[i]).c_str());
        std::cout << line;
    }
    std::cout <<
        "  unicode            the three Unicode features as a group\n"
        "  all                all four\n"
        "  symbols            the symbol table (+symbols: readable crash reports)\n"
        "\n"
        "directives (one per SPEC; help stands alone):\n"
        "  help      this text\n"
        "  list      what this compile would keep and cut, and why (does not compile)\n"
        "  why:FEAT  every site that forces FEAT to be kept\n"
        "  verify    build slim AND full, run both, emit only if outputs agree\n"
        "\n"
        "Examples:\n"
        "  rakupp --exe prog.raku --slim                  # sound automatic pruning\n"
        "  rakupp --exe prog.raku --slim=max,+unicode     # smallest, Unicode intact\n"
        "  rakupp --exe prog.raku --slim=safe,-eval       # one deliberate cut, no scan\n"
        "  rakupp --exe prog.raku --slim=list             # what would happen, and why\n"
        "\n"
        "rakupp --exe-info BIN prints a compiled binary's embedded build manifest.\n";
    return 0;
}

// --slim=list / --slim=why:FEAT — analyse exactly what the compile would do
// (same parse, same module graph, same scan, same slimDecide) and stop.
static int slimExplain(const std::string& src, const std::string& srcName,
                       const std::string& selfExe, const std::vector<std::string>& libPaths,
                       const char* modeNote) {
    Program prog;
    std::vector<BundledModule> mods;
    std::set<std::string> engineAnswered;
    try {
        Lexer lexer(src);
        lexer.tolerant_ = true;
        Parser parser(lexer.tokenize());
        parser.src_ = &src;
        parser.libPaths_ = effectiveSearchPath(libPaths);
        parser.srcFile_ = srcName;
        prog = parser.parseProgram();
        mods = collectModuleGraph(prog, parser.libPaths_, nullptr, nullptr, nullptr,
                                  nullptr, &engineAnswered);
    } catch (const ParseError& e) {
        std::cerr << "===SORRY!=== Parse error at line " << e.line << ": " << e.what() << "\n";
        return 2;
    }
    SlimScanResult sr = slimScan(prog, mods, engineAnswered);
    SlimDecision d[4];
    slimDecide(sr, d);
    const char* lvl = g_slim.level == SlimLevel::None ? "none"
                    : g_slim.level == SlimLevel::Safe ? "safe"
                    : g_slim.level == SlimLevel::Auto ? "auto" : "max";

    if (g_slim.directive == SlimDirective::List) {
        long long b[4];
        bool code = slimArchiveBytes(selfExe, b);
        std::cout << "--slim=" << lvl << " for " << srcName << " (" << modeNote << "):\n";
        long long cutBytes = 0, cuttable = 0;
        for (int i = 0; i < 4; i++) {
            if (b[i] > 0) cuttable += b[i];
            if (d[i].cut && b[i] > 0) cutBytes += b[i];
            char line[160];
            snprintf(line, sizeof line, "  %-18s %-5s %8s   ",
                     kSlimFeatures[i], d[i].cut ? "cut" : "keep", slimHuman(b[i]).c_str());
            std::cout << line << d[i].why << "\n";
        }
        if (g_slim.level == SlimLevel::Auto && !sr.triggers.empty()) {
            std::cout << "dynamic constructs keeping everything (--slim=max cuts anyway):\n";
            for (const auto& t : sr.triggers) std::cout << "  " << t << "\n";
        }
        else if (g_slim.level == SlimLevel::Max && !sr.triggers.empty()) {
            std::cout << "dynamic constructs IGNORED by max (a wrong cut throws at run time):\n";
            for (const auto& t : sr.triggers) std::cout << "  " << t << "\n";
        }
        std::cout << "would cut " << slimHuman(cutBytes) << " of " << slimHuman(cuttable)
                  << (code ? " cuttable (the code and data in the archives)\n"
                           : " cuttable (archive file sizes, an overestimate)\n");
        return 0;
    }

    // why:FEAT
    int fi = 0;
    for (int i = 0; i < 4; i++) if (g_slim.whyFeat == kSlimFeatures[i]) fi = i;
    std::cout << (d[fi].cut ? "cut" : "kept") << ": " << g_slim.whyFeat
              << " for " << srcName << " under --slim=" << lvl
              << " — " << d[fi].why << "\n";
    bool any = false;
    for (const auto& site : sr.sites) {
        if (site.feat != fi) continue;
        any = true;
        char line[160];
        snprintf(line, sizeof line, "  %-36s %s%s\n", site.what.c_str(),
                 site.where.empty() ? "the program" : ("module " + site.where).c_str(),
                 site.line ? (", line " + std::to_string(site.line)).c_str() : "");
        std::cout << line;
    }
    if (!any && !d[fi].cut && g_slim.level == SlimLevel::Auto && !sr.triggers.empty()) {
        std::cout << "  no direct use — a dynamic construct keeps every feature:\n";
        for (const auto& t : sr.triggers) std::cout << "    " << t << "\n";
    }
    else if (!any)
        std::cout << "  no use anywhere in the program or its modules\n";
    return 0;
}

// --slim=verify (SLIM-PLAN defence 7): build the slim binary AND a full
// reference (same strip settings, no cuts), run both bare, and emit the slim
// one only if stdout, stderr and exit status agree. A nondeterministic
// program cannot agree with anything — verify refuses it too, and says so.
static int slimVerify(char modeCh, const std::string& src, const std::string& srcName,
                      std::string outPath, const std::string& selfExe, bool optimize,
                      const std::string& ccOpt, const std::vector<std::string>& libPaths) {
    if (outPath.empty()) outPath = defaultOut(srcName);
    ensureExeSuffix(outPath);
    if (outIsDirectory(outPath)) { std::cerr << "Cannot write " << outPath << ": is a directory\n"; return 5; }
    g_ct = computeCompileTimeValues(src, srcName, libPaths);   // once, for both builds
    auto build = [&](const std::string& out) -> int {
        if (modeCh == 'x') return compileNative(src, srcName, out, selfExe, optimize, ccOpt, libPaths);
        if (modeCh == 'a') return compileAotAst(src, srcName, out, selfExe, libPaths);
        return compileToExe(src, srcName, out, selfExe, libPaths);
    };
    SlimSpec saved = g_slim;
    std::string fullBin = outPath + ".verify-full", slimBin = outPath + ".verify-slim";
    // the full reference: identical strip, no cuts, no scan
    g_slim = SlimSpec{};
    g_slim.deadStrip = saved.deadStrip;
    g_slim.stripSyms = saved.stripSyms;
    int rc = build(fullBin);
    if (rc == 0) {
        g_slim = saved;
        g_slim.directive = SlimDirective::None;
        rc = build(slimBin);
    }
    g_slim = saved;
    if (rc != 0) { removeFile(fullBin); removeFile(slimBin); return rc; }
    std::string of = outPath + ".vf-out", ef = outPath + ".vf-err";
    std::string os = outPath + ".vs-out", es = outPath + ".vs-err";
    int xf = runCommand(shq(fullBin) + " > " + shq(of) + " 2> " + shq(ef));
    int xs = runCommand(shq(slimBin) + " > " + shq(os) + " 2> " + shq(es));
    auto slurp = [](const std::string& p) {
        std::ifstream f(p, std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    };
    bool agree = xf == xs && slurp(of) == slurp(os) && slurp(ef) == slurp(es);
    for (const auto& p : {of, ef, os, es}) removeFile(p);
    removeFile(fullBin);
    if (!agree) {
        removeFile(slimBin);
        // raw status compared above (finer: signals differ too); decoded here
        int df = xf, ds = xs;
#ifndef _WIN32
        if (df > 255) df >>= 8;
        if (ds > 255) ds >>= 8;
#endif
        std::cerr << "--slim=verify: the slim and full binaries DISAGREE — nothing emitted.\n"
                     "(exit " << df << " vs " << ds << "; run --slim=list to see the cuts. If the\n"
                     " program is nondeterministic, verify cannot judge it.)\n";
        return 6;
    }
    removeFile(outPath);                       // Windows rename() will not overwrite
    if (std::rename(slimBin.c_str(), outPath.c_str()) != 0) {
        std::cerr << "Cannot move " << slimBin << " to " << outPath << "\n";
        return 5;
    }
    if (!g_quiet) std::cerr << "verified: slim and full agree — emitted " << outPath << " (slim)\n";
    return 0;
}

// ---------------------------------------------------------------------------

// --env-file=FILE (node, deno): KEY=VALUE lines into the environment before
// anything runs. dotenv's grammar, the useful subset: blank lines and `#`
// comments skipped, an optional `export ` prefix, single- or double-quoted
// values (double quotes take \n \t \r \\ \"), an unquoted value running to
// the end of the line with a trailing ` # comment` dropped. A variable the
// environment already has is KEPT — the file supplies defaults, it does not
// override the shell (node's rule too). Returns an error message, or "".
static void putEnv(const std::string& key, const std::string& val, bool overwrite) {
#if defined(_WIN32)
    if (overwrite || !std::getenv(key.c_str())) _putenv_s(key.c_str(), val.c_str());
#else
    setenv(key.c_str(), val.c_str(), overwrite ? 1 : 0);
#endif
}
static void dropEnv(const std::string& key) {
#if defined(_WIN32)
    _putenv_s(key.c_str(), "");
#else
    unsetenv(key.c_str());
#endif
}
// --rat=compare: the program runs three times, as written, with
// RAKUPP_RAT=num and with RAKUPP_RAT=fat, each with its output in a file, and
// the answer is whether they agree and how long each took. Running it again
// is the point, and it is why this is a value the user asks for and not
// something --rat=check does on its own: a program that writes files or
// talks to a network does that every time.
//
// The exact run may never end: a value squared in a loop doubles its digits
// each time round. So it is given ten times what the run as written took, and
// five seconds at the least, and is stopped there. Stopping a child needs its
// pid, hence fork and exec here where the rest of this file uses system();
// Windows, which has neither, leaves the exact run out.
#if !defined(_WIN32)
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#endif
static int ratCompare(int argc, char** argv) {
    namespace fs = std::filesystem;
    std::vector<std::string> args;
    std::string cmd, shown;
    bool dropped = false, pastFlags = false;
    for (int i = 0; i < argc; i++) {
        const std::string a = argv[i];
        if (!dropped && a == "--rat=compare") { dropped = true; continue; }
        cmd += (i ? " " : "") + shq(a);
        args.push_back(a);
        if (i && !pastFlags && (a.empty() || a[0] != '-')) { pastFlags = true; shown = a; }
    }
    std::error_code ec;
    const std::string base = (fs::temp_directory_path(ec) / ("rakupp-rat-" + std::to_string((long long)
        std::chrono::steady_clock::now().time_since_epoch().count()))).string();
    const std::string in = base + ".in";
    // Every run has to be given the same input. A file on standard input
    // (`< data.txt`) is read once here and handed to each; anything else, a
    // terminal or a pipe that may never end, is not read at all, and the
    // runs get an empty input.
#ifdef _WIN32
    struct _stat64 st;
    const bool isFile = ::_fstat64(::_fileno(stdin), &st) == 0 && (st.st_mode & _S_IFMT) == _S_IFREG;
    const bool exact = false;
#else
    struct stat st;
    const bool isFile = ::fstat(0, &st) == 0 && S_ISREG(st.st_mode);
    const bool exact = true;
#endif
    if (isFile) { std::ofstream f = openOut(in); f << std::cin.rdbuf(); }
    auto slurp = [](const std::string& p) { std::ifstream f(p, std::ios::binary); return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>()); };
    struct Run { std::string out, err; int rc = 0; double s = 0; bool stopped = false; };
    // mode: the RAKUPP_RAT of the run, null for none. limit: seconds after
    // which the run is stopped, 0 for never.
    auto run = [&](const char* tag, const char* mode, double limit) {
        if (mode) putEnv("RAKUPP_RAT", mode, true); else dropEnv("RAKUPP_RAT");
        Run r;
        const std::string o = base + "." + tag + "-out", e = base + "." + tag + "-err";
        const auto t0 = std::chrono::steady_clock::now();
        auto elapsed = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); };
#ifdef _WIN32
        (void)limit;
        r.rc = runCommand(cmd + " < " + (isFile ? shq(in) : std::string("NUL")) + " > " + shq(o) + " 2> " + shq(e));
#else
        std::vector<char*> av;
        for (auto& a : args) av.push_back(const_cast<char*>(a.c_str()));
        av.push_back(nullptr);
        std::cout.flush(); std::cerr.flush();
        const pid_t pid = forkForExec();
        if (pid == 0) {
            const int fi = ::open(isFile ? in.c_str() : "/dev/null", O_RDONLY);
            const int fo = ::open(o.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
            const int fe = ::open(e.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
            if (fi < 0 || fo < 0 || fe < 0) _exit(126);
            ::dup2(fi, 0); ::dup2(fo, 1); ::dup2(fe, 2);
            ::execvp(av[0], av.data());
            _exit(127);
        }
        int status = 0;
        r.rc = -1;
        while (pid > 0) {
            const pid_t w = ::waitpid(pid, &status, limit > 0 ? WNOHANG : 0);
            if (w == pid) { r.rc = WIFEXITED(status) ? WEXITSTATUS(status) : WIFSIGNALED(status) ? 128 + WTERMSIG(status) : -1; break; }
            if (w < 0 && errno != EINTR) break;
            if (limit > 0 && elapsed() > limit) {
                ::kill(pid, SIGKILL);
                while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
                r.stopped = true;
                break;
            }
            if (limit > 0) ::usleep(2000);
        }
#endif
        r.s = elapsed();
        r.out = slurp(o); r.err = slurp(e);
        removeFile(o); removeFile(e);
        return r;
    };
    std::cerr << "--rat=compare: running " << (shown.empty() ? "the program" : shown) << (exact ? " three times\n" : " twice\n");
    const Run a = run("a", nullptr, 0);
    Run b = run("b", "num", 0);
    // What --rat=num says of its own on stderr (a program that names Rat runs
    // as written) is not the program's output: it is taken out and said below.
    std::string numSays;
    {
        std::string kept;
        for (std::istringstream is(b.err); std::getline(is, kept);) if (kept.rfind("--rat=num: ", 0) == 0) numSays = kept.substr(11);
        if (!numSays.empty()) {
            kept.clear();
            std::string l;
            for (std::istringstream is(b.err); std::getline(is, l);) if (l.rfind("--rat=num: ", 0) != 0) kept += l + "\n";
            b.err = kept;
        }
    }
    const double limit = std::max(5.0, 10 * a.s);
    const Run c = exact ? run("c", "fat", limit) : Run();
    if (isFile) removeFile(in);
    auto lines = [](const std::string& t) {
        std::vector<std::string> ls; std::string l;
        for (std::istringstream is(t); std::getline(is, l);) ls.push_back(l);
        return ls;
    };
    char buf[200];
    auto timed = [&](const char* label, const Run& r) {
        std::snprintf(buf, sizeof buf, "  %-12s %8.3f s", label, r.s);
        std::cerr << buf;
        if (&r != &a && std::fabs(a.s - r.s) >= 0.05) {   // (under 50 ms either way is the machine, not the mode)
            if (r.s > 0 && a.s / r.s >= 1.15) { std::snprintf(buf, sizeof buf, "   %.1f times faster", a.s / r.s); std::cerr << buf; }
            else if (a.s > 0 && r.s / a.s >= 1.15) { std::snprintf(buf, sizeof buf, "   %.1f times slower", r.s / a.s); std::cerr << buf; }
        }
        std::cerr << "\n";
    };
    timed("as written", a);
    timed("--rat=num", b);
    if (exact && !c.stopped) timed("--rat=fat", c);
    else if (exact) {
        std::snprintf(buf, sizeof buf, "  %-12s stopped after %.1f s, ten times the run as written (five seconds at the\n"
                                       "  %-12s least): the exact arithmetic did not finish\n", "--rat=fat", c.s, "");
        std::cerr << buf;
    }
    bool same = true;
    // The part of a line around the column where two lines part: a line of a
    // thousand digits differs at one place, and that is the place to show.
    auto window = [](const std::string& l, size_t col) {
        size_t from = col > 60 ? col - 40 : 0;
        while (from > 0 && ((unsigned char)l[from] & 0xC0) == 0x80) from--;
        std::string w = l.substr(from, 96);
        while (!w.empty() && ((unsigned char)w.back() & 0xC0) == 0x80) w.pop_back();
        return (from ? "..." : "") + w + (from + 96 < l.size() ? "..." : "");
    };
    auto against = [&](const char* flag, const Run& r) {
        if (a.rc != r.rc) {
            same = false;
            std::cerr << "  With " << flag << " the exit status differs: " << a.rc << " as written, " << r.rc << ".\n";
        }
        auto differ = [&](const char* what, const std::string& x, const std::string& y, bool sayWhenSame) {
            const auto lx = lines(x), ly = lines(y);
            if (x == y) {
                if (sayWhenSame)
                    std::cerr << "  With " << flag << " " << what << " is the same (" << lx.size() << (lx.size() == 1 ? " line" : " lines") << ").\n";
                return;
            }
            same = false;
            size_t first = 0, n = 0;
            const size_t most = std::max(lx.size(), ly.size());
            for (size_t i = most; i-- > 0;)
                if ((i < lx.size() ? lx[i] : std::string()) != (i < ly.size() ? ly[i] : std::string())) { first = i; n++; }
            const std::string none = "(no such line)";
            const std::string& l1 = first < lx.size() ? lx[first] : none;
            const std::string& l2 = first < ly.size() ? ly[first] : none;
            size_t col = 0;
            while (col < l1.size() && col < l2.size() && l1[col] == l2[col]) col++;
            std::snprintf(buf, sizeof buf, "    %-12s ", flag);
            std::cerr << "  With " << flag << " " << what << " differs in " << n << " of " << most << (most == 1 ? " line" : " lines")
                      << ", first at line " << first + 1 << ":\n"
                      << "    as written   " << window(l1, col) << "\n" << buf << window(l2, col) << "\n";
        };
        differ("the output", a.out, r.out, true);
        differ("what it wrote to stderr", a.err, r.err, false);
    };
    if (!numSays.empty()) std::cerr << "  With --rat=num nothing changes: " << numSays << ".\n";
    against("--rat=num", b);
    if (exact && !c.stopped) against("--rat=fat", c);
    return same ? 0 : 1;
}

// The flags that only set a knob the environment has, so that every site
// reads one answer and a child process hears it too: a bare --color (always),
// --hints, and --rat=VALUE (RatNum.h). True when `a` was one of them; `rc` is
// then the status to exit with, or -1 to carry on.
static bool knobFlag(const std::string& a, int argc, char** argv, int& rc) {
    rc = -1;
    if (a == "--color" || a == "--colour") { putEnv("RAKUPP_COLOR", "1", true); return true; }
    if (a == "--hints") { putEnv("RAKUPP_HINTS", "1", true); return true; }
    if (a.rfind("--rat=", 0) != 0) return false;
    const std::string v = a.substr(6);
    if (v == "num" || v == "check" || v == "fat") putEnv("RAKUPP_RAT", v, true);
    else if (v == "off") dropEnv("RAKUPP_RAT");
    else if (v == "compare") rc = ratCompare(argc, argv);
    else { std::cerr << "--rat wants num, fat, check, compare or off\n"; rc = 4; }
    return true;
}
static std::string loadEnvFile(const std::string& path) {
    std::ifstream in(path);
    if (!in) return "--env-file: cannot open " + path;
    auto trim = [](const std::string& s) {
        size_t b = s.find_first_not_of(" \t\r"), e = s.find_last_not_of(" \t\r");
        return b == std::string::npos ? std::string() : s.substr(b, e - b + 1);
    };
    std::string line; int no = 0;
    auto at = [&] { return "--env-file: " + path + ":" + std::to_string(no) + ": "; };
    while (std::getline(in, line)) {
        no++;
        std::string t = trim(line);
        if (t.empty() || t[0] == '#') continue;
        if (t.rfind("export ", 0) == 0) t = trim(t.substr(7));
        size_t eq = t.find('=');
        if (eq == std::string::npos) return at() + "expected KEY=VALUE";
        std::string key = trim(t.substr(0, eq)), val = trim(t.substr(eq + 1));
        bool okKey = !key.empty() && (std::isalpha((unsigned char)key[0]) || key[0] == '_');
        for (char c : key) if (!(std::isalnum((unsigned char)c) || c == '_')) okKey = false;
        if (!okKey) return at() + "'" + key + "' is not a variable name";
        if (!val.empty() && (val[0] == '"' || val[0] == '\'')) {
            char q = val[0]; std::string v; size_t k = 1;
            for (; k < val.size() && val[k] != q; k++) {
                if (q == '"' && val[k] == '\\' && k + 1 < val.size()) {
                    char n = val[++k];
                    v += n == 'n' ? '\n' : n == 't' ? '\t' : n == 'r' ? '\r' : n;
                }
                else v += val[k];
            }
            if (k >= val.size()) return at() + "unterminated quote";
            val = v;
        }
        else {
            size_t h = val.find(" #");
            if (h == std::string::npos) h = val.find("\t#");
            if (h != std::string::npos) val = trim(val.substr(0, h));
        }
        putEnv(key, val, /*overwrite*/ false);
    }
    return "";
}

// --json (rustc --error-format=json, gcc -fdiagnostics-format=json): the -c and
// --lint findings as one JSON array, one object per finding — file, line,
// severity, rule, message — for editors and CI to read without parsing prose.
// Column is not carried: the parser records lines only.
static std::string jsonQ(const std::string& s) {
    std::string o = "\"";
    for (unsigned char c : s) {
        if (c == '"') o += "\\\"";
        else if (c == '\\') o += "\\\\";
        else if (c == '\n') o += "\\n";
        else if (c == '\t') o += "\\t";
        else if (c == '\r') o += "\\r";
        else if (c < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); o += b; }
        else o += (char)c;
    }
    return o + "\"";
}
static std::string jsonFinding(const std::string& file, int line, const char* severity,
                               const std::string& rule, const std::string& message) {
    return "{\"file\": " + jsonQ(file) + ", \"line\": " + std::to_string(line)
         + ", \"severity\": \"" + severity + "\", \"rule\": " + jsonQ(rule)
         + ", \"message\": " + jsonQ(message) + "}";
}
static void printJsonFindings(const std::vector<std::string>& items) {
    if (items.empty()) { std::cout << "[]\n"; return; }
    std::cout << "[\n";
    for (size_t i = 0; i < items.size(); i++) std::cout << items[i] << (i + 1 < items.size() ? ",\n" : "\n");
    std::cout << "]\n";
}
// "Undeclared routine": the check a run makes before its first statement
// (Interpreter::checkUndeclaredCalls), on the same terms. True, with the run's
// report and its line, when it refuses the program.
static bool undeclaredRoutineReport(const Program& prog, const std::string& fileName, int& line, std::string& msg) {
    if (!declCheckEnabled() || prog.stmts.empty()) return false;
    Interpreter ci;
    ci.srcFile_ = fileName;
    try { ci.checkUndeclaredCalls(prog.stmts, true); return false; }
    catch (RakuError& e) {
        line = 0;
        msg = e.message;
        if (e.payload.t == VT::Object && e.payload.obj()) {
            auto li = e.payload.obj()->attrs.find("line");
            if (li != e.payload.obj()->attrs.end()) line = (int)li->second.toInt();
        }
        return true;
    }
}
// -c: refuse the program as the run does (issue #264). True when it refused.
static bool refusesUndeclaredRoutines(const Program& prog, const std::string& fileName, bool jsonOut) {
    int line; std::string msg;
    if (!undeclaredRoutineReport(prog, fileName, line, msg)) return false;
    if (jsonOut) { printJsonFindings({jsonFinding(fileName, line, "error", "undeclared-routine", msg)}); return true; }
    std::cerr << "===SORRY!=== Error while compiling " << fileName << "\n" << msg;
    if (line) std::cerr << "\nat " << fileName << ":" << line;
    std::cerr << "\n";
    return true;
}
// --lint: the same refusal as ERROR findings, one per routine on the line it
// is used at ("    nope used at line 2. Did you mean 'note'?" in the report)
static void addUndeclaredRoutineFindings(const Program& prog, const std::string& fileName, const std::string& src,
                                         std::vector<LintFinding>& out) {
    int line; std::string msg;
    if (!undeclaredRoutineReport(prog, fileName, line, msg)) return;
    std::istringstream in(msg);
    std::string l;
    std::getline(in, l);   // "Undeclared routine:" / "Undeclared routines:"
    bool any = false;
    while (std::getline(in, l)) {
        size_t b = l.find_first_not_of(' ');
        if (b == std::string::npos) continue;
        l = l.substr(b);
        size_t at = l.find(" used at line ");
        if (at == std::string::npos) { out.push_back({line, 'E', "undeclared-routine", "Undeclared routine: " + l}); any = true; continue; }
        size_t e = l.find_first_not_of("0123456789", at + 14);
        const int ln = std::atoi(l.c_str() + at + 14);
        out.push_back({ln ? ln : line, 'E', "undeclared-routine",   // "Undeclared routine 'length'. Did you mean 'elems', …?"
                       "Undeclared routine '" + l.substr(0, at) + "'" + (e == std::string::npos ? "" : l.substr(e))});
        any = true;
    }
    if (any) return;
    // an operator's name ("Undefined routine 'infix:<nosuch>'") comes with no
    // line: the first line that spells it
    size_t q = msg.find('\''), q2 = q == std::string::npos ? q : msg.find('\'', q + 1);
    size_t at = q2 == std::string::npos ? q2 : src.find(msg.substr(q + 1, q2 - q - 1));
    if (!line && at != std::string::npos) line = 1 + (int)std::count(src.begin(), src.begin() + at, '\n');
    out.push_back({line ? line : 1, 'E', "undeclared-routine", msg});
}

// --completions=SHELL (rustup, deno, pip): a completion script for bash, zsh
// or fish, generated from this one table so it cannot drift from the parser
// above it. `arg`: 0 = a bare flag, 1 = takes `=VALUE` (optional where the
// parser allows), 2 = takes the next word. `values`: the words a value
// completes to, "FILE" / "DIR" for paths, nullptr for free text.
struct FlagDoc { const char* flag; int arg; const char* values; const char* help; };
static const FlagDoc kFlagDocs[] = {
    {"-e", 2, nullptr, "run CODE"},
    {"-I", 2, "DIR", "add a module search directory"},
    {"-M", 2, nullptr, "load a module before the program"},
    {"-n", 0, nullptr, "run the program once per input line"},
    {"-p", 0, nullptr, "like -n, and print the line after each pass"},
    {"-a", 0, nullptr, "autosplit each record into @F"},
    {"-F", 2, nullptr, "the autosplit separator"},
    {"-l", 0, nullptr, "accepted, lines already arrive chomped"},
    {"-0", 0, nullptr, "NUL-separated records"},
    {"-0777", 0, nullptr, "slurp mode, one record per file"},
    {"-i", 0, nullptr, "edit the argument files in place"},
    {"-x", 0, nullptr, "skip everything before the #! line"},
    {"-c", 0, nullptr, "compile-check only"},
    {"-q", 0, nullptr, "quiet, drop what a mode says about itself"},
    {"--quiet", 0, nullptr, "quiet, drop what a mode says about itself"},
    {"-o", 2, "FILE", "output file (compile modes, --target=js, --target=arduino, --target=microbit, --cpp)"},
    {"-O", 0, nullptr, "optimize (compile modes)"},
    {"--jit", 1, "off on sync verbose stats nocache pch threshold=", "work in progress - compile hot loops while the program runs (off by default)"},
    {"--cnp", 1, "off on verbose stats threshold=", "work in progress - copy-and-patch hot loops, no compiler and no cache (off by default)"},
    {"--jit-info", 0, nullptr, "what is in the JIT kernel cache"},
    {"--jit-clean", 0, nullptr, "empty the JIT kernel cache"},
    {"-h", 0, nullptr, "help"},
    {"--help", 0, nullptr, "help"},
    {"-v", 0, nullptr, "version, build and platform, on one line"},
    {"-V", 0, nullptr, "the full build report"},
    {"--version", 0, nullptr, "version, build and platform, on one line"},
    {"--version-full", 0, nullptr, "the full build report"},
    {"--info", 0, nullptr, "the full build report"},
    {"--doc", 0, nullptr, "render the Pod of the program instead of running it (--doc=Text names the renderer)"},
    {"--lint", 0, nullptr, "static analysis, no run"},
    {"--json", 0, nullptr, "machine-readable -c and --lint findings"},
    {"--ast", 0, nullptr, "print the parsed AST"},
    {"--fmt", 0, nullptr, "format Raku source to stdout (--target=raku; --check lists files that would change, --diff shows what)"},
    {"--rakuast", 0, nullptr, "print the RakuAST VIEW of the program, with the Raku each node renders back to (--target=rakuast; --rakuast=tree drops that column, =attrs adds attributes, =compunit wraps it)"},
    {"--dump-ast", 0, nullptr, "print the parsed AST"},
    {"--ast-roundtrip", 0, nullptr, "check the AST survives the precomp cache"},
    {"--cpp", 0, nullptr, "print the C++ --exe would compile (--target=cpp; -o writes it)"},
    {"--bundle", 0, nullptr, "compile, embedding source and interpreter"},
    {"--aot", 0, nullptr, "compile, embedding the parsed AST"},
    {"--exe", 0, nullptr, "compile natively to C++"},
    {"--slim", 1, "safe auto max none help list verify", "cut unused runtime subsystems from the binary"},
    {"--standalone", 0, nullptr, "a module that cannot be embedded is a build error"},
    {"--static", 0, nullptr, "link the C++ runtime into the compiled binary (Linux, MinGW)"},
    {"--target", 1, "parse ast rakuast js arduino microbit cpp raku", "parse, ast, rakuast, or emit JavaScript, an Arduino sketch, a micro:bit program, C++ or Raku"},
    {"--sim", 0, nullptr, "build the program for this computer, on a simulated board (--target=arduino, --target=microbit)"},
    {"--verify", 0, nullptr, "emit JavaScript only if it agrees with the interpreter"},
    {"--watch", 0, nullptr, "re-run the program whenever it or a library file changes"},
    {"--module", 0, nullptr, "JavaScript export the subs, classes and MAIN"},
    {"--runtime", 0, nullptr, "write just the JavaScript runtime"},
    {"--fallback", 1, "wasm", "accept a program outside the JavaScript core"},
    {"--profile", 1, "FILE", "routine-level wall-time profile"},
    {"--rat", 1, "num fat check compare off", "Rats as Nums, or kept exact as FatRats; check says where the Rats of a program come from"},
    {"--seed", 1, nullptr, "pin the random generator"},
    {"--sandbox", 1, "language", "no files, processes, network, native code or environment for the program"},
    {"--stack-size", 1, nullptr, "the stack of the program thread, the recursion ceiling"},
    {"--env-file", 1, "FILE", "load KEY=VALUE lines into the environment"},
    {"--color", 1, "auto always never", "ANSI colour on stderr and in the REPL"},
    {"--hints", 0, nullptr, "performance hints on stderr (as RAKUPP_HINTS=1)"},
    {"--stagestats", 0, nullptr, "phase timings and module loads on stderr"},
    {"--trace", 0, nullptr, "print each statement as it runs"},
    {"--detect-races", 0, nullptr, "report data races between threads when the program ends (exit 66)"},
    {"--repl-after", 0, nullptr, "run the program, then open a session on its state"},
    {"--auto", 0, nullptr, "install the modules the program uses that are missing, then run it"},
    {"--completions", 1, "bash zsh fish", "print a shell completion script"},
    {"--highlight", 0, nullptr, "syntax-highlight to HTML"},
    {"--ansi", 0, nullptr, "syntax-highlight for a terminal"},
    {"--html", 0, nullptr, "syntax-highlight to HTML"},
    {"--doc-links", 0, nullptr, "link every construct to its docs.raku.org page (--html, --ansi, --json)"},
    {"--precomp-info", 0, nullptr, "where the parsed-module cache is"},
    {"--precomp-clean", 0, nullptr, "empty the parsed-module cache"},
    {"--precomp-modules", 1, "on off", "cache the parse of used modules"},
    {"--precomp-files", 1, "on off", "cache the parse of the main program itself"},
    {"--rat-roundtrip", 1, "on off", "Num.Rat with no epsilon gives the fraction that round-trips"},
    {"--mcp", 0, nullptr, "serve the interpreter over the Model Context Protocol"},
    {"--timeout", 1, nullptr, "seconds a stuck --mcp call gets"},
    {"--lsp", 0, nullptr, "run the Language Server"},
    {"--jupyter", 2, "FILE", "run as a Jupyter kernel against a connection file"},
    {"--jupyter-install", 0, nullptr, "register this binary as the raku kernel"},
    {"--name", 1, nullptr, "kernel name (--jupyter-install)"},
    {"--prefix", 1, "DIR", "kernel location (--jupyter-install)"},
    {"--exe-info", 2, "FILE", "the build manifest embedded in a compiled binary"},
    {"--ffi-info", 0, nullptr, "which FFI backend NativeCall will use"},
    {"--ll-exception", 0, nullptr, "every frame of an uncaught error"},
};
static const char* kSubcommandDocs[][2] = {
    {"install", "fetch, test and install modules"},
    {"uninstall", "remove installed modules"},
    {"reinstall", "uninstall and install fresh"},
    {"test", "run a module test suite, installing nothing"},
    {"info", "describe a module: the installed dist, else the index's newest"},
    {"deps", "draw a module's dependency tree, or what depends on it"},
    {"doc", "look a builtin, method or operator up in the reference"},
    {"upgrade", "replace this engine with a newer release"},
};

// --watch (node --watch, cargo watch): run the command, then rerun it whenever
// the program file — or a .raku/.rakumod under the -I directories, lib/ or
// RAKULIB — changes. A poll, not kqueue/inotify: portable, and 300 ms is
// below what a hand notices. The program file's CONTENT is hashed (an
// edit that keeps the size within the same second is still a change); the
// library trees go by mtime and size. The watched program disappearing ends
// the loop, which is also how a test stops it.
#if !defined(_WIN32)
#include <sys/wait.h>
#endif
static int runChild(const std::string& exe, const std::vector<std::string>& args) {
    std::vector<char*> av;
    av.push_back(const_cast<char*>(exe.c_str()));
    for (auto& a : args) av.push_back(const_cast<char*>(a.c_str()));
    av.push_back(nullptr);
#if defined(_WIN32)
    return (int)_spawnv(_P_WAIT, exe.c_str(), av.data());
#else
    std::cout.flush(); std::cerr.flush();
    pid_t pid = forkForExec();   // not our SIG_IGN for SIGPIPE (ChildSignals.h)
    if (pid < 0) return -1;
    if (pid == 0) { execv(exe.c_str(), av.data()); _exit(127); }
    int st = 0;
    while (waitpid(pid, &st, 0) < 0) { if (errno != EINTR) return -1; }
    return WIFEXITED(st) ? WEXITSTATUS(st) : WIFSIGNALED(st) ? 128 + WTERMSIG(st) : -1;
#endif
}
static int watchLoop(const std::string& exe, const std::vector<std::string>& childArgs,
                     const std::string& progFile, const std::vector<std::string>& libPaths) {
    namespace fs = std::filesystem;
    std::vector<std::string> dirs = libPaths;
    dirs.push_back("lib");
    if (const char* rl = std::getenv("RAKULIB"))
        for (auto& d : splitSearchPath(rl)) dirs.push_back(d);
    // one signature per pass: the program's content, every library file's stamp
    auto signature = [&](std::string* changed) {
        std::string sig;
        {
            std::ifstream in(progFile, std::ios::binary);
            if (!in) return std::string();        // gone
            std::ostringstream ss; ss << in.rdbuf();
            sig += std::to_string(std::hash<std::string>{}(ss.str())) + "\n";
        }
        size_t seen = 0;
        for (auto& d : dirs) {
            std::error_code ec;
            if (!fs::is_directory(d, ec)) continue;
            for (auto it = fs::recursive_directory_iterator(d, fs::directory_options::skip_permission_denied, ec);
                 !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
                if (++seen > 20000) break;
                const auto& p = it->path();
                std::string ext = p.extension().string();
                if (ext != ".raku" && ext != ".rakumod" && ext != ".pm6" && ext != ".p6") continue;
                std::error_code e2;
                auto t = fs::last_write_time(p, e2).time_since_epoch().count();
                auto sz = fs::file_size(p, e2);
                std::string line = p.string() + " " + std::to_string((long long)t) + " " + std::to_string((unsigned long long)sz) + "\n";
                if (changed && !changed->empty()) { /* already know */ }
                sig += line;
            }
        }
        return sig;
    };
    std::string last = signature(nullptr);
    if (last.empty()) { std::cerr << "--watch: cannot read " << progFile << "\n"; return 4; }
    for (;;) {
#if !defined(_WIN32)
        setenv("RAKUPP_WATCH_CHILD", "1", 1); // see the option parser: the child must not watch
#else
        _putenv_s("RAKUPP_WATCH_CHILD", "1");
#endif
        int rc = runChild(exe, childArgs);
        std::cerr << "[watch] exit " << rc << " — watching " << progFile
                  << (dirs.size() > 1 || fs::is_directory("lib") ? " and the module directories" : "")
                  << " (^C stops)\n";
        for (;;) {
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            std::string now = signature(nullptr);
            if (now.empty()) { std::cerr << "[watch] " << progFile << " is gone; stopping\n"; return rc; }
            if (now != last) {
                // name what changed: the first differing line is a library
                // file's stamp, or the program's hash
                std::string what = progFile;
                std::istringstream a(last), b(now); std::string la, lb;
                while (std::getline(a, la) && std::getline(b, lb)) {
                    if (la != lb) { size_t sp = lb.rfind(' '); size_t sp2 = lb.rfind(' ', sp ? sp - 1 : 0);
                                    what = sp2 != std::string::npos && lb.find('/') != std::string::npos ? lb.substr(0, sp2) : progFile; break; }
                }
                std::cerr << "[watch] " << what << " changed; rerunning\n";
                last = now;
                break;
            }
        }
    }
}
static int printCompletions(const std::string& shell) {
    std::ostream& o = std::cout;
    // every description lands inside a single-quoted shell string
    for (auto& f : kFlagDocs) if (std::string(f.help).find('\'') != std::string::npos) { std::cerr << "completions: apostrophe in help for " << f.flag << "\n"; return 4; }
    if (shell == "bash") {
        o << "# rakupp bash completion — generated by `rakupp --completions=bash`\n"
             "# Load with:  eval \"$(rakupp --completions=bash)\"\n"
             "_rakupp() {\n"
             "    local cur=${COMP_WORDS[COMP_CWORD]}\n"
             "    local flags=\"";
        for (auto& f : kFlagDocs) o << f.flag << " ";
        o << "\"\n"
             "    if [[ $COMP_CWORD -eq 1 && $cur != -* ]]; then\n"
             "        COMPREPLY=( $(compgen -W \"";
        for (auto& s : kSubcommandDocs) o << s[0] << " ";
        o << "\" -- \"$cur\") $(compgen -f -- \"$cur\") )\n"
             "    elif [[ $cur == -* ]]; then\n"
             "        COMPREPLY=( $(compgen -W \"$flags\" -- \"$cur\") )\n"
             "    else\n"
             "        COMPREPLY=( $(compgen -f -- \"$cur\") )\n"
             "    fi\n"
             "}\n"
             "complete -o filenames -F _rakupp rakupp\n";
        return 0;
    }
    // help text goes inside '…': an apostrophe in it (`the index's newest`)
    // closed the string, and zsh -n / fish refused the whole script
    auto sq = [](std::string t) {
        for (size_t i = 0; (i = t.find('\'', i)) != std::string::npos; i += 4) t.replace(i, 1, "'\\''");
        return t;
    };
    if (shell == "zsh") {
        o << "#compdef rakupp\n"
             "# rakupp zsh completion — generated by `rakupp --completions=zsh`\n"
             "# Save as _rakupp in a directory on $fpath, or:  eval \"$(rakupp --completions=zsh)\"\n"
             "_rakupp() {\n"
             "  local -a specs\n"
             "  specs=(\n";
        for (auto& f : kFlagDocs) {
            std::string spec = std::string(f.flag == std::string("-I") || f.flag == std::string("-M") ? "*" : "") + f.flag;
            if (f.arg == 1) spec += "=";
            spec += "[" + sq(f.help) + "]";
            if (f.arg != 0) {
                spec += ":value:";
                if (f.values && std::string(f.values) == "FILE") spec += "_files";
                else if (f.values && std::string(f.values) == "DIR") spec += "_files -/";
                else if (f.values) spec += std::string("(") + f.values + ")";
            }
            o << "    '" << spec << "'\n";
        }
        o << "  )\n"
             "  _arguments -s -S $specs '1:program or command:->first' '*:argument:_files'\n"
             "  case $state in\n"
             "    first) _alternative 'commands:command:((";
        for (auto& s : kSubcommandDocs) o << s[0] << "\\:\"" << sq(s[1]) << "\" ";
        o << "))' 'files:program:_files' ;;\n"
             "  esac\n"
             "}\n"
             "compdef _rakupp rakupp\n";
        return 0;
    }
    if (shell == "fish") {
        o << "# rakupp fish completion — generated by `rakupp --completions=fish`\n"
             "# Save as ~/.config/fish/completions/rakupp.fish\n";
        for (auto& s : kSubcommandDocs)
            o << "complete -c rakupp -n '__fish_use_subcommand' -a " << s[0] << " -d '" << sq(s[1]) << "'\n";
        for (auto& f : kFlagDocs) {
            std::string fl = f.flag;
            o << "complete -c rakupp ";
            if (fl.rfind("--", 0) == 0) o << "-l " << fl.substr(2);
            else if (fl.size() == 2) o << "-s " << fl.substr(1);
            else o << "-o " << fl.substr(1);   // -0777: an old-style single-dash word
            if (f.arg == 2) o << " -r";
            if (f.arg == 1 && f.values && std::string(f.values) != "FILE" && std::string(f.values) != "DIR")
                o << " -x -a '" << f.values << "'";
            else if (f.arg != 0 && f.values && std::string(f.values) == "DIR") o << " -x -a '(__fish_complete_directories)'";
            o << " -d '" << sq(f.help) << "'\n";
        }
        return 0;
    }
    std::cerr << "--completions wants bash, zsh or fish\n";
    return 4;
}

// RAKUPP_OPT (PERL5OPT, NODE_OPTIONS, GOFLAGS): options from the environment,
// prepended to every command line. Whitespace-separated; a single- or
// double-quoted token keeps its spaces. Options ONLY: a token that would start
// the program (-e, -, --, a file) is refused, so the variable can shape a run
// but never replace what runs.
static std::vector<std::string> splitEnvOpts(const std::string& s) {
    std::vector<std::string> out; std::string cur; char q = 0; bool have = false;
    for (char c : s) {
        if (q) { if (c == q) q = 0; else cur += c; }
        else if (c == '\'' || c == '"') { q = c; have = true; }
        else if (c == ' ' || c == '\t' || c == '\n') { if (have) { out.push_back(cur); cur.clear(); have = false; } }
        else { cur += c; have = true; }
    }
    if (have) out.push_back(cur);
    return out;
}
static std::string envOptRefused(const std::vector<std::string>& toks) {
    auto takesArg = [](const std::string& p) {
        return p == "-I" || p == "-M" || p == "-m" || p == "-F" || p == "-o"
            || p == "--timeout" || p == "--env-file";
    };
    for (size_t k = 0; k < toks.size(); k++) {
        const std::string& t = toks[k];
        bool program = t == "-" || t == "--" || t.rfind("-e", 0) == 0
            || (t.size() > 1 && t[0] == '-' && t[1] != '-' && t.find('e') != std::string::npos
                && t.find_first_not_of("nplaxie01234567", 1) == std::string::npos) // a -ne cluster
            || (t[0] != '-' && !(k > 0 && takesArg(toks[k - 1])));
        if (program) return t;
    }
    return "";
}

// What a sandboxed program may still READ under the OS layer (SandboxOs.h):
// the program file — a backtrace quotes its lines — and every directory the
// module loader searches: the host's -I, RAKULIB and ROAST, the binary's own
// rakulib/ (as the Interpreter constructor finds it), and the ~/.raku store.
static std::vector<std::string> sandboxReadable(const std::string& fileName, bool haveSrc,
                                                const std::vector<std::string>& dashI,
                                                const std::string& exePath) {
    std::vector<std::string> r;
    if (haveSrc && fileName != "-e" && fileName != "-") r.push_back(fileName);
    auto addSpec = [&](const std::string& spec) {         // `inst#/dir`, `file#/dir` are /dir
        r.push_back(spec.rfind("inst#", 0) == 0 || spec.rfind("file#", 0) == 0 ? spec.substr(5) : spec);
    };
    for (auto& d : dashI) addSpec(d);
    if (const char* rl = std::getenv("RAKULIB"))
        for (auto& d : rakupp::splitSearchPath(rl)) addSpec(d);
    if (const char* ro = std::getenv("ROAST")) r.push_back(std::string(ro) + "/packages/Test-Helpers/lib");
    auto slash = exePath.rfind('/');
    if (slash != std::string::npos)
        for (const char* rel : {"/../rakulib", "/../libexec/rakupp/rakulib"})
            r.push_back(exePath.substr(0, slash) + rel);
    std::string home = platHomeDir();
    if (!home.empty()) r.push_back(home + "/.raku");
    return r;
}

// --sandbox, once the options are read: refuse the options that write or run
// a compiler, then turn the checks on. False means exit 4, the reason said.
static bool sandboxStart(bool optI, bool sawJitFlag, const std::string& profileDest, bool languageOnly,
                         const std::string& fileName, bool haveSrc,
                         const std::vector<std::string>& libPaths, const std::string& exePath) {
    if (optI) {
        std::cerr << "-i writes the argument files, which --sandbox does not allow\n";
        return false;
    }
    if (sawJitFlag) {
        std::cerr << "--jit writes a cache and runs the C++ compiler, which --sandbox does not allow\n";
        return false;
    }
    if (!profileDest.empty() && profileDest != "-") {
        std::cerr << "--profile=FILE writes a file, which --sandbox does not allow; --profile prints to stderr\n";
        return false;
    }
    rakupp::sandboxEnable();
    // The OS layer goes on HERE, on the main thread, before any thread
    // exists and before a byte of the program is parsed — and if it cannot,
    // nothing runs (SANDBOX-PLAN.md: --sandbox fails closed).
    if (!languageOnly) {
        std::string why = rakupp::sandboxOsEnter(sandboxReadable(fileName, haveSrc, libPaths, exePath));
        if (!why.empty()) {
            std::cerr << "rakupp: --sandbox: " << why << ".\n"
                      << "  --sandbox=language runs with the interpreter's own checks only.\n";
            return false;
        }
        // t/sandbox/run.raku's look at the OS layer alone: the checks off,
        // so what is refused now, the kernel refused. Honoured only here,
        // with the OS layer already in force.
        if (const char* st = std::getenv("RAKUPP_SANDBOX_SELFTEST"); st && std::string(st) == "os-only")
            rakupp::sandboxChecksOffForSelftest();
    }
    return true;
}

// The program argument's text: a file's, or — `rakupp https://…/x.raku` — what
// curl fetched from the URL (InterpreterModules.cpp). -1 when `src` holds it;
// otherwise the exit status, the reason already on stderr. A file that cannot
// be read is Rakudo's exit 1 when running, and a usage error (4) in the tool
// modes; a URL that cannot be fetched follows it.
static int readProgramArg(const std::string& a, bool run, std::string& src) {
    if (programUrl(a)) {
        std::string why;
        if (fetchProgramUrl(a, src, why)) return -1;
        std::cerr << why << "\n";
        return run ? 1 : 4;
    }
    if (run) {
        struct stat st;
        if (stat(a.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) {
            std::cerr << "Can not run directory " << a << "\n"; return 1;
        }
    }
    std::ifstream in(a);
    if (!in) {
        if (run) { std::cerr << "Could not open " << a << "\n"; return 1; }
        std::cerr << "Cannot open file: " << a << "\n"; return 4;
    }
    std::ostringstream ss; ss << in.rdbuf(); src = ss.str();
    return -1;
}

// `rakupp doc prog.raku` names a PROGRAM, not a symbol: it is
// `rakupp --doc-links prog.raku`, the doc links of everything in it. No symbol
// ends in a Raku file extension, and the file has to exist.
static bool docArgsNameProgram(int argc, char** argv, int from) {
    static const char* const kExts[] = {".raku", ".rakumod", ".rakutest", ".rakudoc", ".p6", ".pl6", ".pm6", ".t"};
    for (int i = from; i < argc; i++) {
        std::string a = argv[i];
        for (const char* e : kExts) {
            size_t n = std::strlen(e);
            if (a.size() > n && a.compare(a.size() - n, n, e) == 0 && std::ifstream(a).good()) return true;
        }
    }
    return false;
}

// A parse error under `-c` or `--lint`, as a run reports it: the line read
// from the source in hand (`-e` code has no file to read it from) and the `^`.
static void reportParseErrorIn(const ParseError& e, const std::string& src, const std::string& fileName) {
    std::string sl;
    if (e.file.empty() && e.line > 0) {
        size_t b = 0;
        for (int l = 1; l < e.line && b != std::string::npos; l++) {
            b = src.find('\n', b);
            if (b != std::string::npos) b++;
        }
        if (b != std::string::npos && b <= src.size()) sl = src.substr(b, src.find('\n', b) - b);
    }
    printParseError(e, sl, e.file.empty() ? fileName : e.file);
}

// The `--key=on|off` flags that save a switch in the config file.
static bool isSettingFlag(const std::string& a) {
    for (const char* k : {"--precomp-modules=", "--precomp-files=", "--rat-roundtrip="})
        if (a.rfind(k, 0) == 0) return true;
    return false;
}

// `rakupp --help`. A function of its own, so that a line of help added here is
// not a line added to main().
static void printHelp() {
    std::cout <<
"Raku++ — a Raku interpreter and compiler in C++\n"
"\n"
"Usage:\n"
"  rakupp FILE [ARGS...]        Run a Raku program from a file\n"
"  rakupp URL [ARGS...]         …or from an https:// link, fetched with curl (a\n"
"                               GitHub file page works as it is)\n"
"  rakupp -e 'CODE' [ARGS...]   Run a one-liner\n"
"  rakupp                       Start an interactive session (REPL)\n"
"  rakupp < FILE, ... | rakupp  Read a whole program from standard input\n"
"  rakupp - [ARGS...]           Same, explicitly — the spelling that lets a\n"
"                               stdin program take arguments (they land in @*ARGS)\n"
"\n"
"Options:\n"
"  -I <path>                    Add a directory to the module search path\n"
"                               (repeatable; -I<path> also works)\n"
"  -M <module>                  Load the module before running the program\n"
"                               (repeatable; -m and -M<module> also work)\n"
"  -n / -p                      Run the program once per input line ($_), from\n"
"                               files in the arguments or stdin; -p also prints\n"
"                               $_ after each line. Cluster like perl: -ne, -pe\n"
"  -a                           Autosplit each record into @F (implies -n);\n"
"                               -F<sep> sets the separator — a literal string\n"
"                               (\\t-style escapes) or a Raku regex as -F/…/\n"
"  -0777 / -0                   One record per FILE (slurp) / NUL-separated\n"
"                               records; -l is accepted (lines already chomp)\n"
"  -i[.ext]                     With -n/-p: edit the argument files in place\n"
"                               (extension glued, as in perl: -pi.bak keeps a\n"
"                               backup; the current file is $*ARGV)\n"
"  --rat=num|fat|check|compare  Rats as Nums, or exact as FatRats; check says where they come from\n"
"  --profile[=FILE]             Routine-level wall-time profile after the run\n"
"                               (stderr by default; a .json FILE gets JSON).\n"
"                               Builtins are attributed to their caller\n"
"  --jit[=SPEC]                 WORK IN PROGRESS, and so is --cnp below: the two are\n"
"                               one feature with two backends, and --cnp is expected\n"
"                               to become the default while --jit is removed. Treat\n"
"                               both spellings as provisional.\n"
"                               Compile hot loops to native code WHILE the program\n"
"                               runs, and enter them mid-loop. Off by default; needs\n"
"                               a C++ compiler, as --exe does. SPEC is a comma list:\n"
"                               off, sync, verbose, stats, nocache, pch,\n"
"                               threshold=N. Kernels cache under\n"
"                               ~/.cache/rakupp/jit (~50 KB each), so it is the\n"
"                               SECOND run of a program that starts fast\n"
"  --jit-info / --jit-clean     What is in the JIT kernel cache / empty it\n"
"  --cnp[=SPEC]                 WORK IN PROGRESS; see --jit above for what that means\n"
"                               for both of them.\n"
"                               The same tier-up, by copy-and-patch: hot loops are\n"
"                               stitched from machine-code snippets compiled into\n"
"                               rakupp itself, so NO C++ compiler is needed and\n"
"                               nothing is written to disk. A kernel costs\n"
"                               microseconds, so the FIRST run of a program is the\n"
"                               one that gets faster. Narrower than --jit: a loop it\n"
"                               cannot lower stays interpreted. SPEC is a comma\n"
"                               list: off, verbose, stats, threshold=N\n"
"  -q, --quiet                  Drop the lines a mode prints about itself: `Syntax\n"
"                               OK`, the lint summary, `Compiled …`, the installer's\n"
"                               progress and `already installed:`, the REPL banner.\n"
"                               A mode's output, warnings and errors stay. Taken by\n"
"                               every mode, before or after its command\n"
"  -x                           Skip everything before the #! line that names raku\n"
"                               (a program embedded in a mail or a document)\n"
"  --seed[=N]                   Pin rand, pick and roll for the run; a bare\n"
"                               --seed picks one and prints it, to rerun with\n"
"  --stack-size=N[K|M|G]        The program thread's stack (default 1G; a bare\n"
"                               number is MiB) — the recursion ceiling\n"
"  --env-file=FILE              Load KEY=VALUE lines into the environment first\n"
"                               (repeatable; a variable already set is kept)\n"
"  --color=auto|always|never    ANSI colour on stderr and in the REPL (auto: a\n"
"                               terminal, unless NO_COLOR is set)\n"
"  --stagestats                 Phase timings (precomp, lex, parse, check, run) and\n"
"                               every module load, on stderr when the run ends\n"
"  --trace                      Print each statement to stderr as it runs\n"
"                               (file:line and the source line)\n"
"  --detect-races               Report data races between threads on stderr when\n"
"                               the program ends; a run that raced exits 66\n"
"  --auto                       Install the modules the program uses that are\n"
"                               missing (from the ecosystem, into ~/.raku, without\n"
"                               their test suites), then run it. With --exe,\n"
"                               --bundle or --aot: install, then embed them.\n"
"                               Without it, a missing module is an error that\n"
"                               lists every one missing and how to install them\n"
"  --repl-after                 Run the program, then open a session on its state:\n"
"                               its variables, subs and classes are live (python -i)\n"
"  --completions=bash|zsh|fish  Print a completion script for the shell\n"
"  --watch                      Rerun the command whenever the program file, or a\n"
"                               module under -I, lib/ or RAKULIB, changes; with -c\n"
"                               or --lint, a live check loop\n"
"\n"
"Compile to a standalone binary (each takes FILE or -e CODE, plus -o OUT):\n"
"  rakupp --bundle SRC -o OUT   Embed source + interpreter (whole language)\n"
"  rakupp --aot    SRC -o OUT   Parse ahead of time, embed the AST\n"
"  rakupp --exe    SRC -o OUT   Native-compile to C++ (fastest; falls back to\n"
"                               bundling for constructs it can't compile yet).\n"
"                               -O optimizes for speed (the codegen passes); a level\n"
"                               (-O3/-Os/-Ofast/…) is forwarded to the C++ compiler.\n"
"                               Size: the linked runtime dominates the binary, so\n"
"                               -Os buys nothing — `strip OUT` (~15%) is the size tool\n"
"  --slim[=SPEC]                Cut unused runtime subsystems out of the compiled\n"
"                               binary (--slim=help explains the levels and cuts)\n"
"  --standalone                 A module the compile mode cannot embed becomes a\n"
"                               build ERROR instead of a run-time disk fallback\n"
"  --static                     Link the C++ runtime into the binary, so it needs\n"
"                               only the C library: libstdc++/libgcc on Linux, the\n"
"                               MinGW runtime on Windows (MSVC and macOS already do)\n"
"\n"
"Modules (the ecosystem installer; each command alone shows its full usage):\n"
"  rakupp install MODULE ...    Fetch, test and install into the CURI store\n"
"                               (~/.raku, shared with zef; --to=PATH for another).\n"
"                               Resolves from the zef index, then the REA archive\n"
"  rakupp uninstall MODULE ...  Remove distributions this installer put there\n"
"  rakupp reinstall MODULE ...  Uninstall and install fresh, as one command\n"
"  rakupp test MODULE ...       Build + run the dists' own suites against the\n"
"                               store; installs their deps, never the dists\n"
"  rakupp info MODULE ...       A dist's META6, deps, files, dependents (index if absent)\n"
"  rakupp deps MODULE ...       The dependency tree: what answers each dependency,\n"
"                               installed or not (--runtime: no build/test deps;\n"
"                               --reverse: what depends on it; --dot: Graphviz)\n"
"  rakupp install --list        What is installed; --check: store integrity\n"
"                               report; --refresh: refetch the cached index(es)\n"
"  rakupp install -q MODULE     Only warnings and failures; nothing on success\n"
"                               (-q goes with every command here, in any position)\n"
"  rakupp doc SYMBOL ...        Look a builtin, method, operator or syntax form up\n"
"                               in the language reference, offline (--all, --code)\n"
"\n"
"The engine itself:\n"
"  rakupp upgrade               Replace this binary with the latest release, in\n"
"                               place: same prefix, same PATH entry, same `raku`\n"
"                               name. --check reports without installing;\n"
"                               --version=vX.Y.Z takes a particular release.\n"
"                               Only for an install the rakupp installer made —\n"
"                               a Homebrew, Nix, Guix or distribution copy is\n"
"                               named and left to its own package manager\n"
"\n"
"Serve:\n"
"  rakupp --mcp                 Serve the interpreter over the Model Context\n"
"                               Protocol (JSON-RPC on stdio), so MCP clients —\n"
"                               Claude Code and friends — get two tools: raku (a\n"
"                               persistent session) and raku-parse (grammars).\n"
"                               --timeout=SECS answers a stuck call and exits, and\n"
"                               the client restarts fresh (default 120; 0 = never);\n"
"                               -M preloads modules into the session\n"
"  rakupp --jupyter FILE        Run as a Jupyter kernel against the connection\n"
"                               file the frontend passes; -M preloads modules\n"
"  rakupp --jupyter-install     Register this binary as the \"raku\" kernel, so\n"
"                               jupyter lab / jupyter console can launch it\n"
"                               (--name=NAME, --prefix=DIR for another location)\n"
"\n"
"Inspection:\n"
"  rakupp --lint SRC [-q]       Static-analyze without running: warn about unused\n"
"                               variables, unreachable code, redeclarations, etc.\n"
"                               (exit 1 if any warning; -q suppresses the summary)\n"
"  rakupp --lint --json SRC     The findings as a JSON array (file, line, severity,\n"
"                               rule, message); -c --json the same, [] when clean\n"
"  rakupp --ast SRC             Print the parsed AST as an indented tree\n"
"  rakupp --ast-roundtrip SRC   Check the AST survives the precomp cache format\n"
"  rakupp --precomp-info        Where the parsed-module cache is, and how big\n"
"  rakupp --precomp-clean       Empty it (entries are derived data — always safe)\n"
"  rakupp --precomp-modules=on|off   Cache the parse of `use`d modules (default off)\n"
"  rakupp --precomp-files=on|off     Cache the main program's own parse (default off)\n"
"  rakupp --rat-roundtrip=on|off     Num.Rat: the fraction that round-trips, not Rakudo's 1e-6 (default off)\n"
"  rakupp --cpp SRC [-O]        Print the C++ that --exe would transpile to\n"
"                               (--target=cpp; -o OUT.cpp writes it; add -O to\n"
"                               print the optimized codegen instead)\n"
"  rakupp --target=js SRC       Transpile to JavaScript (--js; to stdout; -o OUT.js writes\n"
"                               the program and its runtime rakupp-rt.js beside it;\n"
"                               --standalone inlines the runtime; --module exports the\n"
"                               subs, classes and MAIN instead of running). --verify runs the\n"
"                               program under the interpreter and under node and\n"
"                               emits only if they agree; --fallback=wasm accepts a\n"
"                               program outside the JS core by wrapping the WASM engine;\n"
"                               --runtime writes just the runtime module\n"
"  rakupp --target=arduino SRC  Transpile to an Arduino sketch (to stdout; -o OUT.ino writes\n"
"                               it); --target=microbit, to C++ for a BBC micro:bit's CODAL.\n"
"                               BEGIN and constants run while building; --sim builds it for\n"
"                               this computer, on the board `rakupp SRC` simulates for it\n"
"  rakupp --highlight [SRC]     Syntax-highlight Raku (--html [default] / --ansi;\n"
"                               reads stdin if no SRC), e.g. as a pygmentize drop-in.\n"
"                               Flags compose in any order; bare `rakupp --ansi SRC`\n"
"                               is a shorthand for `--highlight --ansi SRC`\n"
"  rakupp --doc-links [SRC]     Every construct linked to its page on docs.raku.org: a list,\n"
"                               the program annotated (--html; --ansi, links clickable) or\n"
"                               --json. Runs nothing, offline; `rakupp doc SRC` is the list\n"
"  rakupp -c SRC                Compile-check only: parse, check every variable is\n"
"                               declared, report, don't run\n"
"  rakupp --doc SRC             Run, then render the program's Pod to stdout\n"
"  rakupp --exe-info BINARY     A compiled binary's embedded build manifest\n"
"                               (version, compile mode, --slim cuts)\n"
"  rakupp --target=parse|ast    Rakudo-compatible aliases of -c / --ast\n"
"  rakupp --target=raku SRC     Emit Raku: the formatter, spelled as a target (--fmt)\n"
"  rakupp --target=rakuast SRC  The RakuAST view (--rakuast; =tree/attrs/compunit tune it)\n"
"  rakupp --lsp                 Run the Language Server (JSON-RPC on stdin/stdout)\n"
"                               for editor integration: live parse/lint diagnostics\n"
"  rakupp --help, -h            Show this help\n"
"  rakupp --version, -v         The version, the build it came from and the\n"
"                               platform it targets, on one line\n"
"  rakupp -V, --info            The full report: the above plus the Raku version\n"
"                               implemented, the compiler, the FFI backend, and\n"
"                               which binary answered (--version-full too)\n"
"  rakupp --ffi-info            Show which FFI backend NativeCall will use\n"
"\n"
"Environment:\n"
"  RAKULIB=dir1,dir2            Extra module search dirs (like -I); ',' or ':'\n"
"  RAKUPP_DEPS=0                Make --auto do nothing (for a harness whose\n"
"                               children inherit it through RAKUPP_OPT)\n"
"  RAKUPP_GIL=1                 Coordinate threads under a global lock (the\n"
"                               pre-v3 default; start/worker threads run on\n"
"                               all cores otherwise)\n"
"  RAKUPP_DUMPTOKENS=1          Dump the lexer token stream before running\n"
"  RAKUPP_HISTORY=file          REPL history file (default ~/.rakupp_history);\n"
"                               set it empty to keep no history at all\n"
"  RAKUPP_REPL=1                Force a REPL session even when stdin is redirected\n"
"  RAKUPP_HOME=dir              Where --exe finds its runtime (dir/lib + dir/include/rakupp);\n"
"                               only needed if rakupp is moved away from its build/install tree\n"
"  RAKUPP_FFI=0 | /path/to/lib  Disable NativeCall's libffi backend, or point at a\n"
"                               specific libffi (default: found at runtime, see --ffi-info)\n"
"  RAKUPP_FFI_TRACE=1           Log every NativeCall crossing to stderr as it happens\n"
"  RAKUPP_OPT='-I lib -M Foo'   Options prepended to every command line (options\n"
"                               only, never a program — PERL5OPT's rule)\n"
"  NO_COLOR=1, RAKUPP_COLOR=0|1 Colour off by convention; forced off or on\n"
"  RAKUPP_UNICODE=0|1           Force the non-ASCII glyphs in rakupp's own output\n"
"                               off or on (-V's Camelia). Default: on at a\n"
"                               terminal in a UTF-8 locale (on Windows, in\n"
"                               Windows Terminal or VS Code), off into a pipe\n"
"  RAKUPP_BACKTRACE=0|short|full  How much of an uncaught error's backtrace prints\n"
"  RAKUPP_GRAMMAR_FAST=0|check  Parse grammars with the interpreter's matcher\n"
"                               alone, not the compiled one; check runs both on\n"
"                               every parse and reports where they differ\n"
"  RAKUPP_NO_KERNELS=1          Run subs and loops over plain Ints, Nums and Strs\n"
"                               the ordinary way, not as kernels on machine values;\n"
"                               at --exe compile time, no integer sub twins, and\n"
"                               the native loop lanes only under -O.\n"
"                               RAKUPP_KERNEL_TRACE=1 names each sub and loop as\n"
"                               its kernel is decided\n"
"  RAKUPP_NO_AOT=1              --exe: keep the embedded modules' routines\n"
"                               interpreted (when compiling, or in the binary);\n"
"                               RAKUPP_AOT_VERBOSE=1 at compile time says why a\n"
"                               routine stays interpreted\n"
"  RAKUPP_AOT_REPORT=FILE       --exe: write which module routines got native\n"
"                               bodies, why the others did not, and which\n"
"                               statements they hand to the interpreter\n"
"  RAKUPP_AOT_RUNLOG=FILE       in a compiled binary: at exit, write how often each\n"
"                               native module body was entered or declined\n"
"\n"
"Run the spec-test harness (self-hosted, in Raku):\n"
"  ROAST=/path/to/roast rakupp tools/run-roast.raku [PATH-SUBSTRING]\n"
"\n"
"Docs, a tour of the language, and a browser playground: https://raku.online\n";
}

int main(int argc, char** argv) {
    rakupp::setupConsole();  // Windows: UTF-8 output and live escape sequences (no-op elsewhere)
    rakupp::registerShadowModules();  // NativeHelpers::Blob & co. answer from the binary, not a rakulib/ beside it
    std::string exePath = selfExePath(argv[0]); // resolve the real binary (argv[0] may be a bare PATH name)
    if (std::getenv("RAKUPP_RACE_FLAG")) { dropEnv("RAKUPP_RACE"); dropEnv("RAKUPP_RACE_FLAG"); }   // (--detect-races, below)
    char** const osArgv = argv; [[maybe_unused]] const int osArgc = argc;   // as the OS gave it, null-terminated: what --detect-races re-runs
#ifndef _WIN32
    { char rp[4096]; if (realpath(exePath.c_str(), rp)) exePath = rp; }
#endif // Windows: GetModuleFileNameW is already absolute; _fullpath would ANSI-mangle the UTF-8

    // `rakupp install ...` — the module installer (MODULES-PLAN Part A): a
    // Raku program carried INSIDE the binary, as the raw string literals of
    // a byte array cmake/EmbedTools.cmake compiles from tools/install.raku.
    // Dispatch = rewrite the command line to run that program; everything
    // after `install` is its arguments.
    //
    // It used to be looked up beside the executable — an installed layout's
    // libexec/, or a checkout's tools/ — and a binary on its own had no
    // installer at all: a `COPY rakupp` into a container, a bare rakupp.exe
    // lifted out of the release ZIP, a package that shipped bin/ without
    // libexec/. Nothing is looked up now, so there is no path to get wrong
    // and no sidecar to keep in step with the engine. tools/install.raku is
    // still an ordinary file you can edit, lint and run directly — it is
    // compiled in at build time rather than shipped, so nothing generated is
    // checked in and there is never a second copy to keep in step.
    static std::vector<std::string> installArgs;
    static std::vector<char*> installArgv;
    // -q / --quiet may come before the command word (`rakupp -q install Foo`)
    // or anywhere after it (`rakupp install Foo -q`); either way it reaches
    // the installer as one leading --quiet and never as a module name. MAIN
    // would file a `-q` that follows a positional under the slurpy — Rakudo
    // does the same — so the lifting happens here, where the rest of the
    // option surface is position-independent too.
    auto isQuietTok = [](const char* a) {
        return std::strcmp(a, "-q") == 0 || std::strcmp(a, "--quiet") == 0;
    };
    int cmdAt = 1;
    while (cmdAt < argc && isQuietTok(argv[cmdAt])) cmdAt++;
    std::string cmdWord = cmdAt < argc ? argv[cmdAt] : "";
    bool isUninstall = cmdWord == "uninstall";
    bool isReinstall = cmdWord == "reinstall";
    bool isTestCmd   = cmdWord == "test";
    bool isDocCmd    = cmdWord == "doc";   // `rakupp doc SYMBOL` — the same dispatch, another script
    // `rakupp upgrade` — the ENGINE updater, and nothing to do with the module
    // installer above: it replaces the prefix tools/install.sh (or
    // tools/install-windows.ps1) put there, and refuses any prefix a package
    // manager owns. Carried inside the binary for the same reason they are —
    // so it works from a lone rakupp.exe with no script anywhere on disk.
    bool isUpgrade   = cmdWord == "upgrade";
    if (isDocCmd && docArgsNameProgram(argc, argv, cmdAt + 1)) {   // `rakupp doc prog.raku`
        static char docLinks[] = "--doc-links";
        argv[cmdAt] = docLinks; isDocCmd = false; cmdWord.clear();
    }
    if (cmdWord == "install" || isUninstall || isReinstall || isTestCmd || cmdWord == "info" || cmdWord == "deps" || isDocCmd || isUpgrade) {
        // The tool's name stands in for a path: it is what $*PROGRAM and any
        // backtrace report, and the argument scan below recognises it and
        // takes the source from the blob instead of opening a file.
        const char* tool = isDocCmd ? "doc.raku" : isUpgrade ? "upgrade.raku" : "install.raku";
        g_embeddedTool = tool;
        g_embeddedSrc  = isDocCmd  ? rakupp::docToolSource()
                       : isUpgrade ? rakupp::upgradeToolSource()
                                   : rakupp::installerSource();
        installArgs.push_back(argv[0]);
        installArgs.push_back(tool);
        if (const char* m = isUninstall ? "--uninstall" : isReinstall ? "--reinstall" : isTestCmd ? "--test-only"
                          : cmdWord == "info" ? "--info" : cmdWord == "deps" ? "--deps" : nullptr) installArgs.push_back(m);
        bool quietCmd = cmdAt > 1;
        std::vector<std::string> rest;
        for (int i = cmdAt + 1; i < argc; i++) {
            if (isQuietTok(argv[i])) { quietCmd = true; continue; }
            rest.push_back(argv[i]);
        }
        // --quiet goes BEFORE the module names: a named argument that follows a
        // positional is filed under MAIN's slurpy (measured: `Foo -q Bar` puts
        // -q in @modules, under this engine and under Rakudo alike)
        if (quietCmd && !isDocCmd) installArgs.push_back("--quiet");
        for (auto& r : rest) installArgs.push_back(r);
        for (auto& s : installArgs) installArgv.push_back(const_cast<char*>(s.c_str()));
        argv = installArgv.data();
        argc = (int)installArgv.size();
    }
    // DEPS-PLAN: an interpreter run may ask the installer for a module no
    // search found — with --auto (below) — and otherwise says how to install
    // what is missing. Not the installer and its kin themselves.
    if (g_embeddedTool.empty()) {
        g_depsHints = true;
        g_depsExe = exePath;
        std::string inv = argv[0];
        if (size_t sl = inv.find_last_of("/\\"); sl != std::string::npos) inv = inv.substr(sl + 1);
        if (inv.size() > 4 && inv.compare(inv.size() - 4, 4, ".exe") == 0) inv.resize(inv.size() - 4);
        if (!inv.empty()) g_depsCmd = inv;
    }

    // A single-dash spelling of a known long option (`-exe`, `-cpp`, `-lint`, …)
    // is a common typo for the `--` form. These names are unambiguous — none is
    // a valid short-option cluster (`-exe` is NOT `-e xe`) — so accept them with
    // a gentle note. Real short options (-e, -c, -I, -o, -n, -p, -h, -V, -q)
    // are left exactly as they are.
    // …at EVERY option position, `=VALUE` included — it used to look at argv[1]
    // alone and compare the whole token, so `-I lib -exe f.raku` ran `-e xe` and
    // `-env-file=x.env` ran `-e nv-file=x.env`. The scan stops where the options
    // stop: at the program file, at `--`, and at `-e` (whose code and the program's
    // own arguments follow).
    static std::vector<std::string> s_normArgs; s_normArgs.reserve((size_t)argc);
    {
        static const std::set<std::string> kLongNames = {
            "exe", "cpp", "emit-cpp", "bundle", "aot", "lint", "highlight",
            "ansi", "terminal", "ast", "dump-ast", "doc", "doc-links", "help", "version",
            "mcp", "lsp", "jupyter", "seed", "color", "colour", "env-file",
            "stack-size", "ll-exception", "json", "stagestats", "trace",
            "repl-after", "completions", "watch", "auto",
        };
        static const std::set<std::string> kValueShorts = {"-I", "-M", "-m", "-o"}; // their value is the next token
        for (int ai = 1; ai < argc; ai++) {
            const char* av = argv[ai];
            if (av[0] != '-' || av[1] == '\0') break;            // the program file: options are over
            if (av[1] == '-') { if (av[2] == '\0') break; continue; } // `--` ends the options; a long option is fine as it is
            if (kValueShorts.count(av)) { ai++; continue; }
            std::string tok = av + 1;
            std::string bare = tok.substr(0, tok.find('='));
            if (!kLongNames.count(bare)) { if (av[1] == 'e') break; continue; } // -e CODE: the rest is the program's (`-exe`/`-env-file` are long names first)
            std::cerr << "note: treating '" << av << "' as '--" << tok << "'\n";
            s_normArgs.push_back("--" + tok);
            argv[ai] = &s_normArgs.back()[0];
        }
    }

    // RAKUPP_OPT: the environment's standing options go first, so anything on
    // the real command line can still override them (a later -I outranks an
    // earlier one; a mode flag from the environment plus another here is the
    // usual "cannot combine" error, naming both).
    static std::vector<std::string> envOptStore;
    static std::vector<char*> envArgv;
    if (const char* eo = std::getenv("RAKUPP_OPT"); eo && *eo) {
        std::vector<std::string> toks = splitEnvOpts(eo);
        std::string bad = envOptRefused(toks);
        if (!bad.empty()) {
            std::cerr << "RAKUPP_OPT holds options only, never a program: '" << bad << "'\n";
            return 4;
        }
        envOptStore.push_back(argv[0]);
        for (auto& t : toks) envOptStore.push_back(t);
        for (int i = 1; i < argc; i++) envOptStore.push_back(argv[i]);
        for (auto& s : envOptStore) envArgv.push_back(const_cast<char*>(s.c_str()));
        argv = envArgv.data(); argc = (int)envArgv.size();
    }

    // ---- the option parser (v3 CLI plan, step 1) ---------------------------
    // One two-phase scan replaces the old argv[1]-only mode cascade:
    //   phase 1 (options) — flags in any order until the program token: a
    //     source FILE, `-e CODE`, or `-`. A bare `--` ends the phase early.
    //   phase 2 (program) — in run mode everything after the program token is
    //     the program's @*ARGS, completely untouched. Tool modes (--lint,
    //     --cpp, the compile modes, --highlight) keep scanning their own flags
    //     after the source, which is why `--exe src.raku -o out` works.
    // Mode flags are position-independent; combining two modes is an error.
    // Flags that only exist in one mode (-q, -o, -O, --html) are collected
    // wherever they appear and validated once the mode is known, so
    // `-o out --exe src` is as good as `--exe src -o out`.
    enum class Mode { Run, Help, Version, VersionFull, FfiInfo, Highlight, Ast, RakuAst, AstRoundtrip,
                      PrecompSetting, PrecompInfo, PrecompClean, JitInfo, JitClean, Check, Lint,
                      Cpp, Bundle, Aot, Exe, Mcp, Lsp, Jupyter, JupyterInstall, Js, Arduino, MicroBit, Fmt, DocLinks };
    Mode mode = Mode::Run;
    // --rakuast=tree drops the source column; =attrs adds the scalar
    // attributes; =compunit wraps the tree the way `.AST(:compunit)` does.
    bool rakuAstAttrs = false, rakuAstCompUnit = false, rakuAstSource = true;
    bool fmtCheck = false, fmtDiff = false;   // --fmt --check / --diff
    std::string modeTok;                  // the spelling that selected the mode (for messages)
    std::vector<std::string> libPaths;    // -I, both spellings, any position
    std::vector<std::string> preloadModules; // -M/-m modules, in order
    std::vector<std::string> progArgs;    // run mode: the program's @*ARGS
    std::string src, fileName = "-e", outPath, ccOpt = "-O2";
    std::string hlFmt = "html", precompKey, precompVal;
    bool haveSrc = false, optionsDone = false;
    bool optN = false, optP = false;      // the perl line-loop family
    bool optA = false;                    // -a: autosplit into @F (implies -n)
    bool optL = false;                    // -l: accepted no-op (lines() already
                                          // chomps and -p prints with .say)
    bool optI = false;                    // -i[.ext()]: edit the argument files in place
    std::string backupExt;                // -i.bak — glued only, as in perl
    std::string profileDest;              // --profile[-=FILE]: "-" = stderr table
    std::string fieldSep;                 // -F: separator (implies -a)
    bool haveF = false, fieldSepRegex = false;
    long recMode = -1;                    // -0[octal]: 0 = NUL records, 0777 = slurp
    bool quiet = false;                   // -q / --quiet: any mode (see g_quiet)
    bool optX = false;                    // -x: skip leading text up to the #! line (perl)
    bool sandboxFlag = false;             // --sandbox: run code you did not write (SANDBOX-PLAN.md)
    bool sandboxLanguageOnly = false;     // --sandbox=language: without the OS layer
    bool sawJitFlag = false;              // --jit given (it writes a cache and runs a compiler)
    bool seedSet = false, seedAnnounce = false; // --seed[=N]: pin the RNG (bare: pick and say)
    long long seedVal = 0;
    size_t stackBytes = 0;                // --stack-size=N[K|M|G]: the program thread (0 = 1 GiB)
    bool jsonOut = false;                 // --json: -c/--lint findings as JSON
    bool stageStats = false;              // --stagestats: phase timings on stderr
    bool traceStmts = false;              // --trace: every statement, as it runs
    bool detectRaces = false;             // --detect-races: the race detector (RACE-DETECTOR-PLAN)
    bool replAfter = false;               // --repl-after: run, then a session on the result
    bool watch = false;                   // --watch: rerun on change (run, -c, --lint)
    bool optimize = false;                // -O (compile modes and --cpp)
    bool sawHtml = false;                 // --html is only legal under --highlight and --doc-links
    bool sawAnsi = false;                 // --ansi, which --doc-links takes too
    bool sawStdio = false;                // --stdio is only legal under --lsp
    long mcpTimeout = -1;                 // --timeout=SECS, only legal under --mcp
    std::string jupyterConn;              // --jupyter FILE: Jupyter's connection file
    std::string jupyterName = "raku";     // --jupyter-install --name=NAME
    std::string jupyterPrefix;            // --jupyter-install --prefix=DIR
    bool sawJupyterOpt = false;           // --name/--prefix seen (only --jupyter-install wants them)

    // Rakudo prints this banner for an unknown option and exits 0; we stay
    // bug-compatible (the exit code included — it is pinned by the suite).
    auto illegalOpt = [&](const std::string& a) -> int {
        std::cerr << "Illegal option " << a.substr(0, a.find('=')) << "\n";
        std::cerr << "  [switches] [--] [programfile] [arguments]\n";
        return 0;
    };
    auto setMode = [&](Mode m, const std::string& tok) -> bool {
        if (mode != Mode::Run && mode != m) {
            std::cerr << "Cannot combine " << modeTok << " with " << tok << "\n";
            return false;
        }
        mode = m; modeTok = tok; return true;
    };
    auto isCompileMode = [&](Mode m) {
        return m == Mode::Bundle || m == Mode::Aot || m == Mode::Exe;
    };

    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        // phase 2: a running program's arguments are never ours to interpret
        // …and `--fmt` takes a LIST of files for `-i` / `--check` / `--diff`,
        // which is the only way a formatter is used in anger.
        if (haveSrc && (mode == Mode::Run || mode == Mode::Fmt)) { progArgs.push_back(a); continue; }
        if (!optionsDone && a == "--") { optionsDone = true; continue; }
        bool isOpt = !optionsDone && a.size() > 1 && a[0] == '-';
        if (isOpt) {
            // the information modes win outright, from any position
            if (a == "--help" || a == "-h")  { mode = Mode::Help; break; }
            // `-q` is documented as taken by every mode, before or after its
            // command — but an information mode breaks out of this loop, so a
            // trailing one was never seen. It cost nothing while this mode had
            // no line to drop; now that it points at `--info`, pick the flag up
            // on the way out.
            if (a == "--version" || a == "-v") {
                mode = Mode::Version;
                for (int j = i + 1; j < argc; j++) {
                    std::string q = argv[j];
                    if (q == "--") break;
                    if (q == "-q" || q == "--quiet") g_quiet = true;
                    // …and a trailing --color, for the same reason: the flags
                    // are documented position-independent, and this is the one
                    // mode that breaks out before reaching them.
                    else if (q == "--color=never"  || q == "--colour=never")  putEnv("RAKUPP_COLOR", "0", true);
                    else if (q == "--color=always" || q == "--colour=always" ||
                             q == "--color"        || q == "--colour")        putEnv("RAKUPP_COLOR", "1", true);
                }
                break;
            }
            if (a == "-V" || a == "--info" || a == "--version-full") { mode = Mode::VersionFull; break; }
            if (a == "--ffi-info")           { mode = Mode::FfiInfo; break; }
            // `--doc=Text` names the renderer. Rakudo accepts any module name
            // there and falls back to its own Text renderer for the one we have,
            // which is what every other value would mean to us anyway.
            if (a == "--doc" || a.rfind("--doc=", 0) == 0) {
                rakupp::rakuppSetDocMode(true); continue;
            }
            // Rakudo's flag: every frame of an uncaught error, uncollapsed and
            // uncapped (issue #67). RAKUPP_BACKTRACE=0|short|full is the env knob.
            if (a == "--ll-exception") { rakupp::rakuppSetLLException(true); continue; }
            // ---- the CLI-BORROW-PLAN flags ----
            // --env-file=FILE: applied right here, so a later option — or the
            // run — already sees the variables (RAKULIB from a .env works).
            if (a == "--env-file" || a.rfind("--env-file=", 0) == 0) {
                std::string p = a.size() > 10 && a[10] == '=' ? a.substr(11)
                              : i + 1 < argc ? std::string(argv[++i]) : std::string();
                if (p.empty()) { std::cerr << "--env-file wants a file\n"; return 4; }
                if (std::string err = loadEnvFile(p); !err.empty()) { std::cerr << err << "\n"; return 4; }
                continue;
            }
            // --color=WHEN (gcc, cargo): it sets the same knob the environment
            // has (RAKUPP_COLOR=0|1), so every colour site — the backtrace, the
            // REPL — reads one answer. `auto` is the default: a terminal,
            // unless NO_COLOR is set. A bare --color means always.
            // --hints: the engine says on stderr when a construct is costing far
            // more than it looks, and what to write instead. It sets the knob the
            // environment has, RAKUPP_HINTS=1, as --color does, so a child
            // process hears it too. Off by default: Rakudo prints nothing there,
            // and a program's stderr is part of what it does.
            if (int rc; knobFlag(a, argc, argv, rc)) { if (rc >= 0) return rc; continue; }   // …and --rat=VALUE
            if (a == "--detect-races") { detectRaces = true; continue; }
            if (a.rfind("--color=", 0) == 0 || a.rfind("--colour=", 0) == 0) {
                std::string v = a.substr(a.find('=') + 1);
                if (v == "always") putEnv("RAKUPP_COLOR", "1", true);
                else if (v == "never") putEnv("RAKUPP_COLOR", "0", true);
                else if (v == "auto") dropEnv("RAKUPP_COLOR");
                else { std::cerr << "--color wants auto, always or never\n"; return 4; }
                continue;
            }
            // --sandbox: the program may not read or write files, start
            // processes, open sockets, call native code or see the environment
            // (src/Sandbox.h). Set before the interpreter exists, never undone.
            // The OS layer under the checks is part of it wherever the platform
            // has one (src/SandboxOs.h); --sandbox=language asks for the checks
            // alone, where it has none or cannot apply it.
            if (a == "--sandbox" || a.rfind("--sandbox=", 0) == 0) {
                if (a != "--sandbox" && a != "--sandbox=language") {
                    std::cerr << "--sandbox takes no value, or =language (the interpreter's own checks only)\n";
                    return 4;
                }
                sandboxFlag = true; sandboxLanguageOnly = a != "--sandbox"; continue;
            }
            // --seed[=N] (rspec --seed, PYTHONHASHSEED): pin rand/pick/roll/
            // shuffle for the run. Bare --seed picks one and announces it on
            // stderr, which is how a flaky run gets a number to rerun with.
            if (a == "--seed") {
                seedSet = seedAnnounce = true;
                seedVal = (long long)(std::chrono::high_resolution_clock::now().time_since_epoch().count() % 1000000000LL);
                if (seedVal < 0) seedVal = -seedVal;
                continue;
            }
            if (a.rfind("--seed=", 0) == 0) {
                std::string v = a.substr(7); char* rest = nullptr;
                seedVal = std::strtoll(v.c_str(), &rest, 10);
                if (v.empty() || !rest || *rest) { std::cerr << "--seed wants a whole number\n"; return 4; }
                seedSet = true; continue;
            }
            // --stack-size=N[K|M|G] (node): the program thread's stack, which is
            // the recursion ceiling. A bare number is MiB — the default is 1G,
            // and node's KB convention would make `--stack-size=64` a 64 KB
            // stack that cannot run anything.
            if (a.rfind("--stack-size=", 0) == 0) {
                std::string v = a.substr(13); char* rest = nullptr;
                unsigned long long n = std::strtoull(v.c_str(), &rest, 10);
                std::string suf = rest ? rest : "";
                unsigned long long mult = suf.empty() || suf == "M" || suf == "m" ? (1ull << 20)
                                        : suf == "K" || suf == "k" ? (1ull << 10)
                                        : suf == "G" || suf == "g" ? (1ull << 30) : 0;
                if (v.empty() || !std::isdigit((unsigned char)v[0]) || !mult || n == 0
                    || n > (1ull << 40) / mult || n * mult < (1ull << 20)) {
                    std::cerr << "--stack-size wants a size with an optional K, M or G suffix"
                                 " (a bare number is MiB; from 1M up to 1T)\n";
                    return 4;
                }
                stackBytes = (size_t)(n * mult);
                continue;
            }
            if (a == "-x") { optX = true; continue; }
            if (a == "--json") { jsonOut = true; continue; }
            if (a == "--stagestats") { stageStats = true; continue; }
            if (a == "--trace") { traceStmts = true; continue; }
            if (a == "--repl-after") { replAfter = true; continue; }
            // DEPS-PLAN: fetch what a `use` cannot find, into the store, and
            // carry on. RAKUPP_DEPS=0 makes it inert, for a harness whose
            // children inherit a RAKUPP_OPT that carries it.
            if (a == "--auto") {
                const char* off = std::getenv("RAKUPP_DEPS");
                g_depsFetch = g_depsHints && !(off && std::string(off) == "0");
                continue;
            }
            // the watcher's CHILD carries a mark: it inherits RAKUPP_OPT, which put
            // `--watch` back into every child — each became a watcher itself, an
            // unbounded chain that never ran the program
            if (a == "--watch") { watch = std::getenv("RAKUPP_WATCH_CHILD") == nullptr; continue; }
            // an information mode, like --help: it answers and stops
            if (a == "--completions" || a.rfind("--completions=", 0) == 0)
                return printCompletions(a.size() > 13 ? a.substr(14) : "");
            if (a == "-I") { if (i + 1 < argc) libPaths.push_back(argv[++i]); continue; }
            if (a.rfind("-I", 0) == 0 && a.size() > 2) { libPaths.push_back(a.substr(2)); continue; }
            // -M <module> loads a module before the program runs (Rakudo/Perl;
            // repeatable, glued -MName works too). -m is the Perl-muscle-memory
            // alias — Rakudo itself rejects -m, a deliberate borrow.
            if (a == "-M" || a == "-m") { if (i + 1 < argc) preloadModules.push_back(argv[++i]); continue; }
            if ((a.rfind("-M", 0) == 0 || a.rfind("-m", 0) == 0) && a.size() > 2) {
                preloadModules.push_back(a.substr(2)); continue;
            }
            // mode selectors
            if (a == "--highlight") { if (!setMode(Mode::Highlight, a)) return 4; continue; }
            if (a == "--fmt") { if (!setMode(Mode::Fmt, a)) return 4; continue; }
            // `-i` / `-i.bak` under --fmt. The perl-style cluster that owns
            // this spelling elsewhere is Run-only (it belongs to -n/-p), so the
            // formatter needs its own arm — same spelling, same glued
            // backup-extension semantics.
            if (mode == Mode::Fmt && (a == "-i" || a.rfind("-i", 0) == 0) && a.size() >= 2 &&
                a.compare(0, 2, "-i") == 0 && (a.size() == 2 || a[2] == '.')) {
                optI = true; backupExt = a.substr(2); continue;
            }
            if (a == "--check") { fmtCheck = true; continue; }
            if (a == "--diff")  { fmtDiff = true; continue; }
            if (a == "--mcp") { if (!setMode(Mode::Mcp, a)) return 4; continue; }
            if (a == "--lsp") { if (!setMode(Mode::Lsp, a)) return 4; continue; }
            // --stdio: the transport flag LSP clients append (vscode-languageclient
            // adds it for TransportKind.stdio). Stdio is the only transport, so
            // under --lsp it is a no-op; anywhere else it stays illegal.
            if (a == "--stdio") { sawStdio = true; continue; }
            // --jupyter FILE: Jupyter launches the kernel with the connection
            // file as its own argv token, so the flag EATS the next argument —
            // it is not the program to run, and the two-phase scan would take
            // it for one.
            if (a == "--jupyter-install") { if (!setMode(Mode::JupyterInstall, a)) return 4; continue; }
            if (a == "--jupyter" || a.rfind("--jupyter=", 0) == 0) {
                if (!setMode(Mode::Jupyter, "--jupyter")) return 4;
                if (a.size() > 9 && a[9] == '=') jupyterConn = a.substr(10);
                else if (i + 1 < argc) jupyterConn = argv[++i];
                continue;
            }
            if (a.rfind("--name=", 0) == 0) { jupyterName = a.substr(7); sawJupyterOpt = true; continue; }
            if (a.rfind("--prefix=", 0) == 0) { jupyterPrefix = a.substr(9); sawJupyterOpt = true; continue; }
            if (a == "--timeout" || a.rfind("--timeout=", 0) == 0) {
                std::string v = a.size() > 9 && a[9] == '=' ? a.substr(10)
                              : i + 1 < argc ? std::string(argv[++i]) : std::string();
                char* rest = nullptr;
                mcpTimeout = std::strtol(v.c_str(), &rest, 10);
                if (v.empty() || !rest || *rest || mcpTimeout < 0) {
                    std::cerr << "--timeout wants a whole number of seconds (0 = no limit)\n";
                    return 4;
                }
                continue;
            }
            if (a == "--ansi" || a == "--terminal") {
                // a bare --ansi implies --highlight (terminal output), unless it is --doc-links' format
                sawAnsi = true; hlFmt = "ansi";
                if (mode == Mode::DocLinks) continue;
                if (mode != Mode::Run && mode != Mode::Highlight) return illegalOpt(a);
                if (!setMode(Mode::Highlight, "--highlight")) return 4; continue;
            }
            if (a == "--html") { sawHtml = true; hlFmt = "html"; continue; }
            if (a == "--doc-links") {   // after a bare --ansi, which took --highlight for want of a mode
                if (mode == Mode::Highlight && sawAnsi && modeTok == "--highlight") mode = Mode::Run;
                if (!setMode(Mode::DocLinks, a)) return 4; continue;
            }
            if (a == "--ast" || a == "--dump-ast") { if (!setMode(Mode::Ast, "--ast")) return 4; continue; }
            // `--rakuast[=tok,tok…]`. A COMMA LIST, like --slim's, rather than
            // one exact spelling: the values compose (`--rakuast=tree,compunit`
            // is a thing to want) and a typo is an error instead of a silent
            // fallback to the default. `-q` is deliberately NOT one of the
            // knobs — its documented contract is to drop a mode's progress and
            // success lines and never to change its product, and `--ast`
            // already shows what that means for a dump mode: nothing.
            if (a == "--rakuast" || a.rfind("--rakuast=", 0) == 0) {
                if (!setMode(Mode::RakuAst, "--rakuast")) return 4;
                std::string spec = a.size() > 9 ? a.substr(10) : "";
                for (size_t pos = 0; pos <= spec.size(); ) {
                    size_t comma = spec.find(',', pos);
                    std::string tok = spec.substr(pos, comma == std::string::npos
                                                          ? std::string::npos : comma - pos);
                    pos = comma == std::string::npos ? spec.size() + 1 : comma + 1;
                    if (tok.empty()) continue;
                    if (tok == "tree")          rakuAstSource = false;
                    else if (tok == "attrs")    rakuAstAttrs = true;
                    else if (tok == "compunit") rakuAstCompUnit = true;
                    else {
                        std::cerr << "--rakuast: unknown '" << tok
                                  << "' (expected tree, attrs or compunit)\n";
                        return 4;
                    }
                }
                continue;
            }
            if (a == "--ast-roundtrip") { if (!setMode(Mode::AstRoundtrip, a)) return 4; continue; }
            if (isSettingFlag(a)) {
                if (!setMode(Mode::PrecompSetting, a.substr(0, a.find('=')))) return 4;
                auto eq = a.find('=');
                precompKey = a.substr(2, eq - 2); precompVal = a.substr(eq + 1);
                continue;
            }
            if (a == "--precomp-info")  { if (!setMode(Mode::PrecompInfo, a)) return 4; continue; }
            if (a == "--precomp-clean") { if (!setMode(Mode::PrecompClean, a)) return 4; continue; }
            if (a == "--jit-info")  { if (!setMode(Mode::JitInfo, a)) return 4; continue; }
            if (a == "--jit-clean") { if (!setMode(Mode::JitClean, a)) return 4; continue; }
            if (a == "-c")     { if (!setMode(Mode::Check, a)) return 4; continue; }
            if (a == "--lint") { if (!setMode(Mode::Lint, a)) return 4; continue; }
            if (a == "--cpp" || a == "--emit-cpp") { if (!setMode(Mode::Cpp, "--cpp")) return 4; continue; }
            // Each backend answers to both spellings. `--cpp` and `--target=js`
            // grew up separately — the second for Rakudo muscle memory, which is
            // where `--target=` came from — and a reader had no way to guess that
            // one took a key and the other did not.
            if (a == "--js") { if (!setMode(Mode::Js, "--target=js")) return 4; continue; }
            if (a == "--bundle") { if (!setMode(Mode::Bundle, a)) return 4; continue; }
            if (a == "--aot")    { if (!setMode(Mode::Aot, a)) return 4; continue; }
            if (a == "--exe")    { if (!setMode(Mode::Exe, a)) return 4; continue; }
            if (a.rfind("--target=", 0) == 0) {  // Rakudo muscle memory
                std::string t = a.substr(9);
                if (t == "parse") { if (!setMode(Mode::Check, a)) return 4; }
                else if (t == "ast") { if (!setMode(Mode::Ast, a)) return 4; }
                else if (t == "js") { if (!setMode(Mode::Js, a)) return 4; }
                else if (t == "arduino" || t == "microbit") { if (!setMode(t == "arduino" ? Mode::Arduino : Mode::MicroBit, a)) return 4; }
                else if (t == "cpp" || t == "c++") { if (!setMode(Mode::Cpp, "--cpp")) return 4; }
                // Raku out of Raku is the formatter: the same "emit source in
                // language X" the other targets do, where X happens to be the
                // language it came from.
                else if (t == "raku") { if (!setMode(Mode::Fmt, "--fmt")) return 4; }
                // The RakuAST view. Its comma list (`tree`, `attrs`, `compunit`)
                // stays on `--rakuast=`, since `--target=` has a comma meaning of
                // its own to protect; this spelling gives the default view.
                else if (t == "rakuast") { if (!setMode(Mode::RakuAst, "--rakuast")) return 4; }
                else { std::cerr << "Unknown --target '" << t << "' (supported: parse, ast, rakuast, js, arduino, microbit, cpp, raku)\n"; return 4; }
                continue;
            }
            // --target=js companions (TRANSPILE-PLAN): --verify runs the program under
            // the interpreter and the JS host and emits only on agreement;
            // --fallback=wasm opts in to the WebAssembly-wrapper tier.
            if (a == "--verify") { g_jsVerify = true; continue; }
            if (a == "--module") { g_jsModule = true; continue; }
            if (a == "--sim") { g_arduinoSim = true; continue; }
            if (a == "--runtime") { g_jsRuntimeOnly = true; continue; }
            if (a.rfind("--fallback=", 0) == 0) {
                std::string f = a.substr(11);
                if (f != "wasm") { std::cerr << "Unknown --fallback '" << f << "' (supported: wasm)\n"; return 4; }
                g_jsFallback = f; continue;
            }
            if (a == "--profile") { profileDest = "-"; continue; }
            if (a.rfind("--profile=", 0) == 0) {
                profileDest = a.substr(10);
                if (profileDest.empty()) { std::cerr << "Usage: rakupp --profile[=FILE] PROGRAM\n"; return 4; }
                continue;
            }
            if (a == "--quiet" || a == "-q") { quiet = g_quiet = true; continue; }
            if (a == "--jit" || a.rfind("--jit=", 0) == 0) {
                std::string err = rakupp::jit::parseSpec(a.size() > 5 ? a.substr(6) : "", g_jitOpt);
                if (!err.empty()) { std::cerr << err << "\n"; return 4; }
                g_jitAsked = sawJitFlag = true; continue;
            }
            if (a == "--cnp" || a.rfind("--cnp=", 0) == 0) {
                std::string err = rakupp::jit::parseCnpSpec(a.size() > 5 ? a.substr(6) : "", g_jitOpt);
                if (!err.empty()) { std::cerr << err << "\n"; return 4; }
                g_jitAsked = true; continue;
            }
            if (a == "-o") { if (i + 1 < argc) outPath = argv[++i]; continue; }
            if (a.rfind("-o", 0) == 0 && a.size() > 2) { outPath = a.substr(2); continue; }
            // any -O… turns on the codegen optimizer; a suffix (-O3/-Os/…)
            // is forwarded to the C++ compiler for the generated binary.
            if (a.rfind("-O", 0) == 0) { optimize = true; if (a.size() > 2) ccOpt = a; continue; }
            // --exe-info FILE — print a compiled binary's embedded build
            // manifest and stop. A diagnostic mode: it takes the file
            // directly (the argument is a binary, not Raku source, so it
            // must not fall through to the program-token phase).
            if (a == "--exe-info") {
                if (i + 1 >= argc) { std::cerr << "Usage: rakupp --exe-info BINARY\n"; return 4; }
                return exeInfo(argv[i + 1]);
            }
            // --slim[=SPEC] — how much of itself a compiled binary keeps
            // (SLIM-PLAN). Level `safe` is the no-flag default; the SPEC's
            // errors name what exists, so a wrong ask teaches the grammar.
            if (a == "--slim" || a.rfind("--slim=", 0) == 0) {
                std::string err = parseSlimSpec(a.size() > 6 ? a.substr(7) : "");
                if (!err.empty()) { std::cerr << err << "\n"; return 4; }
                if (g_slim.directive == SlimDirective::Help) return slimHelp(exePath);
                g_slimExplicit = true; continue;
            }
            // --standalone (MODULES-PLAN B2): a module the compile modes
            // cannot embed becomes a BUILD ERROR instead of a silent
            // load-from-disk-at-run-time fallback.
            if (a == "--standalone") { g_standalone = true; continue; }
            // --static: the compiled binary carries its C++ runtime (see the
            // flag's declaration for what that means per platform).
            if (a == "--static") { g_static = true; continue; }
            if (a == "-e" || (a.rfind("-e", 0) == 0 && a.size() > 2)) {
                if (!haveSrc) {
                    if (a == "-e") {
                        if (i + 1 >= argc) { std::cerr << "No code given for -e\n"; return 4; }
                        src = argv[++i];
                    }
                    else { src = a.substr(2); } // attached form: -e"say 123"
                    haveSrc = true; fileName = "-e";
                }
                continue;
            }
            // -F<sep>: the autosplit separator (implies -a, which implies -n).
            // A literal string with \t-style escapes by default — perl regex
            // syntax is not Raku regex syntax, so the regex form is the
            // explicit /…/ spelling. Glued (perl's only form) or separate.
            if (a == "-F") { if (i + 1 < argc) { fieldSep = argv[++i]; haveF = true; } continue; }
            if (a.rfind("-F", 0) == 0 && a.size() > 2) { fieldSep = a.substr(2); haveF = true; continue; }
            // perl-style line-loop clusters: -n / -p / -a / -l / -0[octal],
            // combinable in one token (-lane, -0777pe); 'e' ENDS the cluster
            // with everything after it glued as the code (the shell strips
            // the quotes).
            if (mode == Mode::Run && !haveSrc) {
                size_t j = 1;
                bool sawN = false, sawP = false, sawE = false, sawA = false, sawL = false, sawX = false, ok = true;
                long saw0 = -1;
                while (j < a.size()) {
                    char c = a[j];
                    if (c == 'n') { sawN = true; j++; }
                    else if (c == 'p') { sawP = true; j++; }
                    else if (c == 'a') { sawA = true; j++; }
                    else if (c == 'l') { sawL = true; j++; }
                    else if (c == 'x') { sawX = true; j++; }
                    else if (c == '0') { // -0[octal]: value in octal, like perl
                        j++; long v = 0;
                        while (j < a.size() && a[j] >= '0' && a[j] <= '7') { v = v * 8 + (a[j] - '0'); j++; }
                        saw0 = v;
                    }
                    else if (c == 'i') { // -i[.ext()]: the REST of the token is the
                        // backup extension, exactly as in perl — which is also
                        // perl's famous -pie trap: the 'e' becomes the extension
                        optI = true; backupExt = a.substr(j + 1); j = a.size();
                        break;
                    }
                    else if (c == 'e') { sawE = true; j++; break; }
                    else { ok = false; break; } // -nfoo is not a flag cluster at all
                }
                if (ok && (sawN || sawP || sawA || sawL || sawX || sawE || saw0 >= 0 || optI)) {
                    optN |= sawN; optP |= sawP; optA |= sawA; optL |= sawL; optX |= sawX;
                    if (saw0 >= 0) recMode = saw0;
                    if (sawE) {
                        if (j < a.size()) { src = a.substr(j); }
                        else {
                            if (i + 1 >= argc) { std::cerr << "No code given for -e\n"; return 4; }
                            src = argv[++i];
                        }
                        haveSrc = true; fileName = "-e";
                    }
                    continue;
                }
            }
            return illegalOpt(a);
        }
        // a non-option token: the source program (or the tool's input)
        if (a == "-" && !haveSrc) { // read it from stdin, explicitly
            std::ostringstream ss; ss << std::cin.rdbuf(); src = ss.str();
            haveSrc = true; fileName = "-";
            continue;
        }
        if (!haveSrc) {
            // `rakupp install` / `rakupp doc` rewrote argv to name an embedded
            // tool; its source comes from the binary, not from disk. Consumed
            // once, so a later argument that happens to share the name is a
            // plain file again.
            if (!g_embeddedTool.empty() && a == g_embeddedTool) {
                src = g_embeddedSrc; fileName = a; haveSrc = true;
                g_embeddedTool.clear(); g_embeddedSrc.clear();
                continue;
            }
            if (int rc = readProgramArg(a, mode == Mode::Run, src); rc >= 0) return rc;
            fileName = a; haveSrc = true;
            continue;
        }
        // tool modes ignore stray extra non-options (as their old scans did)
    }
    // flags collected above that the final mode has no use for are illegal —
    // same banner the flag would have earned in run mode all along
    if (mode != Mode::Help && mode != Mode::Version && mode != Mode::VersionFull
        && mode != Mode::FfiInfo) {
        if (sawHtml && mode != Mode::Highlight && mode != Mode::DocLinks) return illegalOpt("--html");
        if (mode == Mode::DocLinks && sawHtml + sawAnsi + jsonOut > 1) { std::cerr << "--doc-links takes one of --html, --ansi and --json\n"; return 4; }
        if (sawStdio && mode != Mode::Lsp) return illegalOpt("--stdio");
        // (-q is deliberately absent here: every mode takes it — see g_quiet)
        if (mcpTimeout >= 0 && mode != Mode::Mcp) return illegalOpt("--timeout");
        if (mode == Mode::Lsp && haveSrc) {
            // Same shape as --mcp: the server IS the program, stdio is the
            // protocol, and the editor sends documents over it — not argv.
            std::cerr << "--lsp serves an editor over stdio and takes no program\n";
            return 4;
        }
        if (mode == Mode::Mcp) {
            // The server IS the program; stdio is the protocol. A source file
            // or -e here is a misunderstanding worth a sentence, not a guess.
            if (haveSrc) {
                std::cerr << "--mcp serves the interpreter over stdio and takes no program\n";
                return 4;
            }
            if (!libPaths.empty()) {
                std::cerr << "--mcp: the embedded session reads RAKULIB=dir1,dir2 — use that instead of -I\n";
                return 4;
            }
        }
        if (sawJupyterOpt && mode != Mode::JupyterInstall) {
            return illegalOpt(jupyterPrefix.empty() ? "--name" : "--prefix");
        }
        if (mode == Mode::Jupyter) {
            // Same rule as --mcp: the kernel IS the program, and its input
            // arrives over five sockets rather than from a file.
            if (jupyterConn.empty()) {
                std::cerr << "--jupyter wants the connection file Jupyter passes as {connection_file}\n";
                return 4;
            }
            if (haveSrc) {
                std::cerr << "--jupyter serves a notebook frontend and takes no program\n";
                return 4;
            }
        }
        if (!outPath.empty() && !isCompileMode(mode) && mode != Mode::Js && mode != Mode::Cpp && mode != Mode::Arduino && mode != Mode::MicroBit) return illegalOpt("-o");
        if (g_jsModule && mode != Mode::Js) return illegalOpt("--module");
        if (g_arduinoSim && mode != Mode::Arduino && mode != Mode::MicroBit) return illegalOpt("--sim");
        if ((g_jsVerify || g_jsRuntimeOnly || !g_jsFallback.empty()) && mode != Mode::Js) return illegalOpt(g_jsVerify ? "--verify" : g_jsRuntimeOnly ? "--runtime" : "--fallback");
        if (optimize && !isCompileMode(mode) && mode != Mode::Cpp) return illegalOpt("-O");
        // --slim shapes the LINK of a compiled binary, so it means nothing to
        // the interpreter or to --cpp (which emits source and never links).
        if (g_slimExplicit && !isCompileMode(mode)) return illegalOpt("--slim");
        if (g_standalone && !isCompileMode(mode) && mode != Mode::Js) return illegalOpt("--standalone");
        if (g_static && !isCompileMode(mode)) return illegalOpt("--static");   // a link flag, like --slim
        // -M applies where the program is checked, compiled or run; the pure
        // source tools see the file exactly as written
        if (!preloadModules.empty() &&
            (mode == Mode::Highlight || mode == Mode::DocLinks || mode == Mode::Ast || mode == Mode::RakuAst || mode == Mode::AstRoundtrip ||
             mode == Mode::PrecompSetting || mode == Mode::PrecompInfo || mode == Mode::PrecompClean ||
             mode == Mode::JitInfo || mode == Mode::JitClean))
            return illegalOpt("-M");
        if (haveF && mode != Mode::Run) return illegalOpt("-F");
        // --profile is for interpreted runs; a compiled binary has no
        // interpreter inside — use the OS profiler there (see CLI-PLAN.md)
        if (!profileDest.empty() && mode != Mode::Run) return illegalOpt("--profile");
        // --seed and --stack-size shape a RUN (a program, a REPL, a served
        // session); the source tools and the compilers have nothing to shape
        bool runsCode = mode == Mode::Run || mode == Mode::Mcp || mode == Mode::Jupyter;
        if (seedSet && !runsCode) return illegalOpt("--seed");
        // --sandbox confines code that RUNS: a program, -e, the REPL, an MCP
        // session. The Jupyter kernel is not confined yet (SANDBOX-PLAN S1).
        if (sandboxFlag && (!runsCode || mode == Mode::Jupyter)) return illegalOpt("--sandbox");
        if (stackBytes && !runsCode) return illegalOpt("--stack-size");
        // --detect-races watches what the interpreter runs: compiled code has no hooks
        if (detectRaces && !runsCode) return illegalOpt("--detect-races");
        if (detectRaces && g_jitAsked) { std::cerr << "--detect-races cannot see inside the loops --jit and --cnp compile; drop one of them\n"; return 4; }
        if (jsonOut && mode != Mode::Check && mode != Mode::Lint && mode != Mode::DocLinks) return illegalOpt("--json");
        if (stageStats && mode != Mode::Run) return illegalOpt("--stagestats");
        if (traceStmts && mode != Mode::Run) return illegalOpt("--trace");
        if (replAfter && mode != Mode::Run) return illegalOpt("--repl-after");
        if (watch && mode != Mode::Run && mode != Mode::Check && mode != Mode::Lint) return illegalOpt("--watch");
    }
    if (watch) {
        // the loop runs THIS command line, minus --watch, as a child per change
        if (!haveSrc || fileName == "-e" || fileName == "-" || programUrl(fileName)) {
            std::cerr << "--watch needs a program file to watch (not -e code, stdin or a URL)\n";
            return 4;
        }
        std::vector<std::string> childArgs;
        for (int i = 1; i < argc; i++) if (std::string(argv[i]) != "--watch") childArgs.push_back(argv[i]);
        return watchLoop(exePath, childArgs, fileName, libPaths);
    }
    // --detect-races: the detector's switch is read once, as the process
    // starts, so that the hooks test a constant. The flag sets RAKUPP_RACE and
    // runs this same command line again, in place; the new process clears
    // both variables first thing, so the program's own children run unwatched.
    if (detectRaces && !rakupp::g_race) {
        putEnv("RAKUPP_RACE", "1", true);
        putEnv("RAKUPP_RACE_FLAG", "1", true);
#if !defined(_WIN32)
        ::execv(exePath.c_str(), osArgv);   // (not the RAKUPP_OPT-merged argv: the new process merges it again)
        std::cerr << "--detect-races: cannot run " << exePath << " again: " << std::strerror(errno) << "\n";
        return 4;
#else
        return runChild(exePath, std::vector<std::string>(osArgv + 1, osArgv + osArgc));
#endif
    }
    if (stageStats) rakupp::rakuppSetStageStats(true);
    if (traceStmts) rakupp::rakuppSetTrace(true);
    if (seedSet) {
        rakupp::rakuppSetSeed(seedVal);
        if (seedAnnounce) std::cerr << "rakupp: --seed=" << seedVal << "\n";
    }
    if (stackBytes) rakupp::rakuppSetStackBytes(stackBytes);
    // -x: the program starts at the first line that begins with `#!` and names
    // raku; whatever precedes it (a mail header, a document) is not code.
    // Perl's flag, with one divergence: the skipped lines are blanked, not
    // removed, so an error's line number still matches the file as an editor
    // shows it (perl counts from the #! line).
    if (optX && haveSrc) {
        if (fileName == "-e") { std::cerr << "-x looks for a #! line in a program file, not in -e code\n"; return 4; }
        size_t pos = 0; int skipped = 0; bool found = false;
        while (pos < src.size()) {
            size_t eol = src.find('\n', pos);
            std::string ln = src.substr(pos, eol == std::string::npos ? std::string::npos : eol - pos);
            if (ln.rfind("#!", 0) == 0 && ln.find("raku") != std::string::npos) { found = true; break; }
            skipped++;
            if (eol == std::string::npos) { pos = src.size(); break; }
            pos = eol + 1;
        }
        if (!found) { std::cerr << "No Raku script found in input (-x looks for a #! line naming raku)\n"; return 2; }
        src = std::string((size_t)skipped, '\n') + src.substr(pos);
    }
    if (!profileDest.empty()) rakupp::prof::setDest(profileDest);
    // the perl-family implications (perl 5.20+): -F implies -a, -a implies -n
    if (haveF) optA = true;
    if (optA && !optP) optN = true;
    if (recMode > 0 && recMode != 0777) { // 0777 is C++ octal — 511, perl's slurp marker
        std::cerr << "Only -0 (NUL records) and -0777 (slurp mode) are supported\n";
        return 4;
    }
    // -i refusals — each a DELIBERATE divergence from perl, which silently
    // no-ops -i without -n/-p and falls back to editing stdin(!) with no files
    if (optI && !(optN || optP) && mode != Mode::Fmt) {
        std::cerr << "-i is only meaningful together with -n or -p\n";
        return 4;
    }
    if (optI && recMode == 0) {
        std::cerr << "-0 (NUL records) does not combine with -i; use line mode or -0777\n";
        return 4;
    }
    if (sandboxFlag && !sandboxStart(optI, sawJitFlag, profileDest, sandboxLanguageOnly,
                                     fileName, haveSrc, libPaths, exePath))
        return 4;
    if (haveF) { // -F/RE/ is a Raku regex; anything else is a literal separator
        if (fieldSep.size() >= 2 && fieldSep.front() == '/' && fieldSep.back() == '/') {
            fieldSep = fieldSep.substr(1, fieldSep.size() - 2);
            fieldSepRegex = true;
        }
        else { // C-style escapes in the literal form: -F'\t' means a TAB
            std::string t;
            for (size_t k = 0; k < fieldSep.size(); k++) {
                if (fieldSep[k] == '\\' && k + 1 < fieldSep.size()) {
                    char n = fieldSep[++k];
                    t += n == 't' ? '\t' : n == 'n' ? '\n' : n == 'r' ? '\r' : n == '0' ? '\0' : n;
                }
                else { t += fieldSep[k]; }
            }
            fieldSep = t;
        }
    }
    // -M/-m: the program behaves as if it began with `use <module>; ` — joined
    // on the program's own first line, so error line numbers do not shift.
    // (Run mode applies it LAST, after the -n/-p wrap, so the `use` sits
    // outside the implicit line loop.)
    std::string usePrefix;
    for (auto& m : preloadModules) usePrefix += "use " + m + "; ";
    if (!usePrefix.empty() && haveSrc && mode != Mode::Run) {
        src = usePrefix + src;
        rakupp::g_preludeCols = (int)usePrefix.size();   // not the program's own statements
    }

    if (mode == Mode::Help) { printHelp(); return 0; }
    // Two questions, two answers — Rakudo's split, and perl's before it.
    //
    // `-v` / `--version` answers the one every script and every bug report
    // asks: which release, built from which commit and when, for which
    // platform. One line, so it quotes into an issue, a CI log or a table
    // without reformatting, and so `head -1` is not needed to get it.
    //
    // The release version with `git describe` folded onto it
    // (rakupp::describedVersion): "3.28.0" on a release, "3.28.0-6-gcb851ea-
    // modified" off one. The REPL banner prints the same string.
    //
    // The two come from different places, though — cmake's project(VERSION)
    // and the git tag — and a tag HAS been cut against an unbumped tree
    // (v3.20.0). When they disagree, or when there is no describe to fold
    // (a build outside a git checkout), both are printed: that disagreement
    // is exactly what this line exists to expose, and folding it away would
    // hide it.
    if (mode == Mode::Version) {
        std::string ver, note;
        if (!rakupp::describedVersion(ver))
            note = std::string("build ") + rakupp::buildId() + ", ";
        std::cout << "Raku++ " << ver << " (" << note << rakupp::buildDate()
                  << ") " << rakupp::platform() << "\n";
        // `--info` is the flag nobody finds. This line answers the question
        // people came with, so they never look for a fuller one — and then a
        // bug report arrives without the compiler, without the FFI backend and
        // without which of several builds on the machine actually answered.
        // So the version line names the flag that has them.
        //
        // Only for a person, though: piped or redirected this mode stays the
        // single machine-readable line the installer, the updater, install.sh
        // and the perf gates parse, byte for byte what it printed before. `-q`
        // drops it the way it drops every other line a mode prints about
        // itself.
        if (!g_quiet && stdoutIsTty()) {
            // The colour POLICY, not just "can this terminal do escapes":
            // consoleAnsi() answers the second question and on POSIX is
            // unconditionally true, so asking it alone printed `ESC[2m` straight
            // through `--color=never` and through NO_COLOR, which the README
            // promises is honoured. Same rule the backtrace uses: RAKUPP_COLOR
            // decides when it is set (that is where --color lands), otherwise a
            // terminal that can, and never against NO_COLOR.
            const char* force = std::getenv("RAKUPP_COLOR");
            const std::string f = force ? force : "";
            const bool colour = f == "1" ? true
                              : f == "0" ? false
                              : (rakupp::consoleAnsi(1) && std::getenv("NO_COLOR") == nullptr);
            std::cout << (colour ? "\033[2m" : "")
                      // 76 columns: it must not wrap at 80 beside a version
                      // line that does not. It names what the line above does
                      // NOT already carry, which is the whole point of it.
                      << "`rakupp --info` adds the compiler, the FFI backend "
                         "and which binary answered"
                      << (colour ? "\033[0m" : "") << "\n";
        }
        return 0;
    }
    // `-V` is the same identity with everything a bug report needs around it,
    // as an aligned label/value block. The }i{ between the version and the
    // tagline is Camelia, in the three ASCII characters every terminal draws
    // alike.
    //
    // FFI and Exe are here rather than in `-v` because neither is derivable
    // from the outside: which libffi was found is the first question to ask of
    // a NativeCall bug, and on a machine with several builds (build/ beside
    // build-arm64/) the path is the only way to know which one just answered.
    if (mode == Mode::VersionFull) {
        // Camelia herself where a terminal can draw her, and the three ASCII
        // characters every terminal draws alike where it cannot. She is two
        // columns wide against the ASCII form's three, which moves the tagline
        // by one — the label column, and so the block, is untouched.
        const char* camelia = rakupp::consoleUnicode(1) ? "\xF0\x9F\xA6\x8B" : "}i{";
        std::cout << "Raku++  " RAKUPP_VERSION " " << camelia
                  << " a Raku interpreter and compiler in C++\n"
                     // 6.e is implemented and gated, so a program gets 6.d
                     // unless it asks for 6.e. The exceptions are named on the
                     // support page rather than in a banner line nobody can fit
                     // them into.
                     "Raku    6.d (6.e with `use v6.e.PREVIEW`)\n"
                  << "Build   " << rakupp::buildId() << ", " << rakupp::buildDate() << "\n"
                  << "Target  " << rakupp::platform() << ", " << rakupp::compilerId() << "\n"
                  << "FFI     " << ffi::describe() << "\n"
                  // What `--cnp` has to work with in THIS binary. The stencils
                  // are baked in at build time, so "which instruction set, and
                  // are there any" is a property of the binary in front of you
                  // and the first thing to ask of a `--cnp` bug report.
                  << "Cnp     " << (rakupp::cnp::available()
                        ? std::string("copy-and-patch stencils for ") + rakupp::cnp::arch()
                        : std::string("none — ") + rakupp::cnp::unavailableReason()) << "\n"
                  // What --sandbox confines with on THIS machine: where the OS
                  // layer is missing, plain --sandbox refuses to run.
                  << "Sandbox " << [] {
                        std::string os = rakupp::sandboxOsDescribe();
                        return os.rfind("none", 0) == 0
                            ? "built-in checks only (--sandbox=language)" + os.substr(4)
                            : "built-in checks + " + os;
                     }() << "\n"
                  << "Exe     " << exePath << "\n"
                  << "Home    https://raku.online\n";
        return 0;
    }
    // Which FFI backend NativeCall will use. The first question to ask of a
    // native-call bug report, and how the test suite tells its two CI legs
    // apart, so it is worth a flag of its own.
    if (mode == Mode::FfiInfo) { std::cout << ffi::describe() << "\n"; return 0; }

    if (mode == Mode::Jupyter) {
        rakupp::jupyter::Options jo;
        jo.connectionFile = jupyterConn;
        jo.preload = preloadModules;
        return rakupp::jupyter::runKernel(jo);
    }

    if (mode == Mode::JupyterInstall) {
        rakupp::jupyter::InstallOptions io;
        io.selfExe = exePath;
        io.name = jupyterName;
        io.prefix = jupyterPrefix;
        io.quiet = g_quiet;
        return rakupp::jupyter::installKernelspec(io);
    }

    // --lsp : the Language Server, JSON-RPC over stdin/stdout. Its diagnostics
    // run the SAME lex -> parse -> lintProgram pipeline as --lint, so an editor's
    // squiggles can never disagree with the CLI; hover and completion read the
    // baked REFERENCE.md. Nothing in the engine is reached — no interpreter, no
    // codegen.
    if (mode == Mode::Lsp) return rakupp::runLsp(rakupp::referenceGuide());

    if (mode == Mode::Mcp) {
        rakupp::mcp::Options mo;
        if (mcpTimeout >= 0) mo.timeoutSecs = (int)mcpTimeout;
        mo.preload = preloadModules;
        mo.quiet = g_quiet;
        return rakupp::mcp::runServer(mo);
    }

    // --highlight [--html|--ansi] [FILE | -e CODE | -]  : syntax-highlight Raku
    // and exit. Default format is html (the course consumer); `-`/no file reads
    // stdin, so it drops in for `pygmentize -f html -l raku`. Flag composition
    // (`--ansi --highlight` == `--highlight --ansi`, bare `--ansi` implies
    // --highlight) is the option parser's doing now.
    if (mode == Mode::Highlight) {
        if (!haveSrc) { std::ostringstream ss; ss << std::cin.rdbuf(); src = ss.str(); }
        std::cout << highlight(src, hlFmt);
        return 0;
    }

    // --doc-links [--html|--ansi|--json] [FILE | -e CODE | -]: DocLinks.h. Nothing runs.
    if (mode == Mode::DocLinks) {
        if (!haveSrc) { std::ostringstream ss; ss << std::cin.rdbuf(); src = ss.str(); fileName = "-"; }
        return rakupp::runDocLinks(src, fileName, jsonOut ? "json" : sawHtml ? "html" : sawAnsi ? "ansi" : "text");
    }

    // --fmt FILE : the formatter (FMT-PLAN). Its gates live in formatSource(),
    // so every caller gets them; this is only the surface.
    if (mode == Mode::Fmt) {
        if (!haveSrc) { std::cerr << "Usage: rakupp --fmt FILE | --fmt -e CODE [--check|--diff]\n"; return 4; }
        // Every file named on the command line. Without -i/--check/--diff there
        // must be exactly one, or stdout would interleave two programs.
        std::vector<std::string> files;
        if (fileName != "-e") files.push_back(fileName);
        for (auto& extra : progArgs) files.push_back(extra);
        if (!optI && !fmtCheck && !fmtDiff && files.size() > 1) {
            std::cerr << "--fmt writes to stdout, so it takes one file; use -i, --check or --diff for several\n";
            return 4;
        }
        if (files.size() > 1 || optI) {
            int worst = 0;
            for (const std::string& f : files) {
                std::ifstream in(f, std::ios::binary);
                if (!in) { std::cerr << "--fmt: cannot read " << f << "\n"; worst = std::max(worst, 4); continue; }
                std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                in.close();
                FmtResult fr = formatSource(text);
                if (fr.status == FmtStatus::ParseError) {
                    std::cerr << "--fmt: " << f << " does not parse; skipped\n";
                    worst = std::max(worst, 3); continue;
                }
                if (fr.status != FmtStatus::Ok) {
                    std::cerr << "===INTERNAL=== --fmt: " << f << " — a gate refused this file, so it was not\n"
                                 "written. This is a bug in rakupp; please report it with the file\n";
                    worst = std::max(worst, 5); continue;
                }
                if (!fr.changed) continue;         // already formatted: not rewritten, mtime intact
                if (fmtCheck) { std::cout << f << "\n"; worst = std::max(worst, 1); continue; }
                if (fmtDiff)  { std::cout << fmtUnifiedDiff(f, text, fr.text); worst = std::max(worst, 1); continue; }
                if (!backupExt.empty()) {
                    std::ofstream bk(f + backupExt, std::ios::binary);
                    bk << text;
                }
                std::ofstream out(f, std::ios::binary);
                if (!out) { std::cerr << "--fmt: cannot write " << f << "\n"; worst = std::max(worst, 4); continue; }
                out << fr.text;
            }
            return worst;
        }

        FmtResult r = formatSource(src);
        switch (r.status) {
            case FmtStatus::ParseError:
                std::cerr << "===SORRY!=== --fmt: the input does not parse; nothing was formatted\n";
                return 3;
            case FmtStatus::SemanticRefusal:
                std::cerr << "===INTERNAL=== --fmt: formatting would have changed the program, so nothing\n"
                             "was written. This is a bug in rakupp, not in your code — please report it\n"
                             "with the file at https://github.com/ash/rakupp/issues\n";
                return 5;
            case FmtStatus::NotIdempotent:
                std::cerr << "===INTERNAL=== --fmt: formatting is not stable on this file (formatting the\n"
                             "result would change it again), so nothing was written. This is a bug in\n"
                             "rakupp — please report it with the file\n";
                return 5;
            case FmtStatus::Ok: break;
        }
        if (fmtCheck || fmtDiff) {
            if (!r.changed) return 0;
            if (fmtCheck) std::cout << (fileName.empty() ? "-" : fileName) << "\n";
            else std::cout << fmtUnifiedDiff(fileName.empty() ? "-" : fileName, src, r.text);
            return 1;   // the CI form: work remains
        }
        std::cout << r.text;
        return 0;
    }

    // --rakuast FILE | --rakuast -e CODE : print the RakuAST VIEW and exit.
    // Not our tree — the sibling of `--ast`, and the half of the tree oracle
    // that runs here. tools/rakuast-oracle-dump.raku prints the same
    // serialization from Rakudo, so the comparison is a `diff`.
    if (mode == Mode::RakuAst) {
        if (!haveSrc) { std::cerr << "Usage: rakupp --rakuast FILE | --rakuast -e CODE\n"; return 4; }
        Interpreter interp;
        try {
            dumpRakuAst(interp, src, std::cout, rakuAstCompUnit, rakuAstAttrs, rakuAstSource);
        } catch (RakuError& e) {
            std::cerr << "===SORRY!=== " << e.message << "\n";
            return 2;
        } catch (const ParseError& e) {
            std::cerr << "===SORRY!=== Parse error at line " << e.line << ": " << e.what() << "\n";
            return 2;
        }
        return 0;
    }
    // --ast FILE | --ast -e CODE : print the parsed AST and exit
    // (--dump-ast and --target=ast are kept as compatible aliases)
    if (mode == Mode::Ast) {
        if (!haveSrc) { std::cerr << "Usage: rakupp --ast FILE | --ast -e CODE\n"; return 4; }
        try {
            Lexer lexer(src);
            lexer.tolerant_ = true;
            auto toks = lexer.tokenize();
            applyL10N(src, toks, effectiveSearchPath(libPaths));
            Parser parser(std::move(toks));
            parser.src_ = &src;
            parser.libPaths_ = effectiveSearchPath(libPaths);
            Program prog = parser.parseProgram();
            dumpAst(prog, std::cout);
        } catch (const ParseError& e) {
            std::cerr << "===SORRY!=== Parse error at line " << e.line << ": " << e.what() << "\n";
            return 2;
        }
        return 0;
    }

    // --ast-roundtrip FILE : parse, serialize, deserialize, and prove the tree
    // survived. Two independent checks, because they fail differently:
    //   * re-serializing the rebuilt tree must give BYTE-IDENTICAL output —
    //     catches a field the reader skips or misorders;
    //   * dumpAst of both trees must match — catches a field the WRITER never
    //     writes, which the byte check alone cannot see.
    // Neither is redundant. This is the tool to run over a corpus after touching
    // Ast.h; the precompiled-module cache is only as trustworthy as it.
    if (mode == Mode::AstRoundtrip) {
        if (!haveSrc) { std::cerr << "Usage: rakupp --ast-roundtrip FILE\n"; return 4; }
        Program prog;
        try {
            Lexer lexer(src);
            lexer.tolerant_ = true;
            Parser parser(lexer.tokenize());
            parser.src_ = &src;
            parser.libPaths_ = effectiveSearchPath(libPaths);
            prog = parser.parseProgram();
        } catch (const ParseError& e) {
            std::cerr << "PARSE " << fileName << ": " << e.what() << "\n";
            return 3; // not a serializer failure — the file does not parse at all
        }
        try {
            std::string blob = serializeAst(prog);
            Program back;
            deserializeAst(blob, back);
            std::string blob2 = serializeAst(back);
            if (blob != blob2) {
                std::cerr << "ROUNDTRIP-BYTES " << fileName << " (" << blob.size()
                          << " vs " << blob2.size() << ")\n";
                return 1;
            }
            std::ostringstream d1, d2;
            dumpAst(prog, d1); dumpAst(back, d2);
            if (d1.str() != d2.str()) { std::cerr << "ROUNDTRIP-DUMP " << fileName << "\n"; return 1; }
            if (!g_quiet) std::cout << "ok " << fileName << "  (" << blob.size() << " bytes)\n";
        } catch (const AstSerialError& e) {
            std::cerr << "SERIAL " << fileName << ": " << e.msg << "\n";
            return 1;
        }
        return 0;
    }

    // --precomp-info / --precomp-clean : the parsed-module cache. Entries are keyed
    // by SOURCE CONTENT, so a stale one can never be served — but an edited module
    // orphans its old entry, and those want a way out that is not "know the path".
    // --precomp-modules=on|off / --precomp-files=on|off : persist a switch.
    // Both default off: rakupp does not write to a user's disk unasked. They are
    // separate switches because they earn their keep very differently — caching a
    // module tree is a clear win, caching a small script's own parse is a wash —
    // so `modules` is the one likely to become a default later. See
    // docs/guide/CACHING.md for the measurements.
    if (mode == Mode::PrecompSetting) {
        const std::string& key = precompKey, & val = precompVal;
        bool on = (val == "on" || val == "1" || val == "true" || val == "yes");
        if (!on && !(val == "off" || val == "0" || val == "false" || val == "no")) {
            std::cerr << "Usage: rakupp --" << key << "=on|off\n";
            return 4;
        }
        if (!precompSetSetting(key, on)) {
            std::cerr << "Cannot write " << precompConfigPath() << "\n";
            return 5;
        }
        if (!g_quiet)
            std::cout << key << " = " << (on ? "on" : "off")
                      << "   (saved in " << precompConfigPath() << ")\n";
        return 0;
    }
    if (mode == Mode::JitInfo || mode == Mode::JitClean) {
        if (mode == Mode::JitInfo) { rakupp::jit::info(); return 0; }
        std::string dir = rakupp::jit::cacheDir();
        auto [n, bytes] = rakupp::jit::clean();
        if (!g_quiet)
            std::cout << "removed " << n << " file" << (n == 1 ? "" : "s")
                      << " (" << (bytes + 1023) / 1024 << " KB) from " << dir << "\n";
        return 0;
    }
    if (mode == Mode::PrecompInfo || mode == Mode::PrecompClean) {
        std::string dir = precompCacheDir();
        if (dir.empty()) {
            std::cout << "precompiled-parse caching unavailable: no HOME, so there is "
                         "nowhere to put a cache\n";
            return 0;
        }
        if (mode == Mode::PrecompClean) {
            auto [n, bytes] = precompCacheClear();
            if (!g_quiet)
                std::cout << "removed " << n << " entr" << (n == 1 ? "y" : "ies")
                          << " (" << (bytes + 1023) / 1024 << " KB) from " << dir << "\n";
            return 0;
        }
        auto entries = precompCacheList();
        unsigned long long bytes = 0, stale = 0, orphaned = 0;
        size_t nStale = 0, nOrphan = 0;
        for (auto& e : entries) {
            bytes += e.bytes;
            if (e.orphan)       { nOrphan++; orphaned += e.bytes; }
            else if (!e.usable) { nStale++;  stale    += e.bytes; }
        }
        std::cout << dir << "\n"
                  << "  modules: " << (precompModulesOn() ? "on " : "off")
                  << "  (" << precompModulesSource() << ")\n"
                  << "  files:   " << (precompFilesOn() ? "on " : "off")
                  << "  (" << precompFilesSource() << ")\n"
                  << "  config:  " << precompConfigPath() << "\n\n";
        if (entries.empty()) std::cout << "empty\n";
        for (auto& e : entries)
            std::cout << (e.orphan ? "  x " : e.usable ? "    " : "  ! ") << e.source
                      << "  (" << (e.bytes + 1023) / 1024 << " KB)\n";
        std::cout << "\n" << entries.size() << " entr" << (entries.size() == 1 ? "y" : "ies")
                  << ", " << (bytes + 1023) / 1024 << " KB\n";
        if (nStale)
            std::cout << nStale << " marked ! " << (nStale == 1 ? "is" : "are") << " stale ("
                      << (stale + 1023) / 1024 << " KB): built by another rakupp, or the source "
                         "has changed since. Each is rewritten in place on next use.\n";
        if (nOrphan)
            std::cout << nOrphan << " marked x " << (nOrphan == 1 ? "is" : "are") << " orphaned ("
                      << (orphaned + 1023) / 1024 << " KB): the source file is gone, so "
                      << (nOrphan == 1 ? "it is" : "they are")
                      << " never read or rewritten again. rakupp drops them as it goes; "
                         "--precomp-clean removes them now.\n";
        // NOT "one entry per source file": an entry's identity is (source, search
        // path), so a file reached through two different -I sets is two parses and
        // two entries. The old wording contradicted the rule three lines of
        // docs/guide/CACHING.md later, and hid a real reason a cache looks large.
        std::cout << "(one entry per source file and search path; --precomp-clean empties it)\n";
        return 0;
    }

    // -c : syntax check only (like Rakudo's -c) — parse, report, never execute
    // (--target=parse is the Rakudo-compatible alias)
    if (mode == Mode::Check) {
        if (!haveSrc) { std::cerr << "Usage: rakupp -c (FILE | -e CODE)\n"; return 4; }
        Program prog;
        try {
            Lexer lexer(src);
            lexer.tolerant_ = true;
            auto toks = lexer.tokenize();
            applyL10N(src, toks, effectiveSearchPath(libPaths));
            Parser parser(std::move(toks));
            parser.libPaths_ = effectiveSearchPath(libPaths);
            parser.srcFile_ = fileName;
            parser.src_ = &src;
            prog = parser.parseProgram();
            // `CATCH { when X::Y {} }`, as a run refuses it (an interpreter answers what names resolve)
            if (!parser.gobbleSites_.empty() && !parser.importsTypes()) {
                Interpreter ci;
                ci.refuseGobbledBlocks(parser.gobbleSites_, prog, /*needOuter=*/false);
            }
        } catch (const ParseError& e) {
            if (jsonOut) { printJsonFindings({jsonFinding(fileName, e.line, "error", "parse-error", e.what())}); return 2; }
            reportParseErrorIn(e, src, fileName);
            return 2;
        }
        // Syntax is only half of "does this compile": an undeclared variable is
        // a compile error too, and -c reporting OK for a file that dies on its
        // third line was the other half of issue #32.
        if (declCheckEnabled()) {
            auto us = findUndeclaredVars(prog, src, effectiveSearchPath(libPaths));
            if (!us.empty()) {
                if (!jsonOut) return reportUndeclaredVars(us, fileName, src);
                std::vector<std::string> items;
                for (auto& u : us)
                    items.push_back(jsonFinding(fileName, u.line, "error", "undeclared-variable",
                                                "Variable '" + u.name + "' is not declared"));
                printJsonFindings(items);
                return 1;   // the exit code reportUndeclaredVars answers
            }
        }
        // …and so is a routine nothing declares (issue #264)
        if (refusesUndeclaredRoutines(prog, fileName, jsonOut)) return 1;
        // …and so is a call that can never bind (Rakudo's "will never work")
        auto dc = doomedCallsOf(prog, effectiveSearchPath(libPaths));
        if (!dc.empty()) {
            if (!jsonOut) return reportDoomedCalls(dc, fileName, src);
            std::vector<std::string> items;
            for (auto& d : dc) items.push_back(jsonFinding(fileName, d.line, "error", callRule(d), d.message()));
            printJsonFindings(items);
            return 1;
        }
        if (jsonOut) { std::cout << "[]\n"; return 0; }  // the empty list IS the verdict
        if (!g_quiet) std::cout << "Syntax OK\n";   // -q: the exit code is the verdict
        return 0;
    }

    // --lint : static analysis only — parse, analyse, report; never execute.
    // Prints `FILE:LINE: error|warning|note: message [rule]`. Exits 2 if the
    // file will not compile (a parse error, an undeclared variable, or a call
    // that can never bind), 1 if
    // there were only warnings, 0 for notes or nothing.
    if (mode == Mode::Lint) {
        if (!haveSrc) { std::cerr << "Usage: rakupp --lint (FILE | -e CODE) [-q]\n"; return 4; }
        Program prog;
        try {
            Lexer lexer(src);
            lexer.tolerant_ = true;
            auto toks = lexer.tokenize();
            applyL10N(src, toks, effectiveSearchPath(libPaths));
            Parser parser(std::move(toks));
            parser.libPaths_ = effectiveSearchPath(libPaths);
            parser.srcFile_ = fileName;
            parser.src_ = &src;
            prog = parser.parseProgram();
        } catch (const ParseError& e) {
            if (jsonOut) { printJsonFindings({jsonFinding(fileName, e.line, "error", "parse-error", e.what())}); return 2; }
            reportParseErrorIn(e, src, fileName);
            return 2;
        }
        auto findings = lintProgram(prog);
        // The linter only advises, so on its own it would report "no issues" for
        // a file the compiler refuses outright — which is worse than saying
        // nothing. The undeclared-variable check joins it as an ERROR, the one
        // severity here that means the program will not run.
        if (declCheckEnabled())
            for (auto& u : findUndeclaredVars(prog, src, effectiveSearchPath(libPaths)))
                findings.push_back({u.line, 'E', "undeclared-variable",
                                    "'" + u.name + "' is not declared"});
        addUndeclaredRoutineFindings(prog, fileName, src, findings);   // …and so does a routine nothing declares (#264)
        // A call that can never bind is the compiler's refusal too. A multi's
        // candidate list goes on the same line, as the finding format needs.
        for (auto& d : doomedCallsOf(prog, effectiveSearchPath(libPaths))) {
            std::string msg = d.message();
            for (size_t p; (p = msg.find("\n    ")) != std::string::npos; )
                msg.replace(p, 5, msg[p - 1] == ':' ? " " : ", ");
            findings.push_back({d.line, 'E', callRule(d), msg});
        }
        std::stable_sort(findings.begin(), findings.end(),
                         [](const LintFinding& a, const LintFinding& b) {
                             if (a.line != b.line) return a.line < b.line;
                             return a.rule < b.rule;
                         });
        int errs = 0, warns = 0, notes = 0;
        std::vector<std::string> jsonItems;
        for (auto& f : findings) {
            (f.severity == 'E' ? errs : f.severity == 'W' ? warns : notes)++;
            const char* sev = f.severity == 'E' ? "error" : f.severity == 'W' ? "warning" : "note";
            if (jsonOut) { jsonItems.push_back(jsonFinding(fileName, f.line, sev, f.rule, f.message)); continue; }
            std::cout << fileName << ":" << f.line << ": " << sev << ": " << f.message << " [" << f.rule << "]\n";
        }
        if (jsonOut) printJsonFindings(jsonItems);
        if (!quiet) {
            if (findings.empty()) std::cerr << "rakupp --lint: no issues found in " << fileName << "\n";
            else {
                std::cerr << "rakupp --lint: ";
                if (errs) std::cerr << errs << " error" << (errs == 1 ? "" : "s") << ", ";
                std::cerr << warns << " warning" << (warns == 1 ? "" : "s") << ", "
                          << notes << " note" << (notes == 1 ? "" : "s")
                          << " in " << fileName << "\n";
            }
        }
        return errs ? 2 : warns ? 1 : 0;
    }

    // --target=js : transpile to JavaScript (TRANSPILE-PLAN.md)
    if (mode == Mode::Js) {
        if (g_jsRuntimeOnly) {   // --target=js --runtime [-o rakupp-rt.js]: the sidecar alone, for a program written to stdout
            if (outPath.empty()) { std::cout << jsRuntimeModule(); return 0; }
            std::ofstream f = openOut(outPath); if (!f) { std::cerr << "Cannot write " << outPath << "\n"; return 5; }
            f << jsRuntimeModule();
            if (!g_quiet) std::cerr << "Wrote the JavaScript runtime -> " << outPath << "\n";
            return 0;
        }
        if (!haveSrc) { std::cerr << "Usage: rakupp --target=js (FILE | -e CODE) [-o OUT.js] [--standalone | --module] [--verify] [--fallback=wasm]\n       rakupp --target=js --runtime [-o rakupp-rt.js]\n"; return 4; }
        return compileJs(src, fileName, outPath, exePath, libPaths);
    }
    if ((mode == Mode::Arduino || mode == Mode::MicroBit) && !haveSrc) { std::cerr << "Usage: rakupp --target=" << (mode == Mode::Arduino ? "arduino" : "microbit") << " [--sim] (FILE | -e CODE) [-o OUT]\n"; return 4; }
    if (mode == Mode::Arduino || mode == Mode::MicroBit) return compileBoard(mode == Mode::MicroBit, src, fileName, outPath, libPaths);

    // --cpp : print the C++ that `--exe` would transpile the program to (to stdout)
    if (mode == Mode::Cpp) {
        if (!haveSrc) { std::cerr << "Usage: rakupp --cpp (FILE | -e CODE) [-O]\n"; return 4; }
        if (int rc = declCheckGate(src, fileName, effectiveSearchPath(libPaths)); rc >= 0) return rc;
        try {
            Lexer lexer(src);
            lexer.tolerant_ = true;
            Parser parser(lexer.tokenize());
            parser.src_ = &src;
            parser.libPaths_ = effectiveSearchPath(libPaths);
            parser.srcFile_ = fileName;
            parser.src_ = &src;
            Program prog = parser.parseProgram();
            // same module scan as --exe, so what this prints is what --exe compiles
            std::set<std::string> moduleExports;
            collectModuleGraph(prog, parser.libPaths_, &moduleExports);
            std::string cpp = transpileToCpp(prog, optimize, absPath(fileName), moduleExports, src);
            if (outPath.empty()) std::cout << cpp;
            else {
                std::ofstream out(outPath, std::ios::binary);
                if (!out) { std::cerr << "rakupp: cannot write " << outPath << "\n"; return 4; }
                out << cpp;
            }
        } catch (const ParseError& e) {
            std::cerr << "===SORRY!=== Parse error at line " << e.line << ": " << e.what() << "\n";
            return 2;
        } catch (const CodegenError& e) {
            // a construct outside the native subset: `--exe` would fall back to AOT
            std::cerr << "note: " << e.msg << " — not natively compilable; --exe would fall back to AOT (--aot)\n";
            return 5;
        }
        return 0;
    }

    // --bundle : embed program source + runtime interpreter (parses at run time)
    // --aot    : parse ahead of time, embed the AST, interpret it (no run-time parse)
    // --exe    : native transpilation to C++ (no interpreter inside)
    //   each: (FILE | -e CODE) [-o OUT] — and -I matters at COMPILE time here:
    //   it is how the bundler finds the modules to embed, so a binary built
    //   with -I needs nothing at run time.
    if (isCompileMode(mode)) {
        if (!haveSrc) { std::cerr << "Usage: rakupp " << modeTok << " (FILE | -e CODE) [-o OUT] [-I dir] [-O[level]]\n"; return 4; }
        g_depsProgram = fileName;   // the `installed … for` lines of a compile-time fetch
        // The P5 directives ride the compile modes: `list`/`why:` analyse and
        // stop (no compile); `verify` compiles twice and emits only on proof.
        if (g_slim.directive == SlimDirective::List || g_slim.directive == SlimDirective::Why) {
            const char* note = mode == Mode::Exe ? "--exe"
                : mode == Mode::Aot ? "--aot keeps every feature; shown as --exe would decide"
                : "--bundle keeps every feature; shown as --exe would decide";
            return slimExplain(src, fileName, exePath, libPaths, note);
        }
        if (g_slim.directive == SlimDirective::Verify)
            return slimVerify(mode == Mode::Exe ? 'x' : mode == Mode::Aot ? 'a' : 'b',
                              src, fileName, outPath, exePath, optimize, ccOpt, libPaths);
        if (int rc = buildGate(src, fileName, libPaths); rc >= 0) return rc;
        if (mode == Mode::Exe) return compileNative(src, fileName, outPath, exePath, optimize, ccOpt, libPaths);
        if (mode == Mode::Aot) return compileAotAst(src, fileName, outPath, exePath, libPaths);
        return compileToExe(src, fileName, outPath, exePath, libPaths); // --bundle
    }

    // ---- run (the default mode) --------------------------------------------
    if (!haveSrc) {
        if (rakupp::stdinIsTerminal() || rakupp::replForced()) {
            // Bare `rakupp` at a terminal: an interactive session. -M/-m
            // reaches it the same way it reaches a program, as a `use` run
            // before the first prompt — there is no `src` here to join it onto.
            return rakupp::rakuppRepl(exePath, libPaths, g_quiet, preloadModules);
        }
        // Bare `rakupp` with stdin redirected — `echo … | rakupp`, `rakupp < f.raku`
        // — is a whole program arriving on stdin, exactly as before. Its name
        // is `-`, as under Rakudo ($*PROGRAM-NAME, $?FILE, `at - line N`).
        std::ostringstream ss;
        ss << std::cin.rdbuf();
        src = ss.str();
        fileName = "-";
    }
    if (optN || optP) { // wrap the program in a record loop (files in @*ARGS, else $*IN)
        // emit a string as a double-quoted Raku literal with per-char escaping
        // (control chars as \x[..] — a raw NUL would truncate the generated source)
        auto rakuDq = [](const std::string& s) {
            std::string lit;
            for (unsigned char c : s) {
                if (c == '"' || c == '\\' || c == '$' || c == '@' || c == '{' || c == '}') { lit += '\\'; lit += (char)c; }
                else if (c < 0x20) { char b[16]; snprintf(b, sizeof b, "\\x[%02x]", c); lit += b; }
                else lit += (char)c;
            }
            return lit;
        };
        // -a: @F, split by .words or the -F separator, declared before the body;
        // the /…/ separator form is spliced as Raku regex text.
        std::string pre;
        if (optA) {
            if (!haveF) pre = "my @F = .words; ";
            else if (fieldSepRegex) pre = "my @F = $_.split(/" + fieldSep + "/); ";
            else pre = "my @F = $_.split(\"" + rakuDq(fieldSep) + "\"); ";
        }
        if (optI) {
            // -i[.ext]: edit the argument files in place. Per file: run the body
            // with $*OUT rebound to a temp file in the same directory, preserve
            // the mode, rename the original to its backup (if an extension was
            // given), then the temp over the original. A file that cannot be
            // opened is reported and skipped, and the exit code says so —
            // unlike perl, which exits 0 (deliberate, per the plan).
            // ($__mode round-trips via parse-base(8): .IO.mode is an octal
            // STRING here, and chmod("0755") would read it as decimal.)
            if (progArgs.empty()) {
                std::cerr << "-i requires file arguments to edit in place\n";
                return 1;
            }
            std::string inner;
            if (recMode == 0777)
                inner = "my $_ = $__f.IO.slurp;\n" + pre + src + "\n" + (optP ? "print $_;\n" : "");
            else
                inner = "for $__f.IO.lines -> $_ is copy {\n" + pre + src + "\n"
                      + (optP ? "$_.say;\n" : "") + "}\n";
            std::string bak;
            if (!backupExt.empty())
                bak = "rename($__f, $__f ~ \"" + rakuDq(backupExt) + "\");\n";
            src = "my $__bad = 0;\n"
                  "for @*ARGS -> $__f {\n"
                  "if !$__f.IO.e { note \"Can't open $__f: No such file or directory.\"; $__bad = 1; next; }\n"
                  "if !$__f.IO.r { note \"Can't open $__f: Permission denied.\"; $__bad = 1; next; }\n"
                  "my $__mode = $__f.IO.mode;\n"
                  "my $__tmp = $__f ~ \".\" ~ $*PID ~ \".rakupp-tmp\";\n"
                  "my $__out = open($__tmp, :w);\n"
                  "my $*ARGV = $__f;\n"
                  "{\n"
                  "my $*OUT = $__out;\n"
                  + inner +
                  "}\n"
                  "$__out.close;\n"
                  "try $__tmp.IO.chmod($__mode.parse-base(8));\n"
                  + bak +
                  "rename($__tmp, $__f);\n"
                  "}\n"
                  "exit(1) if $__bad;\n";
        }
        else if (recMode == 0777) {
            // slurp mode: the body runs once per FILE with the whole file in $_;
            // -p prints the record raw (no appended newline), as perl does
            src = "my @__files = @*ARGS.elems ?? @*ARGS !! ['-'];\n"
                  "for @__files -> $__f {\n"
                  "my $_ = $__f eq '-' ?? $*IN.slurp !! $__f.IO.slurp;\n"
                  + pre + src + "\n" + (optP ? "print $_;\n" : "") + "}\n";
        }
        else if (recMode == 0) {
            // NUL-separated records (the `find -print0` partner). Records arrive
            // CHOMPED — the same Raku-side choice -n already makes for lines —
            // and -p re-appends the NUL so pipelines round-trip.
            src = "my $__all = @*ARGS.elems ?? @*ARGS.map(*.IO.slurp).join !! $*IN.slurp;\n"
                  "my @__recs = $__all.split(\"\\0\");\n"
                  "@__recs.pop if @__recs && @__recs[*-1] eq '';\n"
                  "for @__recs -> $_ is copy {\n"
                  + pre + src + "\n" + (optP ? "print $_ ~ \"\\0\";\n" : "") + "}\n";
        }
        else {
            src = "for lines() -> $_ is copy {\n"
                  + pre + src + "\n" + (optP ? "$_.say;\n" : "") + "}\n";
        }
    }
    if (!usePrefix.empty()) { src = usePrefix + src; rakupp::g_preludeCols = (int)usePrefix.size(); } // -M: outside the -n/-p loop
    // --jit: hand the JIT the same compiler and headers `--exe` uses. Only a
    // RUN reaches here, which is the whole of where the flag means anything —
    // the compile modes and the source tools returned long before this point.
    if (g_jitAsked && g_jitOpt.on) {
        // The CLI is what owns the Cxx backend: Codegen.cpp is linked HERE, not
        // into rakupp_rt, so no `--exe` binary carries the 663 KB transpiler it
        // could never call (Jit.h says why). Installing the pointer is what
        // makes `--jit` work, and leaving it null is what makes a generated
        // binary refuse the backend cleanly.
        rakupp::jit::g_emitKernel = &rakupp::emitJitKernel;
        if (g_jitOpt.backend == rakupp::jit::Backend::Cnp) {
            // Nothing to find: the stencils are already in this binary.
            rakupp::jit::configure(g_jitOpt, std::string(), std::string(), exePath);
        } else {
            std::string jlib, jinc;
            if (!findRuntime(exePath, jlib, jinc)) jinc.clear();
            rakupp::jit::configure(g_jitOpt, jinc.empty() ? std::string() : nativeCxx(jlib),
                                   jinc, exePath);
        }
    }
    if (replAfter) {
        // python -i: the program runs in the session's own interpreter, and the
        // prompt opens on whatever it left behind (see Repl.cpp)
        int rc = rakupp::rakuppReplAfter(exePath, libPaths, g_quiet, src, fileName, std::move(progArgs));
        rakupp::prof::report();
        return rc;
    }
    int rc = rakuppRunBigStack(src, std::move(progArgs), fileName, exePath, libPaths);
    rakupp::prof::report(); // no-op unless --profile was given
    rakupp::jit::report();  // no-op unless --jit=stats was given
    return rc;
}
