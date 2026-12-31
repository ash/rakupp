#pragma once
#include "ModuleScan.h"
#include "Ast.h"
#include <memory>
#include "Token.h"
#include "Slang.h"
#include <stdexcept>
#include <vector>
#include <set>
#include <map>

namespace rakupp {

struct ParseError : std::runtime_error {
    int line;
    std::string exType; // typed compile diagnostic (X::Parameter::Twigil, …); "" = generic
    std::vector<std::pair<std::string, std::string>> exAttrs;
    // The parse died ON the end-of-input token, i.e. the source ran out rather
    // than said something wrong — `sub f {` with no `}`. Only the REPL reads it,
    // to tell "give me a continuation line" from "this is a syntax error".
    bool atEof = false;
    // The text of the token the parse died on, when Parser::error raised it;
    // "" otherwise. The language server underlines it on `line`.
    std::string got;
    // The file the error is in, when that is NOT the program being run — a
    // module that failed to compile during `use`. "" = the main source. The
    // excerpt and the `at FILE:LINE` under the header read it; without it they
    // quoted the loading script's line of the same number.
    std::string file;
    int col = 0;   // the 1-based BYTE column on `line` the excerpt puts a `^` under; 0 = none
    ParseError(const std::string& msg, int line) : std::runtime_error(msg), line(line) {}
    ParseError(const std::string& msg, int line, bool atEof)
        : std::runtime_error(msg), line(line), atEof(atEof) {}
    ParseError(const std::string& msg, int line, std::string type,
               std::vector<std::pair<std::string, std::string>> attrs)
        : std::runtime_error(msg), line(line), exType(std::move(type)), exAttrs(std::move(attrs)) {}
};

struct Expr;
struct ChainExpr;
void refuseConstantBind(const Expr* lhs, int line);   // ParserInterp.cpp: `0 := 1` is a compile-time X::Bind
// ParserInterp.cpp: the chain a negated comparison joins (`a < b !after c`)
std::unique_ptr<ChainExpr> chainToExtend(std::unique_ptr<Expr> lhs, bool compare);

// Module SOURCES compiled into a binary. `--bundle` parses the main program at
// run time, and that parse has to scan each `use`d module for the operators it
// declares — otherwise a program using an imported operator does not parse once
// the module tree is gone. Registered at startup by generated code; read-only
// afterwards. (`--exe`/`--aot` parse at BUILD time and never need this.)
void escapeCodepointCheck(long cp, int line);   // a string escape's codepoint, or a ParseError (ParserWordPairs.cpp)
void rakuppRegisterModuleSource(const std::string& name, const char* src, size_t len);
const std::string* rakuppEmbeddedModuleSource(const std::string& name);
// The engine's SHADOW modules (rakulib/: NativeHelpers::Blob, ::CStruct,
// ::Pointer), compiled into the CLI by cmake/EmbedTools.cmake. Registered,
// they answer their names ahead of every search path and store — an installed
// rakupp has no rakulib/ beside it, and without them the ecosystem originals
// (which read MoarVM's memory layout) were loaded instead (#118). The module
// graph `--exe` collects resolves them the same way, so a compiled program
// carries the shadow too. Unregistered (an embedder of librakupp), the
// binary-relative rakulib/ still serves.
// pathOut is the name the module answers to as $?FILE and in backtraces:
// `rakupp:rakulib/NativeHelpers/Blob.rakumod`, which no disk path can be.
void rakuppRegisterShadowModule(const std::string& name, const char* src, size_t len);
// A module the binary carries as a LAST resort: found only when no search path
// and no store provides the name (a shadow is the opposite — found first).
void rakuppRegisterBundledModule(const std::string& name, const char* src, size_t len);
bool rakuppBundledModule(const std::string& name, std::string& pathOut, std::string& srcOut);
bool rakuppShadowModule(const std::string& name, std::string& pathOut, std::string& srcOut);
// The rakulib/ beside the running rakupp (Interpreter.cpp), for both search paths.
std::vector<std::string> rakuppExeRakulibDirs();
// Resolve a module's SOURCE exactly as the loader does — the lib search path
// first, then the installed CompUnit repositories. Defined in Interpreter.cpp;
// the parser needs it to scan a `use`d module for operators and for the
// sigilless constants it exports.
// sixE: from 6.e the `.pm` extension is no longer looked for.
// DATA-PLAN P6: true when this engine answers `use <name>` from its own
// builtins, so the module is never loaded and scanning it is wasted work.
bool rakuppCompilerAnswersModule(const std::string& name);
// The names such a `use` provides, for the declaration checker.
void rakuppCompilerAnsweredNames(const std::string& module, std::set<std::string>& out);
// An installed distribution newer than the engine's interface for that name,
// which `use` loads instead (collectModuleGraph embeds it).
bool rakuppNewerDistInstalled(const std::string& name, const std::vector<std::string>& searchPath);
// Does an answered `use` of `module` with these imports hand out the json
// codecs, whose fallback (JSON::Native::Raku) a compiled binary must carry?
bool rakuppAnsweredUseHandsOutJson(const std::string& module, const std::vector<std::string>& importArgs);
// Is this module in a plain DIRECTORY on the search path (a `-I` or `use lib`
// entry)? Deliberately not a store lookup: an explicit path beats the
// compiler's own answer, an installed copy does not.
bool moduleFileOnPath(const std::string& module,
                      const std::vector<std::string>& paths, bool sixE);

bool rakuppFindModuleSource(const std::string& name,
                            const std::vector<std::string>& searchPath,
                            std::string& pathOut, std::string& srcOut, bool sixE);
// SLANG-PLAN §A: run the slang module `module` verbatim in a scratch Interpreter
// with a compile-time `$*LANG`, and answer what it registered as seams and
// modes. Null with `err` set when the module registered a production rakupp
// cannot apply, or failed to load. Defined beside the L10N slang in
// MethodCallPart3.cpp.
std::shared_ptr<SlangSeams> rakuppActivateSlang(const std::string& module,
                                                const std::vector<std::string>& libPaths,
                                                std::string& err);

// #297: the member names of a computed enum value list, `expr` evaluated in a
// scratch Interpreter after `prelude` (the constants it names; MethodCallPart3.cpp);
// false when it does not evaluate.
bool rakuppFoldEnumKeys(const std::string& prelude, const std::string& expr, std::vector<std::string>& keys);

// The language revision a version pragma names (`use v6.c`, `use v6d`,
// `use v6.e.PREVIEW`, `use v6e.PREVIEW`): 0 = 6.c, 1 = 6.d, 2 = 6.e and later.
// The dot is optional, as in Rakudo. A BARE `use v6` asks for "some Raku 6",
// which is the current default revision — 6.d — not the newest one known.
void checkLangVersion(const std::string& version, int line);   // a revision Rakudo has a compiler for (ParserPackages.cpp)
inline int langRevOfPragma(const std::string& module) {
    size_t k = module.find('6');
    if (k == std::string::npos || k + 1 >= module.size()) return 1;
    size_t j = k + 1;
    if (module[j] == '.') j++;
    if (j >= module.size()) return 1;
    const char letter = module[j];
    return letter == 'c' ? 0 : letter == 'd' ? 1 : 2;
}

// The width of the `use M; ` text main.cpp puts at the front of a program's
// first line for each -M/-m module (0 when none). A version pragma must be the
// unit's very first statement, and those injected statements do not count.
extern int g_preludeCols;

// Where a colonpair starting at s[i] ends in a quote-protected word list, or
// npos when none starts there (ParserWordPairs.cpp).
size_t colonPairEnd(const std::string& s, size_t i);

class Parser {
public:
    explicit Parser(std::vector<Token> toks);
    Program parseProgram();
    // same-scope dup subs/types. `unitScope` also demands that every package
    // STUBBED here was defined: a stub is a promise to the compilation unit, not
    // to the block it was written in, so only the unit may hold anyone to it.
    void checkRedeclarations(const std::vector<StmtPtr>& stmts, bool unitScope = false);
    ExprPtr parseExpressionPublic() { return parseExpression(); }
    // Module search path, for finding the operators a `use`d module declares —
    // filled by the runtime from -I/RAKULIB before parsing. See scanModuleOps.
    std::vector<std::string> libPaths_ = defaultCwdLibPaths();
    // Path of the file being parsed, so `use lib $?FILE.IO.parent.add('lib')`
    // can name a directory while the parse is still running. "" / "-e" = none.
    std::string srcFile_;
    // SLANG-PLAN §A: the unit's source, so a `use Slang::X` can re-lex the rest
    // of it through the slang's seams; and the seams, once one is armed.
    const std::string* src_ = nullptr;
    std::shared_ptr<SlangSeams> slang_;
    // pre-declare a user-defined operator (so EVAL'd code can parse custom infixes)
    void declareKnownSub(const std::string& n) { declaredSubNames_.insert(n); }
    void unmarkSigillessContainer(Assign* a); // an outer routine an EVAL sees
    void declareUserOp(const std::string& kind, const std::string& name) {
        if (kind == "infix") userInfix_[name] = 120 /*BP_ADD default*/;
        else if (kind == "infix-non") userInfixNon_.insert(name);
        else if (kind == "prefix") userPrefix_.insert(name);
        else if (kind == "postfix") userPostfix_.insert(name);
        // a bracketing pair is spelled "OPEN CLOSE" (`&circumfix:<⌊ ⌋>`)
        else if (kind == "circumfix" || kind == "postcircumfix") {
            size_t sp = name.find(' ');
            if (sp == std::string::npos || sp == 0 || sp + 1 >= name.size()) return;
            (kind == "circumfix" ? userCircumfix_ : userPostcircumfix_)[name.substr(0, sp)] = name.substr(sp + 1);
        }
    }

    // …with the precedence and associativity its declaration gave it: `prec` as
    // `.prec` answers it (`t@=` is tighter than `+`), `assoc` the word an `is
    // assoc` said or "", `own` for a `sub` that gave a built-in spelling traits.
    void seedUserOp(const std::string& kind, const std::string& name, const std::string& prec, const std::string& assoc, bool own);

    // The parse is done and the tokens are no longer read: a Parser kept
    // alive for the run (Runtime's) held them all — a 150k-line program sat at
    // 1,108 MB resident while it ran, and at 873 MB once they were let go.
    void releaseTokens() { std::vector<Token>().swap(toks_); pos_ = 0; }
private:
    std::vector<Token> toks_;
public:
    std::map<int, std::string> declPod_; // `#= text` by line (from the Lexer)
    std::map<int, std::string> leadPod_; // `#| text` by line (from the Lexer)
    // `#=` lines already claimed by a PARAMETER (a multi-line signature puts
    // param docs on the lines just below the declaration line, which is where
    // the routine's own trailing-doc probe looks — the docs of `sub MAIN(\n
    // Str :$foo, #= …` used to double as the routine's `-- …` usage suffix;
    // issue #17)
    std::set<int> claimedPodLines_;
    // the `#=` lines of their own right under `line`, above `closeLine`, that
    // no parameter claims, joined with a space and marked claimed: a
    // parameter's trailing comment over two lines is one text
    std::string podRunBelow(int line, int closeLine, const std::vector<std::pair<size_t, int>>& claims) {
        std::string out;
        for (int L = line + 1; L < closeLine && declPod_.count(L) && !declPod_.count(-L) && !claimedPodLines_.count(L); L++) {
            bool other = false;
            for (auto& o : claims) if (o.second == L) other = true;
            if (other) break;
            out = joinPod(out, declPod_.at(L));
            claimedPodLines_.insert(L);
        }
        return out;
    }
    static std::string joinPod(const std::string& a, const std::string& b) {
        return a.empty() ? b : b.empty() ? a : a + " " + b;
    }
    // join the run of #= lines starting AT or just below `line`, "" if none;
    // a line a parameter owns ends the run without contributing
    std::string trailingPodFor(int line) const {
        std::string out;
        for (int l : {line, line + 1}) {
            if (!out.empty()) break;
            for (int k = l; ; k++) {
                auto it = declPod_.find(k);
                if (it == declPod_.end() || claimedPodLines_.count(k)) break;
                // a continuation line must be comment-only (the lexer marks a
                // `#=` with code before it under -line); so must a doc on the
                // line BELOW the declaration
                if ((k > line) && declPod_.count(-k)) break;
                if (it->second.empty()) continue;   // (a bare `#=` line adds nothing)
                out = out.empty() ? it->second : out + " " + it->second;
            }
        }
        return out;
    }
    // a block / anonymous routine term's `#=`, on the line its closing brace
    // is on or alone on the next (a `#|` above it was taken when it opened)
    void attachTrailingPod(BlockExpr& be) {
        if (pos_ == 0) return;
        std::string trail = trailingPodFor(toks_[pos_ - 1].line);
        if (trail.empty()) return;
        be.podTrail = trail;
        be.pod = be.pod.empty() ? trail : be.pod + "\n" + trail;
    }
    // the `#=` doc of the declaration whose keyword is token `declTok` — none
    // when another declaration starts later on its line: a trailing doc is
    // the LAST declaration's, so `has $.a; has $.b; #= x` documents $.b
    // alone. (Legacy Rakudo gives it to the FIRST of several routines on a
    // line; RakuAST, and roast's todo'd "trailing attaches to last", to the
    // last.)
    std::string trailingPodAt(size_t declTok) const {
        const int line = toks_[declTok].line;
        for (size_t k = declTok + 1; k < toks_.size() && toks_[k].line == line; k++) {
            if (!isDeclWordAt(k)) continue;
            const size_t s = declStartTok(k); // …starting a statement of its own
            if (s <= declTok) continue;       // (`multi` of `multi sub` is its own)
            if (toks_[s - 1].kind == Tok::Semicolon || toks_[s - 1].kind == Tok::LBrace ||
                toks_[s - 1].kind == Tok::RBrace)
                return std::string();
        }
        return trailingPodFor(line);
    }
    // A routine's or package's body has just closed (its `}` is the token
    // before pos_): the `#=` docs after the brace are the declaration's too,
    // as Rakudo's leave-block-body makes them — on the brace's line, then
    // alone on the lines below it: a routine's up to the next code, blank
    // lines and plain comments between, a package's the run just below —
    // joined to its trailing doc by a space. On the declaration's own line
    // trailingPodAt took them already; a body that encloses it closing, or
    // another declaration starting, later on the brace's line takes them there.
    void addBodyTrailingPod(std::string& pod, std::string& trail, int declLine, bool routine) const {
        if (pos_ == 0 || toks_[pos_ - 1].kind != Tok::RBrace) return;
        const int line = toks_[pos_ - 1].line;
        if (line == declLine && !trail.empty()) return;
        size_t j = pos_;
        for (; j < toks_.size() && toks_[j].line == line && toks_[j].kind != Tok::End; j++)
            if (toks_[j].kind == Tok::RBrace || isDeclWordAt(j)) return;
        const bool last = j >= toks_.size() || toks_[j].kind == Tok::End;
        std::string out = routine ? std::string() : trailingPodFor(line);
        for (auto it = declPod_.lower_bound(line); routine && it != declPod_.end(); ++it) {
            if (!last && it->first >= toks_[j].line) break;
            if (claimedPodLines_.count(it->first) || it->second.empty()) continue;
            out = out.empty() ? it->second : out + " " + it->second;
        }
        if (out.empty()) return;
        pod = pod.empty() ? out : trail.empty() ? pod + "\n" + out : pod + " " + out;
        trail = trail.empty() ? out : trail + " " + out;
    }
    // A `#|` doc waits for the NEXT declaration, however far below: blank
    // lines, plain comments and code that declares nothing (`say 1;`,
    // `my $x = 1;`) leave it pending, and the first declaration or block
    // after it takes it. These are the doc lines already taken, and by
    // which declaration (its keyword's token) — a parameter is no keyword,
    // so the `#|` above the first of two stops the second's search here.
    std::map<int, size_t> leadPodOwner_;
    // the `#|` docs of the declaration whose keyword (or first token) is
    // token `declTok`, joined by a space: every one since the declaration
    // or block before it
    std::string leadingPodAt(size_t declTok) {
        std::string out;
        if (leadPod_.empty() || declTok >= toks_.size()) return out;
        size_t k = declStartTok(declTok);
        auto it = leadPod_.lower_bound(toks_[k].line); // the docs on lines above it
        while (it != leadPod_.begin()) {
            --it;
            const int p = it->first;
            for (; k > 0 && toks_[k - 1].line > p; k--)
                if (takesLeadingDoc(k - 1)) return out;
            auto own = leadPodOwner_.find(p);
            if (own != leadPodOwner_.end() && own->second != declTok) return out;
            leadPodOwner_[p] = declTok;
            if (!it->second.empty()) // (a bare `#|` line adds nothing)
                out = out.empty() ? it->second : it->second + (declPodUserFormat() ? "\n" : " ") + out;
            // code on the doc's own line is BEFORE it: `sub f( #| doc`
            for (; k > 0 && toks_[k - 1].line == p; k--)
                if (takesLeadingDoc(k - 1)) return out;
        }
        return out;
    }
    // a declarator keyword — not the word used as a name: `.has`, `!rule`,
    // `&sub`, `:token`, `sub => 1`
    bool isDeclWordAt(size_t k) const {
        static const std::set<std::string> kWords = {
            "sub", "method", "submethod", "macro", "class", "role", "grammar", "module",
            "package", "knowhow", "has", "HAS", "regex", "token", "rule", "enum", "subset",
            "multi", "proto", "only"};
        const Token& t = toks_[k];
        if (t.kind != Tok::Ident || !kWords.count(t.text)) return false;
        if (k > 0 && toks_[k - 1].kind == Tok::Op) {
            const std::string& o = toks_[k - 1].text;
            if (o == "." || o == ".^" || o == ".?" || o == "!" || o == ":" || o == "&") return false;
        }
        return !(k + 1 < toks_.size() && toks_[k + 1].kind == Tok::FatArrow);
    }
    // the first token of the declaration whose keyword is token `k`: its
    // `my`/`our`/`multi`/… are its own, not a declaration before it
    size_t declStartTok(size_t k) const {
        static const std::set<std::string> kPrefix = {
            "my", "our", "multi", "proto", "only", "anon", "unit", "augment", "supersede", "state"};
        while (k > 0 && toks_[k - 1].kind == Tok::Ident && kPrefix.count(toks_[k - 1].text)) k--;
        return k;
    }
    // does token `k` take the pending `#|` docs? A declarator keyword, a
    // pointy `->`, or a block — every `{…}` to RakuAST (legacy Rakudo
    // exempts `do`/`try`/`gather`/`BEGIN`/`loop` blocks), but not a
    // subscript: `%h{…}`, `.{…}` have no space before the brace
    bool takesLeadingDoc(size_t k) const {
        const Token& t = toks_[k];
        if (t.kind == Tok::LBrace) {
            if (t.spaceBefore || k == 0) return true;
            const Token& b = toks_[k - 1];
            return !(b.kind == Tok::Var || b.kind == Tok::RParen || b.kind == Tok::RBracket ||
                     b.kind == Tok::RBrace || (b.kind == Tok::Op && b.text == "."));
        }
        if (t.kind == Tok::Op) return t.text == "->" || t.text == "<->";
        return isDeclWordAt(k);
    }
private:
    size_t pos_ = 0;
    std::map<std::string, int> userInfix_;   // user infix name → left binding power (from is tighter/looser/equiv)
    // Word-infix names this unit, or a module it uses, declares as a plain SUB:
    // `sub div(…)`, `sub min(…)`. At term position such a name is that sub's
    // call, not the operator — `say div "x"` is `say(div("x"))` — which is the
    // reading Rakudo gives once `&div` is in scope. Filled from this file's own
    // declarations and from takeModule's read of an imported module's source.
    std::set<std::string> wordInfixSubs_;
    // Statement KEYWORDS this unit also declares as routines (`sub if {…}`).
    // Tight against `(`, such a name is that routine's CALL and not the keyword
    // — the rule Rakudo spells `<.end_keyword>`. Gated on the declaration
    // having been seen, so a bare `if(1) {…}` keeps the reading, and the
    // diagnostic, it always had. See kNeedsEndKeyword in Parser.cpp.
    std::set<std::string> kwNamedSubs_;
    // Capitalized names this unit declares a routine of, anywhere in it, or a
    // module it uses does (takeModule). Before a `{` such a name is that
    // routine's listop call — `Foo { … }` passes the block, as Rakudo reads it —
    // where any other capitalized name is a type with a block after it (#198).
    std::set<std::string> capSubNames_;
    std::set<std::string> usedSubNames_;   // the routines a `use`d module declares (takeModule): `twice - 3` is `twice(-3)`
    bool ctxOperandBare_ = false; // parsing `%(…)` as the operand of `@%(…)`: no postfixes
    // The end_keyword question in one place: is the identifier `n` a keyword
    // this unit declares a routine for, written TIGHT against the paren that
    // calls it? Then it is that call, and no keyword branch may claim it.
    bool kwCallHere(const std::string& n) const {
        return kwNamedSubs_.count(n) && peek().kind == Tok::LParen && !peek().spaceBefore;
    }
    // Quote-form keywords an imported module declares as subs (`sub tr`). The
    // lexer decided those before this file's `use` was parsed, so learning one
    // (or a slang, or an operator spelling) re-lexes what is left of the unit.
    std::set<std::string> quoteWordSubs_;
    void relexForImports(bool slangHere = false);
public:
    // Is `n` a word-shaped infix operator whose name a sub may also carry?
    static bool isWordInfixName(const std::string& n);
    static bool wordInfixIsRoutine(const std::string& n);   // …and the three the setting also has as routines (min, max, minmax)
private:
    std::set<std::string> userInfixRight_;   // user infixes declared `is assoc<right>`
    std::set<std::string> labelNames_;       // statement labels, which are terms too
    std::map<std::string, int> labelLines_;  // … and their lines (`L.line`)
    std::map<std::string, std::string> labelContext_;   // … and `'pre<HERE>post'` around them
    std::vector<std::set<std::string>> constNamesScoped_{1}; // constants declared per block scope
    std::string retTypeSpecHere() const;     // the `--> T` / `--> T(S)` / `--> T:D()` at cur()
    std::string newlineSeq_ = "\n";        // what `\n` means (`use newline :cr`)
    std::set<std::string> userInfixNon_;     // …and `is assoc<non>` (they do not chain)
    std::set<std::string> userInfixList_, userInfixChain_; // `is assoc<list>` / `is assoc<chain>`
    std::set<std::string> userInfixTraited_; // a BUILT-IN spelling a `sub` gave traits (`infix:<(&)> is equiv(…)`): the sub's
    void applyInfixTrait(const std::string& op, const std::string& trait, const std::string& arg, bool multi);
    void applyPrefixTrait(const std::string& op, const std::string& trait, const std::string& arg);
    void powIntoOperand(Unary& u);
    void colonPairRun(ExprPtr& e);
    std::set<std::string> userPrefix_, userPostfix_; // user-declared operators (sub prefix:<…> / postfix:<…>)
    std::map<std::string, int> userPrefixBp_; // a user prefix a trait placed among the infixes: its operand's binding power
    bool prefixOperand_ = false; // the next parsePrefix reads a prefix operator's operand (#304)
    // a user POSTFIX declared `is looser(&prefix:<p>)`: p's operand stops before it, so
    // `p 3 q` is q(p(3)) — and the prefixes whose operand is being parsed right now
    std::map<std::string, std::set<std::string>> postfixLooserThanPrefix_;
    std::set<std::string> stopPostfix_;
    // Package DECLARATORS a used module supplies through EXPORTHOW::DECLARE:
    // the keyword → the name of the HOW that declaration's type gets. Red
    // exports `model` this way, so `model Foo { … }` is a class declaration
    // whose metaobject is a MetamodelX::Red::Model.
    std::map<std::string, std::string> userDeclarators_;
    std::string pendingEnumType_;          // `my Str enum …`: the type the next enum declares
    std::vector<std::string> circumfixClosers_; // innermost user circumfix being parsed: its closer ends the operand
    std::map<std::string, std::string> supersedeHow_; // `EXPORTHOW::SUPERSEDE::class` — block-scoped
    std::set<std::string> sigilless_; // names declared sigilless (my \x, \a params, -> \d) — parse as terms, not listops
    std::set<std::string> termSubs_;  // names declared as `sub term:<name>`: `name:adv(…)` passes the adverb
    std::set<std::string> declaredSubNames_; // plain `sub name` declarations seen so far (a listop, for `?? f !!`)
    std::set<std::string> sigillessRO_; // …of those, the `my \x = …` ones: a value, not a container (assigning dies)
    bool stmtCond_ = false; // parsing a block-statement condition (parseStmtCond)
    std::string condBorg_;  // …and the listop in it that took a block, Rakudo's $*BORG<name>
    std::string lastContainerIs_; // `is Set`-style container trait captured by skipTraits
    bool lastIsDynamic_ = false;  // `is dynamic` captured by skipTraits, same way
    // `my $x will leave {…}` — the phaser name + block captured by skipTraits;
    // the declarator turns them into a synthetic LEAVE/KEEP/UNDO phaser stmt
    // Type names this unit declares (see Program::declaredTypeNames) —
    // recorded as parseClass/parseSubset/parseEnum see them, handed to the
    // Program at the end of parseProgram.
    std::set<std::string> declTypeNames_;
    bool declIsMy_ = false;                    // the declaration being read is `my …`: lexical, no package has it
    void noteDeclType(const std::string& name);
    std::set<std::string> usedTypeNames_;      // …and those a `use`d module declares (takeModule): parse-time only
    std::set<std::string> typeCaptureNames_;   // `::T` in a signature: a type VARIABLE, no class
    // a class declared `is T` where T is only a capture so far — checked once the
    // unit's own classes are all known (a real class of that name makes it fine)
    struct CaptureParent { std::string parent, child; int line; };
    std::vector<CaptureParent> captureParents_;
    // at the `[` of `R[Int] $x`: is it a role the unit declared, over ONE core type?
    bool declaredRoleOfCoreType(const std::string& role) const;   // ParserInterp.cpp
    std::map<std::string, const ClassDecl*> declClassDecls_; // class/package/module decls by name (for `T of U` checks)
    std::map<std::string, int> earlyTypeUse_;
    std::vector<std::string> exportPkgStack_; // braced module/package bodies being parsed
    std::map<std::string, std::map<std::string, int>> exportedSubs_; // per package: exported non-multi sub -> block depth // a capitalised bare term used before any declaration of it: name -> line
    bool declTypesOpaque_ = false;
    bool importsModules_ = false;   // a non-pragma `use`/`need` anywhere in the unit
    bool importsTypes_ = false;     // …one that may bring type names in (Test brings none)
    bool sawEndPhaser_ = false;   // an END anywhere in the unit (Program::mayHaveEnd)
    int embedLineBase_ = 0;       // parseEmbeddedExpr: the file line its text starts on (0: line 1)
    bool sawRoutineUse_ = false;  // a `use`/`need` inside a routine body (Program::mayHaveRoutineUse)
    // (pendingStmts_), flushed after the current statement by the block loops
    std::string lastWillPhaser_;
    std::vector<std::string> lastDoesRoles_;
    // `my $a is noted` / `my $dog is doc('barks')` — a variable's USER traits,
    // emitted as trait calls after the declaration (collected only while
    // collectUserTraits_ says the declaration will emit them)
    std::vector<std::pair<std::string, ExprPtr>> lastUserTraits_;
    bool collectUserTraits_ = false;
    std::vector<struct ClassDecl*> classDeclStack_; // classes whose bodies are being parsed
    // keyword-named sigilless params in scope (`sub f(\return)`), innermost routine
    std::vector<std::string> kwShadow_;
    void noteKwShadow(const std::string& n) {
        if (n == "return" || n == "return-rw" || n == "last" || n == "next" || n == "redo")
            kwShadow_.push_back(n);
    }
    void noteKwSubsAhead();   // `sub next` declared in the block being entered
    bool kwShadowed(const std::string& n) const {
        for (auto& k : kwShadow_) if (k == n) return true;
        return false;
    } // `my @a does R` — roles mixed in at the declaration
    ExprPtr lastWillBlock_;
    std::vector<std::pair<std::string, ExprPtr>> earlierWills_; // `will enter {…} will leave {…}`: all but the last
    std::vector<StmtPtr> pendingStmts_;
    char attrsPragma_ = 0;        // `use attributes :D` / `:U` / `:_` in force (block-scoped)
    char varsPragma_ = 0;         // `use variables :D` / `:U` / `:_` in force (block-scoped)
    std::string lastOfType_;      // `of Type` met among a variable's traits
    bool lastIsExport_ = false;   // `is export` on a variable declaration, same way
    std::vector<std::string> lastExportTags_; // …and its `(:a :b)` tags
    std::string lastContainerOf_; // its key-type parameter: `is Bag[Int]`
    int sigOwnerLine_ = 0;        // decl line of the routine whose signature is being parsed:
                                  // its leading `#|` belongs to the routine, not to a parameter
    int anonStateN_ = 0;          // unique ids for bare-`$` anonymous state vars
    // Token index at which an infix's right-hand term must start. A term parse
    // that fails EXACTLY there is a missing operand ("Missing required term
    // after infix"), not a confused statement — the two read very differently
    // to whoever has to fix the code.
    size_t infixRhsPos_ = (size_t)-1;
    bool useNqp_ = false;         // saw `use nqp` — enables the nqp:: op subset
    // Language revision of the unit being parsed: 0=6.c, 1=6.d (the default),
    // 2=6.e. Set when `use v6.X` is parsed — which the language guarantees is
    // the first statement — so syntax that only exists from 6.e can be gated
    // here rather than parsed unconditionally and sorted out later. The
    // interpreter has its own copy for runtime behaviour; this one exists
    // because by the time that one is set, parsing is long over.
    int langRev_ = 1;
    // `use experimental :rakuast` — recorded at PARSE time, like the revision
    // above and for the same reason: a module's subs are hoisted before its
    // mainline runs, so by the time the pragma statement executes the routines
    // it governs already exist. The interpreter reads this off the Program
    // before it hoists anything.
    bool usesRakuAst_ = false;
    bool sawOur_ = false;   // an `our` declarator anywhere in the unit (Program::mayHaveOur)
    // `<|w>` (word) and `<|c>` (codepoint) are the only regex boundaries. Any
    // other name is a typo that 6.c/6.d compile to a silent no-op and 6.e
    // refuses; checked on the pattern source because the regex engine is
    // deliberately standalone and knows nothing about revisions.
    void checkRegexBoundaries(const std::string& pattern, int line) const;
    static bool nqpConstValue(const std::string& name, long long& out);
    ExprPtr makeNqpOp(const std::string& op, std::vector<ExprPtr>& args);
    void scanDeclaratorsIn(const std::string& src);
    std::map<std::string, std::string> userCircumfix_, userPostcircumfix_; // open-bracket -> close-bracket
    // Lexical scoping for user-declared operators: every registration is logged
    // and parseBlock rolls back to its entry mark, so `sub postfix:<!!>` inside
    // a block doesn't leak out (and eat every later ternary's `!!`).
    struct OpUndo { char table; std::string name; bool existed; int oldBp; std::string oldClose; };
    std::vector<OpUndo> opUndo_;
    // `&infix:<x>` / `&prefix:<x>` / `&circumfix:<a b>` used as a VARIABLE name —
    // `my &infix:<plus> = …`. Registers the operator the same way the routine
    // declaration `sub infix:<plus>` does, which is the point: the two spellings
    // mean the same thing and only one of them used to be parseable at the call
    // site. A name that is not operator-shaped is ignored, so ordinary `my &cb`
    // costs one starts-with test.
    void registerOperatorVarName(const std::string& vname);
    bool prefixOpCallAt(size_t i) const;   // `.:<op>` with its colon at toks_[i]
    bool splitPostfixRun();                // `kΩ` → the declared postfixes `k` `Ω`
    std::string sigillessTermName(const std::string& nm); // `\\term:<ℵ₀>` → `ℵ₀`
    bool spacedAdverbAhead(bool allowTight = false); // ` :name` next, tight on its own
    bool attachSpacedAdverb(ExprPtr& lhs); // …given to the loosest op of `lhs`
    [[noreturn]] void refuseTermAdverb(const Expr* lhs);   // …or refused: no operator made `lhs`
    // A SUBSCRIPT adverb that ends an operand of an operator tighter than item
    // assignment belongs to that operator (`0 || %h<k>:exists`, issue #109):
    // where the last one ended (a token index) and the Index it was hung on.
    size_t subAdverbEnd_ = (size_t)-1;
    const Expr* subAdverbIx_ = nullptr;
    bool adverbToOperator(ExprPtr& lhs);
    bool adverbTakingOp(const Expr* e) const;
    // Does the adverbed subscript `ix` END `e`, along operators and then a
    // postfix chain (`1 || %h<k>:exists.so`)?
    bool adverbEnds(const Expr* e, const Expr* ix) const;
    int exprMinbp_ = 0;   // the innermost parseExpr's minbp: above BP_ASSIGN = a tight operand
    // Rakudo's $*LEFTSIGIL, which picks item or list assignment for `=` (see
    // parseExpr): the sigil of the expression's first variable, '@' once a
    // postfix applied, 0 for none yet. exprCtx_ says whether the innermost
    // parse is an operator loop ('E', whose operands continue its expression)
    // or a term ('T', whose inner expressions start their own).
    char leftSigil_ = 0;
    std::vector<char> exprCtx_;
    size_t ternaryMiddleDepth_ = 0;   // exprCtx_'s depth inside the middle part of a `?? !!` being parsed (0: none)
    void giveAdverbToOperator(ExprPtr& lhs, std::vector<ExprPtr> named, const std::string& advText);
    void regInfix(const std::string& n, int bp) {
        auto it = userInfix_.find(n);
        opUndo_.push_back({'i', n, it != userInfix_.end(), it != userInfix_.end() ? it->second : 0, ""});
        userInfix_[n] = bp;
    }
    void setPrefixBp(const std::string& n, int bp) {   // 0: none, the prefix is symbolic unary
        auto it = userPrefixBp_.find(n);
        opUndo_.push_back({'b', n, it != userPrefixBp_.end(), it != userPrefixBp_.end() ? it->second : 0, ""});
        if (bp) userPrefixBp_[n] = bp; else userPrefixBp_.erase(n);
    }
    void regSet(char t, std::set<std::string>& s, const std::string& n) {
        opUndo_.push_back({t, n, s.count(n) > 0, 0, ""});
        s.insert(n);
    }
    void regMap(char t, std::map<std::string, std::string>& m, const std::string& n, const std::string& close) {
        auto it = m.find(n);
        opUndo_.push_back({t, n, it != m.end(), 0, it != m.end() ? it->second : ""});
        m[n] = close;
    }
    // The associativity tables by tag, and one operator's place in one of them:
    // journalled like the rest, so a block's own `infix:<x> is assoc<non>` says
    // nothing about the `x` of the next.
    std::set<std::string>* assocTable(char t) {
        return t == 'r' ? &userInfixRight_ : t == 'n' ? &userInfixNon_ : t == 'h' ? &userInfixChain_
             : t == 'l' ? &userInfixList_ : t == 't' ? &userInfixTraited_ : nullptr;
    }
    void regAssoc(char t, const std::string& n, bool on) {
        std::set<std::string>& s = *assocTable(t);
        const bool was = s.count(n) > 0;
        if (was == on) return;
        opUndo_.push_back({t, n, was, 0, ""});
        if (on) s.insert(n); else s.erase(n);
    }
    // `infix:<x>` declared here: at the default precedence, whatever an outer
    // `x` has, until its traits say more. A multi candidate adds to the operator
    // there is, and leaves it where the others placed it.
    void declareInfix(const std::string& n, bool multi, int bp) {
        if (multi && userInfix_.count(n)) return;
        regInfix(n, bp);
        for (char t : {'r', 'n', 'h', 'l', 't'}) regAssoc(t, n, false);
    }
    void opRollback(size_t mark) {
        while (opUndo_.size() > mark) {
            OpUndo& u = opUndo_.back();
            switch (u.table) {
                case 'i': if (u.existed) userInfix_[u.name] = u.oldBp; else userInfix_.erase(u.name); break;
                case 'p': if (!u.existed) userPrefix_.erase(u.name); break;
                case 'b': if (u.existed) userPrefixBp_[u.name] = u.oldBp; else userPrefixBp_.erase(u.name); break;
                case 'P': if (!u.existed) userPostfix_.erase(u.name); break;
                case 'r': case 'n': case 'h': case 'l': case 't':
                    if (u.existed) assocTable(u.table)->insert(u.name); else assocTable(u.table)->erase(u.name);
                    break;
                case 'c': if (u.existed) userCircumfix_[u.name] = u.oldClose; else userCircumfix_.erase(u.name); break;
                case 'C': if (u.existed) userPostcircumfix_[u.name] = u.oldClose; else userPostcircumfix_.erase(u.name); break;
            }
            opUndo_.pop_back();
        }
    }
    std::string pcfxClose_; // active postcircumfix close bracket (don't re-open it inside its own content)
    std::string sigRetType_; // return type from an in-signature `--> T` (read by parseSub)
    ExprPtr sigRetLiteral_;  // literal from an in-signature `--> 1` (read by parseSub)
    bool inReactBlock_ = false; // true while parsing a react/supply block (whenever must be inside one)
    bool unitDecl_ = false;     // true while dispatching a `unit …` declaration (allows a bodyless `unit sub foo;`)
    std::vector<std::string> typeStack_; // enclosing class/role/grammar names (for ::?CLASS)
    // per enclosing type: the unqualified `self!name` calls its body makes (name, line)
    std::vector<std::vector<std::pair<std::string, int>>> classPrivCalls_;
    bool sawPkgDecl_ = false; // a braced package was declared: too late for `sub MAIN;`
    std::vector<std::pair<std::string, bool>> pkgStack_; // enclosing packages (qualified name, is-module) for $?PACKAGE / $?MODULE
    std::set<std::string> completedPkgs_; // package names given a body ANYWHERE in this unit (a nested block counts): a file-scope stub is satisfied by one
    std::vector<bool> typeIsRole_;       // parallel: is that enclosing type a ROLE?
                                         // (::?CLASS in a role is GENERIC — resolved
                                         // per-invocant at runtime, not baked here)

    const Token& cur() const { return toks_[pos_]; }
    const Token& peek(int off = 1) const;
    bool isKind(Tok k) const { return cur().kind == k; }
    bool isOp(const std::string& s) const;
    bool isIdent(const std::string& s) const;
    const Token& advance();
    // Standing just past a `[ ]` subscript dimension that began at token `from`:
    // refuse the literal `@a[-1]` spelling. Defined in Parser.cpp.
    void rejectNegativeIndex(size_t from) const;
    // token classifiers (member fns so they can recognise user-declared operators)
    // `class`/`role`/`grammar` standing where a DECLARATION cannot follow — it
    // is being used as a bareword there, not as a declarator. See Parser.cpp.
    bool typeWordAsTerm(const Token& t) const;
    bool startsTermToken(const Token& t) const;
    bool startsListopArg(const Token& t, const std::string& lhsName = "") const;
    int infixBpOf(const std::string& op) const;    // binding power of a named infix (builtin or user)
    // `use Foo` where Foo declares operators: find its source and register them,
    // so `$c ◐ 20` parses in the importing file. True: the LEXER must re-read it.
    // `names` is false for what loads the module and imports nothing (`need M`,
    // `use M ()`): then only its types are known here.
    bool scanModuleOps(const std::string& module, bool names = true);
    struct SeenModule {
        std::shared_ptr<const ModuleScan> scan;   // null: no source was found, or none is wanted
        size_t at = 0;                            // its source, in opScanned_
        bool slang = false;                       // it registers one
        bool full = false;                        // this file uses it itself, and has all it gives
        std::set<std::string> ways;               // …and the ways through other modules it was taken by
    };
    SeenModule& seeModule(const std::string& module);
    // Take what module `s` gives this file. `via`: the modules it comes through
    // that hand on only what they name; `names` false: one of them hands on
    // nothing. True: the lexer must read this file again.
    bool takeModule(SeenModule& s, const std::vector<const ModuleScan*>& via, bool names);
    static std::shared_ptr<const ModuleScan> readModuleText(const std::string& src);   // …and its part that is the module's alone
    std::map<std::string, SeenModule> scannedMods_;
    bool lastScanSlang_ = false;                   // …and whether the one just scanned registers a slang
    void activateSlang(const std::string& module); // run it, arm its seams, re-lex the rest of the unit
    bool slangSpacedCall(const std::string& name) const; // Tuxic: `name (args)` is a call with those args
    bool slangSigillessHere();                      // Emoji/Nogil: the identifier at cur() declares a sigilless variable
    bool knownTypeName(const std::string& name) const; // a core type, or one this unit declared
public:
    // Every module SOURCE scanModuleOps read, as (path, content). A cached parse
    // of this file is only valid while those still say what they said: an
    // imported module that gains or loses an operator changes how THIS file
    // parses, without this file changing at all. See Interpreter::loadModule.
    std::vector<std::pair<std::string, std::string>> opScanned_;
private:
    // Token index of the last `}` that closed a BLOCK. A block-closing brace at
    // end of line ENDS the statement (Rakudo's rule), so an infix on the next line
    // starts a new statement instead of continuing the expression:
    //   ($r,$g,$b) = (…).map: { … }      <- statement ends here
    //   %(r => $r, …)                    <- a new statement, not `} % (…)`
    // A subscript's `}` does not count (`%h{'a'}\n + 3` really is a continuation),
    // which is why this records the position rather than testing the token kind.
    // `--> CArray[Str]` — a NativeCall return type keeps its element parameter
    std::string nativeRetParam(size_t identPos) const;
    size_t lastBlockClose_ = (size_t)-1;
    ExprPtr presetLhs_;                  // parseExpr's first operand, read already (`class A {} === A`)
    bool termDecl_ = false;              // the statement being parsed is a term-position `my class …` (parsePrimary)
    // the innermost enclosing ROLE (what ::?ROLE names), past any class or
    // grammar declared inside it — "" outside every role
    std::string enclosingRoleName() const {
        for (size_t i = typeStack_.size(); i-- > 0; )
            if (i < typeIsRole_.size() && typeIsRole_[i]) return typeStack_[i];
        return "";
    }
    size_t lastRegexDeclBody_ = (size_t)-1;   // the RegexLit that was a `token`/`regex`/`rule` body: it ends a statement as a `}` does
    size_t stmtStart_ = 0; // first token of the statement being parsed (see lastBlockClose_)
    bool matchOp(const std::string& s);
    bool matchKind(Tok k);
    void expectKind(Tok k, const char* what);
    [[noreturn]] void error(const std::string& msg);
    bool braceLooksHash(bool emptyIsHash); // `{` at cur(): hash composer or block?
    size_t skipBracketGroup(size_t k) const; // past the balanced bracket group opening at token k

    // statements
    StmtPtr parseStatement();
    StmtPtr parseStatementInner();
    void enforceStmtSep(); // same-line statement juxtaposition is "two terms in a row"
    void checkTextAfterBlock(); // `} when …` on one line: the `;` is missing (#206)
    void refuseTraitAfterInit(bool anyLine); // `has $.x = 0 is rw`: the trait belongs before the `=`
public:
    bool strictSep_ = false; // set by EVAL: strict statement separation in snippets
    bool evalSelfInScope_ = false;   // set by EVAL: `self` is in scope where the code runs
    // …and the `self!name` calls such an EVAL makes, checked against the invocant's
    // class once parsed — a compile-time error in Rakudo (advent2011-day11.t)
    std::vector<std::pair<std::string, int>> evalPrivCalls_;
    // …and each type-like bare name that sits right before a statement's block
    // (`when X::Y {`). To Rakudo one nothing declares is a CALL that gobbled the
    // block, a compile-time error; EVAL resolves these once parsed (misc.t)
    using GobbleSite = GobbleSiteInfo;   // (Ast.h: the interpreter checks them too)
    bool importsTypes() const { return importsTypes_; }   // (a `use` that may bring type names in)
    std::vector<GobbleSite> gobbleSites_;
    void noteGobbleSite(const Expr* cond);
    int stopColumn(int line) const;   // a parse error's column, where the parse stopped (ParserWordPairs.cpp)
    bool inEmbedded_ = false; // parsing an interpolated `"{…}"`/`"$!x"` piece of a larger unit
    int codeDepth_ = 0;      // nesting of code blocks, a routine's or not, inside the nearest package body
    int routineDepth_ = 0;   // nesting of sub/method bodies (&?ROUTINE legality)
    int selfDepth_ = 0;      // nesting of method/submethod bodies: a `self` a nested sub's `$!x` parameter binds into
public:
    static inline thread_local int allowRoutineMagic = 0;   // >0: parsing a regex's code block, where &?ROUTINE is the regex
private:
    bool sawReturnRw_ = false; // a `return-rw` was parsed in the routine body being read
private:
    StmtPtr parseStatementImpl();
    StmtPtr applyModifiers(StmtPtr s);
    ExprPtr applyExprModifiers(ExprPtr e, bool leaveRest = false); // trailing stmt modifiers inside (…)/@(…)/…
    bool atExprModifier();                       // a statement-modifier keyword follows the expression
    ExprPtr parseParenStmtHead();                // `(for … { })`, `(if … { })`: null when not one
    ExprPtr runBareBlock(ExprPtr e);             // `{ … } if X`: a bare block under a modifier RUNS
    bool atStatementTerm();                      // `if`/`with`/a loop … starts a statement here
    ExprPtr parseStatementTerm();                // …parsed and valued as `do STATEMENT`
    ExprPtr parseArraySegments(std::unique_ptr<ArrayLit> arr); // `[ stmt; stmt ]` after the `[`
    std::unique_ptr<Block> parseBlock();
    void checkPlaceholderOrder(size_t openAt);
    std::string placeholderIn(size_t openAt);   // the first `$^x` directly in a block, as `$x`
    void checkNativeParamAssign(const std::vector<Param>& params, size_t bodyAt);
    void resolveConstWords(std::vector<std::string>& w);
    void checkVirtualCallInDefault(size_t defStart); // `has $.x = $.y` is illegal
    static void checkRegexSymbols(const std::string& pat, int line);   // an unquoted symbol, asked of the regex compiler
    static void checkNullRegex(const std::string& pat, int line,
                               int branches = 1); // `/ /`; 1: `/a|/` too, 2: s///
    StmtPtr parseSub(bool isMulti, bool isProto = false, bool asMethod = false);
    StmtPtr parseClass(bool isRole, bool isGrammar = false, bool isPackage = false, bool isUnit = false,
                       const std::string& kindKw = "");
    int classDepth_ = 0; // >0 while parsing inside a class/role/grammar body
    // the enclosing package bodies, innermost last: can each hold ATTRIBUTES
    // (class/role/grammar yes, module/package no) — a `method` outside all of
    // them has no `$!x` to read
    std::vector<bool> attrPkgStack_;
    void refuseFreeMethodAttrs(size_t bodyAt);
    bool dynScopeAll_ = false;               // `use dynamic-scope` in force (block-scoped)
    // `use trace` (rakudo#5546): each statement after it in its block is
    // announced on $*ERR as it runs, as `ID (FILE line N)` and its source.
    // `stmtId_` numbers statements as Rakudo's compiler does — one for each
    // statement and one for the end of each block's list (traceStmt, ParserInterp.cpp)
    bool trace_ = false;
    int stmtId_ = 0;
    bool experimentalCached_ = false;   // `use experimental :cached` in force (block-scoped): `is cached` is allowed
    StmtPtr traceStmt(int id, size_t from, size_t to);
    ExprPtr parsePkgNameLookup();   // `CALLERS::('$_')`, `M::('$q')` (ParserPackages.cpp)
    void refusePhaserCall(const std::string& name);   // `FIRST(…)`: a call of nothing declared (ParserPackages.cpp)
    void refuseMethodPlaceholders(size_t bodyAt, const std::string& name);   // `method z { $^a }` (ParserPackages.cpp)
    const Expr* rChainList_ = nullptr;       // the ListExpr the last `R,` built (a chain extends it)
    std::set<std::string> dynScopeNames_;    // `use dynamic-scope <$a $b>`: just these
    std::set<std::string> ourProtos_; // names with an our-scoped proto (our multi is then legal)
    // `use MONKEY-TYPING` is lexically scoped: one frame per block, program frame at [0]
    std::vector<char> monkeyScopes_ = {0};
    // Declared type of each `$` variable a block declares, one frame per block
    // (pushed with monkeyScopes_) — so `my Num $n; $n = 42` can be refused at
    // compile time like `my Num $n = 42`. Only the SAME block's frame is ever
    // consulted: an inner block may rebind the name as a parameter, which this
    // map never sees.
    std::vector<std::map<std::string, std::string>> scalarDeclTypes_ = {{}};
    // per block: the `$*dynamic` names READ so far — a later `my $*x` in the
    // same block is X::Dynamic::Postdeclaration
    std::vector<std::set<std::string>> dynUsed_ = std::vector<std::set<std::string>>(1);
    // …and the same for ORDINARY lexicals: per block, the names read before
    // this block declared them (with the first read's token index), and the
    // names it has declared. A later `my $x` after a read of the outer `$x` in
    // the same block is X::Redeclaration::Outer (S02-names-vars/variables-and-packages.t)
    std::vector<std::map<std::string, size_t>> lexUsed_ = std::vector<std::map<std::string, size_t>>(1);
    std::vector<std::set<std::string>> lexDecl_ = std::vector<std::set<std::string>>(1);
    std::vector<std::string> pendingParamNames_;   // the last signature's names, for its body block
    std::set<std::string> pendingParamDyn_;   // …and the `$*x` it read (a default, a `where`): the BODY's reads
    // …and whether each `$` one is a native int, for nativeIntDecl_
    std::vector<std::pair<std::string, char>> pendingParamNative_;   // 0 boxed, 'i' int, 'n' num
    // Per block: each `$` name the block declares (parameters included), and
    // whether that declaration is a native int. A read resolves to the NEAREST
    // frame that declares its name — see VarExpr::nativeIntRead.
    std::vector<std::map<std::string, char>> nativeIntDecl_ = {{}};   // 0 boxed, 'i' int, 'n' num
    // …and, beside it, the type each declaration gave its name ("" untyped),
    // its `:D`/`:U` and its `where`: VarExpr::lexResolved, readType, readSmiley
    // and readWhereOwn
    struct ScalarDecl { std::string type; char smiley = 0; std::shared_ptr<Expr> where; };
    std::vector<std::map<std::string, ScalarDecl>> scalarDeclType_ = {{}};
    std::vector<std::pair<std::string, std::string>> pendingParamType_;
    // …and, frame for frame with it, the names a typed read-only `$`
    // parameter declared: VarExpr::bareParam
    std::vector<std::set<std::string>> bareParamDecl_ = {{}};
    std::vector<std::string> pendingParamBare_;
    static bool isNativeIntTypeName(const std::string& t);
    static char nativeScalarKind(const std::string& t);   // 'i', 'n' or 0
    void resolveScalarDecl(VarExpr& e);
    void noteLexRead(const std::string& n, size_t at);
    void noteLexDecl(const std::string& n, size_t at, int line);
    void noteScalarDecls(const Expr* e);
    bool monkeyActive() const {
        for (char f : monkeyScopes_) if (f) return true;
        return false;
    }
    void skipToStatementEnd(); // advance to the next ; or class-body }, balancing ({[ ]})
    StmtPtr parseSubset();
    StmtPtr parseEnum();
    StmtPtr parseIf(bool isUnless);
    StmtPtr parseWhile(bool isUntil);
    StmtPtr parseFor();
    // The shared tail of a sigilless capture parameter (`\\p`): optional paren
    // sub-signature, then is/where traits.
    void parseSigillessTail(Param& p);
    std::vector<Param> parseSignature(Tok closeTok = Tok::RParen); // after '(' … ')' (or '[' … ']' for a sub-signature)
    ExprPtr parseTraitArg(bool* given = nullptr);   // the argument of a trait, for every declarator
    static bool traitArgAhead(const Token& t);       // …and whether a token opens one
    void recordParamTrait(Param& p, const std::string& name); // `is option("=s%")` — a user parameter trait
    std::vector<Param> parsePointyParams();   // -> $a, \b { ... }  (stops at '{')
    bool matchPointy(std::vector<Param>& ps);   // `-> …` or `<-> …`, arrow included
    void refuseAttrParamsWithoutSelf(const std::vector<Param>& ps);   // `-> $!x { }` outside a method

    // expressions
    ExprPtr parseExpression();
    ExprPtr parseStmtCond(int bp = 0);
    ExprPtr parseParenSemiList(); // contents of an open `(` to its `)`, `;` = segments
    bool ismsPerl5_ = false;      // `use isms <Perl5>` seen: the P5 brainos are allowed
    std::set<const Expr*> wholeTargets_; // `@(…)`, `X[]`, `X{}`: as a target, the Array or the Hash, which takes a list
    std::set<const Expr*> parenned_; // nodes handed back from inside `( … )`          // full expr incl. commas/and/or
    ExprPtr parseExpr(int minbp);
    void noteCurryText(const Expr* e, size_t startTok);   // (a `*` expression's source text)
    unsigned starsSeen_ = 0;                              // `*` terms read so far
    ExprPtr curryCompoundAssign(std::unique_ptr<Assign> a); // `$n max= *.elems` is a closure
    ExprPtr keyBeforeValue(std::unique_ptr<Assign> a);      // `%h{~$i} = $i++` reads the key first
    ExprPtr parsePrefix(bool tight = false);
    ExprPtr operandOfPrefix(bool tight) { prefixOperand_ = true; return parsePrefix(tight); }
    ExprPtr parsePostfix(ExprPtr base, bool stopAtSpaceDot = false);
    ExprPtr parsePostfixOps(ExprPtr base, bool stopAtSpaceDot);   // parsePostfix's loop
    ExprPtr parsePrimary();
    ExprPtr routineDeclTerm(const std::string& name, bool impliedSub); // `multi sub f(…) {…}` as a term
    ExprPtr subsetTerm();
    std::string runawayQuoteHint(const Token& pv);   // `runaway multi-line "" quote starting at line N maybe?`
    ExprPtr pkgBraceKeyTerm(const std::string& name, std::string& pseudoPkg);   // `Foo::{'&f'}`                                               // `subset S of … where …` as a term
    ExprPtr parseDeclarator(const std::string& scope);
    void skipTraits(bool onVarDecl = false, ExprPtr* defaultOut = nullptr);
    ExprPtr parseColonPair();
    ExprPtr termAdverbCall(const std::string& name, int line);  // `FOO:of(5)` on a declared term
    // adverbs written after a call's `)`: `f($x):12size` passes `size => 12`
    void takeTrailingAdverbs(std::vector<ExprPtr>& args);                     // :name / :!name / :name(x) / :$var
    ExprPtr pkgExistsAdverb(const std::string& qual);                          // `Foo::<$x>:exists` (null: no adverb)
    ExprPtr pkgStashSubscript(const std::string& pkg, const std::vector<std::string>& words); // `Foo::<$x>:p` (ParserPackages.cpp)
    bool enclosingTypeHere(std::string& out, const char* none);   // `::?CLASS` / `::?ROLE`, consumed (ParserPackages.cpp)
    std::vector<ExprPtr> parseCallArgs(ExprPtr* invocant = nullptr); // after '('; *invocant set for `f($obj: args)`
    ExprPtr parseInterpString(const std::string& raw);
    size_t infixDotAt_ = (size_t)-1; // the dotty infix `EXPR . method` being applied (see parseExpr)
    ExprPtr computedOpName(const std::string& t); // `&infix:[EXPR]` / `&infix:<<$x>>` — a run-time operator name
    ExprPtr parseEmbeddedExpr(const std::string& src, bool ownScope = false); // parse a `{…}`/`$()` interpolation, inheriting user operators
    static bool isTestExport(const std::string& n);                      // …and `use Test` beside a local `sub ok`
    static bool testImportedHere(const std::vector<StmtPtr>& stmts);    //    (ParserWordPairs.cpp)
    ExprPtr builtinOpCall(const std::string& name, std::vector<ExprPtr>& args);   // `prefix:<->(3)` (the same)
    static void refuseRwContainer(const Param& p, int line);   // `sub f(%h is rw)` (the same)
    void inheritSyntax(Parser& p) const;          // a snippet's parser sees this unit's operators (ParserWordPairs.cpp)
    ExprPtr wordColonPair(const std::string& src, int line); // a qww/qqww word's colonpair, parsed as code (ParserWordPairs.cpp)
    ExprPtr angleColonPair(const std::string& w); // a word that is one whole colonpair → PairExpr (null if not one)
    bool takeWordPair(std::vector<ExprPtr>& pairs, std::vector<std::string>& words); // a «…» list's colonpair, at cur()
    void qqwwAddWord(ArrayLit& arr, std::string& flags, const std::string& w, bool val); // one «…»/qqww word
    ExprPtr qqwwFinish(std::unique_ptr<ArrayLit> arr, const std::string& flags, bool val);
    // a whole «…»/<<…>> list, as Rakudo builds it; `pairs` holds the colonpairs
    // readAngleWords parsed, which its "\x03N" words stand for
    ExprPtr qqwwList(const std::vector<std::string>& words, std::vector<ExprPtr>* pairs = nullptr);
    bool takeQqwwWords(std::vector<std::string>& words, std::vector<ExprPtr>* pairs = nullptr); // consume a «…»/<<…>> opener + words + closer, if one is here
    // <...>/«...» word list (opening delim already consumed); with `pairs`, a
    // «…»/<<…>> list's colonpairs are parsed as code into it (takeWordPair)
    std::vector<std::string> readAngleWords(const std::string& close, std::vector<ExprPtr>* pairs = nullptr);
    ExprPtr requireTail(ExprPtr name);   // the `<&sym …>` list and adverbs after a `require` name
    // The EXTENDED NAME suffix glued to a variable: `:foo`, `:foo<a b>`,
    // `:foo«a b»`, `:foo['a','b']`, `:foo('a','b')`. All of them name the SAME
    // symbol, so the answer is canonical — Rakudo's angle spelling.
    std::string readExtendedNameSuffix();
    std::vector<std::string> readExportTags();   // `is export(:a :b)`'s tags, at the `(`
    void takeExportTrait(VarExpr* ve);           // lastIsExport_ and its tags onto a declaration
};

} // namespace rakupp
