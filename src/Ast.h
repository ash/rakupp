#pragma once
#include "AsciiCtype.h"
#include "SiteCache.h"
#include <atomic>
#include <cstdint>
#include <iosfwd>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>
#include <cstdlib>


// A decided-once cache slot on a node SHARED between threads: under
// RAKUPP_PARALLEL any thread may (re)compute and store the same idempotent
// value concurrently — a plain field makes that a data race (ThreadSanitizer's
// remaining reports after the thread_local batch were exactly these). Relaxed
// atomics make it defined at plain-load/plain-store cost on arm64/x86-64.
// Copyable, so nodes keep their value-copy semantics.
template <typename T>
struct DecidedOnce {
    std::atomic<T> v;
    DecidedOnce(T init = T{}) : v(init) {}
    DecidedOnce(const DecidedOnce& o) : v(o.v.load(std::memory_order_relaxed)) {}
    DecidedOnce& operator=(const DecidedOnce& o) {
        v.store(o.v.load(std::memory_order_relaxed), std::memory_order_relaxed);
        return *this;
    }
    operator T() const { return v.load(std::memory_order_relaxed); }
    DecidedOnce& operator=(T x) { v.store(x, std::memory_order_relaxed); return *this; }
};

// The same idea for a cache slot holding a POINTER TO A PAYLOAD rather than a
// self-contained value — and relaxed is NOT enough for that.
//
// DecidedOnce is fine when the cached thing IS the value: two threads compute
// the same `signed char`, either store wins, and a reader that sees either one
// is correct. A pointer is different. The writer does two things — build the
// payload, then publish the pointer — and under relaxed ordering a reader may
// see the pointer WITHOUT seeing the bytes it points at. On x86 the store
// buffer usually hides that; arm64 is weakly ordered and does not, and rakupp
// ships arm64 binaries. ThreadSanitizer reported it as a read of a Value's type
// tag racing against that Value's constructor.
//
// So: release on publish, acquire on read, which is exactly the happens-before
// the payload needs. `publish` is a compare-exchange, so a racing double-build
// has ONE winner and the loser can free its copy instead of leaking it.
template <typename T>
struct PublishedOnce {
    std::atomic<T> v;
    PublishedOnce(T init = T{}) : v(init) {}
    PublishedOnce(const PublishedOnce& o) : v(o.v.load(std::memory_order_acquire)) {}
    PublishedOnce& operator=(const PublishedOnce& o) {
        v.store(o.v.load(std::memory_order_acquire), std::memory_order_release);
        return *this;
    }
    // Null until published — a reader that sees null simply takes the slow path.
    T get() const { return v.load(std::memory_order_acquire); }
    // The same drop-in shape DecidedOnce has, so a flag can be upgraded from one
    // to the other without touching a single use site — only the ORDERING
    // changes. Use these when the flag guards SEPARATE payload fields written
    // just before it: the release store publishes them, the acquire load makes
    // them visible, and a reader that sees the flag set cannot see a stale
    // payload. (DecidedOnce's relaxed pair cannot promise that.)
    operator T() const { return v.load(std::memory_order_acquire); }
    PublishedOnce& operator=(T x) { v.store(x, std::memory_order_release); return *this; }
    // Returns whichever pointer is now published: `x` if we won, the winner's
    // if we lost. `p.publish(mine) != mine` is the caller's cue to free `mine`.
    T publish(T x) {
        T expected = T{};
        return v.compare_exchange_strong(expected, x, std::memory_order_release,
                                         std::memory_order_acquire) ? x : expected;
    }
};

namespace rakupp {

struct PadLayout; // Interpreter.h — a pad owner's slot table

enum class NK : uint16_t {   // 16 bits leave Node room for inParens below
    // expressions
    IntLit, NumLit, StrLit, InterpStr, BoolLit, VarExpr, ListExpr,
    Assign, Binary, Unary, Call, MethodCall, Index, Ternary, Range,
    Pair, BlockExpr, ArrayLit, HashLit, NameTerm, RegexLit, SubstLit, ChainExpr, SymbolicRef, AllomorphLit, NqpOp,
    // statements
    ExprStmt, VarDecl, SubDecl, IfStmt, WhileStmt, ForStmt, LoopStmt,
    Block, ReturnStmt, LastStmt, NextStmt, RedoStmt, UseStmt, EmptyStmt,
    GivenStmt, WhenStmt, RepeatStmt, Whatever, ClassDecl, SelfTerm, EnumDecl, NamedRegexDecl,
    SubsetDecl,
};

struct Node {
    NK kind;
    // Written inside `( … )`. Nothing that RUNS the tree reads it — the parser
    // keeps its own set for the semantics parentheses have — but the RakuAST
    // view has to: a written `(1 + 2) * 3` is a Circumfix::Parentheses
    // upstream, and without it the rendering was `1 + 2 * 3`. It sits in the
    // two bytes a 16-bit NK leaves before `line`, so no node grows.
    bool inParens = false;
    // A string's `{…}` part, inlined as its one expression: it runs as a block of
    // its own, so a runtime error in it names its own line, not the statement's
    // (evalInterp). The byte after inParens, so no node grows.
    bool blockPart = false;
    int line = 0;
    explicit Node(NK k) : kind(k) {}
    virtual ~Node() = default;
};
using NodePtr = std::unique_ptr<Node>;

class Interpreter;
struct Value;
struct Expr : Node {
    using Node::Node;
    // INTERP-SPEED-PLAN task 8: a handler this node was compiled to once its
    // shape was decided, which eval calls instead of switching on the kind —
    // in a frame of its own, sized for the one thing it does. Null (the
    // switch) until then, and for every node no handler exists for.
    using EvalFn = Value (*)(Interpreter&, Expr*);
    mutable DecidedOnce<EvalFn> handler{nullptr};
};
using ExprPtr = std::unique_ptr<Expr>;

struct Stmt : Node {
    using Node::Node;
    std::string label;
    // --cnp only (src/Jit.h): the tier-up site for a loop statement, created
    // on the loop's first execution and owned by the tier-up manager, which
    // never frees one. Null in every run without `--cnp`, and only ever set
    // on a WhileStmt, a LoopStmt or a ForStmt. Not serialized — it is a
    // property of one run, like Block::initHoisted.
    //
    // PublishedOnce, not DecidedOnce: the pointer is only half of it. A reader
    // that sees the pointer must also see the Site it was constructed from, and
    // under RAKUPP_PARALLEL two threads can meet the same loop node at once.
    // The Site is built, THEN released here; a reader acquires it.
    PublishedOnce<void*> jitSite{nullptr};
    // The integer kernel (IntKernel.cpp) of the routine body this statement
    // OPENS, shared by every closure made from that body — or a sentinel saying
    // the body can never be one. Set only on a body's first statement, for a
    // kernel that calls no other routine (so it depends on the syntax alone).
    // Like jitSite, a property of one run: not serialized, never freed.
    PublishedOnce<void*> kernelHome{nullptr};
    // A native body for the routine this statement OPENS (AotModules.h): an
    // AotBodyFn a `--exe` binary compiled for a module routine, attached when
    // the module's embedded AST is loaded and before any of it runs. Like
    // kernelHome, set only on a body's first statement and not serialized.
    void* aotBody = nullptr;
};
using StmtPtr = std::unique_ptr<Stmt>;

// ---- Expressions ----
struct IntLit : Expr { long long v; std::string big; std::string raw; /* source spelling (0xFF) for sink warnings */ explicit IntLit(long long x): Expr(NK::IntLit), v(x){} };
struct NumLit : Expr {
    double v; bool imaginary = false;
    std::string raw; // source spelling (6.02e23, ∞) for sink warnings
    bool isRat = false; long long ratNum = 0, ratDen = 1; // decimal literal `3.14` is a Rat (num/den)
    std::string bigNum, bigDen; // decimal strings when the exact Rat overflows long long
    // interpreter cache of the built Rat's (immutable) BigInt parts — literals in
    // hot loops would otherwise re-allocate + re-reduce on every evaluation.
    // (Benign same-value race under RAKUPP_PARALLEL, like Binary::simpleOp.)
    // Published once, then read by every thread. Two plain shared_ptrs were a
    // real data race, not merely an ordering one: concurrent assignment to a
    // shared_ptr corrupts its control block, so this could double-free rather
    // than just read a stale pointer. The parts now go into one immutable
    // heap-allocated holder that is published atomically; readers copy the
    // shared_ptrs OUT of it, which is safe because copying is atomic and the
    // holder is never mutated after publication.
    mutable PublishedOnce<const void*> ratCache{nullptr};
    explicit NumLit(double x): Expr(NK::NumLit), v(x){}
};
// Defined in Builtins.cpp, declared in Interpreter.h — which Ast.h cannot
// include (Interpreter.h includes this file). Repeated here so a literal can
// normalize itself at CONSTRUCTION.
std::string nfcNormalize(std::string in);

// Raku stores text NFC-normalized (its NFG grapheme model rests on it), and a
// literal is normalized once — at construction, where it is still private to
// the thread that parsed it.
//
// It used to be done lazily on first eval, in place: `if (!nfcDone) { v =
// nfcNormalize(v); nfcDone = true; }`. The AST is SHARED by every thread, so
// two threads evaluating one literal at the same time both rewrote that
// std::string and corrupted the heap — reachable from ordinary code
// (`await ^30 .map: { start { … "abc" … } }`) and, since v3.0.0 made parallel
// the default, without asking for threads at all. It surfaced as an
// intermittent SIGSEGV in an unrelated-looking frame, which is what a data race
// usually looks like from the outside.
//
// Normalising in the constructor means eval only ever READS, so there is
// nothing to race on. It also costs nothing measurable: nfcNormalize returns
// immediately for pure-ASCII input, which nearly every literal is, and it
// happens once per literal at parse time rather than once per evaluation.
struct StrLit : Expr {
    std::string v;
    bool nfcDone = true;    // vestigial: kept so the precomp cache format is unchanged
    // A one-word `<x>` / `«x»` / `qw<x>` list, which comes out as the word
    // itself. Rakudo's optimizer does not treat it as a typed constant the way
    // it does 'x', so the compile-time call check (CallCheck.cpp) must not.
    bool wordQuote = false;
    // A subscript key that spells a number, `%h<42>`: its VALUE is the IntStr
    // (RatStr, …), which a Set, a Bag and an object hash tell from the Str and
    // from the Int. `v` is the text a plain hash keys on, as any literal's is.
    bool numWord = false;
    // The literal's Value, built in `evalStore` on its first evaluation and
    // copied from then on (strLitValue in Value.h): a text over 15 bytes is one
    // shared body rather than an allocation per evaluation, a shorter one a
    // 16-byte copy (VALUE32-PLAN design C). Every thread shares the tree, so
    // `evalState` publishes it: 0 not built, 1 one thread building it (the
    // others make their own meanwhile), 2 ready. Kept in the node rather than
    // behind a pointer, which cost every program a malloc per literal. Sound
    // because `v` never changes once the node can run: it is set here, or by
    // the deserialiser and normalize() before any evaluation.
    mutable std::atomic<unsigned char> evalState{0};
    alignas(8) mutable unsigned char evalStore[64];   // (Value.h asserts a Value fits)
    explicit StrLit(std::string s): Expr(NK::StrLit), v(nfcNormalize(std::move(s))) {}
    ~StrLit() override;   // (Value.cpp: it destroys the built Value)
    // For the deserialiser, which fills `v` in after construction.
    void normalize() { v = nfcNormalize(std::move(v)); nfcDone = true; }
};
// A numeric word in a `<…>` list is an allomorph: the numeric value of `num`,
// tagged so it is ALSO the string `str` (`<42>` is IntStr, `<1/3>` RatStr, `<1e5>` NumStr).
struct AllomorphLit : Expr { ExprPtr num; std::string str; AllomorphLit(): Expr(NK::AllomorphLit){} };
struct RegexLit : Expr {
    std::string pattern;
    bool isRx = false; /* rx// : a Regex object, never an implicit match */
    bool isM = false;  /* m// : ALWAYS an immediate match against $_, even in value context (a bare /…/ there is the Regex object) */
    std::string declKind; /* "regex"/"token"/"rule" for an anonymous `regex {…}` term: a first-class Regex closing over its scope */
    bool reservedHash = false; /* `/%h/` — X::Syntax::Reserved when the literal is evaluated */
    // interpreter cache of a CLOSED literal's final pattern (nothing to splice
    // or close over, obsolete-check passed): `if /\d/` in a hot loop otherwise
    // re-copies, re-scans for $/@ and re-probes a mutex-guarded memo map on
    // EVERY evaluation. Same publish-once discipline as NumLit::ratCache; the
    // payload is an immutable heap std::string.
    mutable PublishedOnce<const void*> closedPat{nullptr};
    explicit RegexLit(std::string p): Expr(NK::RegexLit), pattern(std::move(p)){}
};
struct ChainExpr : Expr { std::vector<ExprPtr> operands; std::vector<std::string> ops; ChainExpr(): Expr(NK::ChainExpr){} };
struct SubstLit : Expr { std::string pattern, repl; bool nonMut=false; SubstLit(std::string p, std::string r, bool nm=false): Expr(NK::SubstLit), pattern(std::move(p)), repl(std::move(r)), nonMut(nm){} };
struct BoolLit : Expr { bool v; explicit BoolLit(bool b): Expr(NK::BoolLit), v(b){} };

// interpolated string: concatenation of parts (each evaluated and stringified)
struct InterpStr : Expr {
    std::vector<ExprPtr> parts;
    InterpStr(): Expr(NK::InterpStr) {}
};

// The fields only a DECLARATION carries (`my Int $x is default(0) where …`),
// and the pseudo-package a `MY::<$x>` read names: behind one pointer on
// VarExpr, so the far commoner plain read of a variable carries none of them
// (V6-PLAN P3.8: VarExpr was 400 bytes, 23% of a large program's AST).
struct VarDeclInfo {
    std::string declScope;       // my / our / state / constant
    std::string declStubType;    // `my ::foo $x`: the type NAME it introduces (value: that bare type)
    std::string declType;        // optional type constraint (ignored at runtime for now)
    std::string declCoerce;      // coercion-type target: `my Int(Str) $x` coerces assigned values to Int
    std::string declCoerceFrom;  // …and its SOURCE spec (`Str`, or a nested `Int(Cool)`)
    bool stateInParens = false;  // `(state @foo) = …` — assigned EVERY time, unlike `state @foo = …`
    ExprPtr declDefault;         // `is default(EXPR)` — the container's reset/initial value
    bool declDynamic = false;    // `my $x is dynamic` — visible to callees, and .dynamic says so
    bool declExport = false;     // `our %x is export` — importers see the BARE name
    std::vector<std::string> exportTags; // …`is export(:a :b)`: its tags (none = DEFAULT)
    char declSmiley = 0;         // `my Int:D $x` / `:U` / `:_` (explicit or `use variables`); 0 = none
    bool declSmileyImplicit = false;
    const struct Expr* declWhereExpr = nullptr; // …the constraint itself (owned by declWhereOwn)
    std::shared_ptr<struct Expr> declWhereOwn;
    bool declBare = false;       // the statement is ONLY this declaration (no initializer)
    bool declHasWhere = false;   // `my Int:D $x where …` — Rakudo asks no initializer then // …and it came from `use variables`, not the declaration
    bool declMyConstant = false; // `my constant` — lexical only; a bare/`our` constant is also a package symbol
    bool declInCode = false;     // a constant written in a routine or a block, which its code enters many times
    std::shared_ptr<struct Value> constOnce;   // …and what it holds, once made (Interpreter::nestedConstant; not serialized)
    std::string readType;        // a USE's: the type the nearest declaration of its name gave it (VarExpr::lexResolved)
    char readSmiley = 0;         // …and its `:D`/`:U`, and its `where` (a compiled store checks them: Codegen::scalarStore)
    std::shared_ptr<struct Expr> readWhereOwn;
    std::string containerIs;     // `my %h is Set` — the container type trait (Set/Bag/Mix…)
    std::string containerOf;     // `my %h is Bag[Int]` — the container's key-type parameter
    ExprPtr declShape;           // shaped array `my @a[3]` / `my @a[2;2]`: the dimension list
    // `my BinaryHeap::MinHeap[{ … }] $h` — the declared type PARAMETERIZED with
    // something that is not a plain type list. declType holds the group's source
    // text, which is right for `CArray[uint8]` (a name the runtime knows) and a
    // fiction for anything else, so the type is also kept as the expression
    // `Type[args]` and evaluated at declaration time to get the real type object.
    ExprPtr declTypeExpr;
    bool namedBind = false;      // `my (:@a, :@b) := %h` — binds the RHS hash's value by bare name
    std::string pseudoPkg;       // `MY::<$x>`: which pseudo-package (VarExpr::viaPseudoPkg), for the rules that differ per package
};
// What a VarExpr with no VarDeclInfo reads: every field at its default.
inline const VarDeclInfo kNoDeclInfo{};

// Does a LETTER start the identifier at byte i of a variable's name — at i = 1,
// the byte after the sigil? Then it is a plain name (`$x`, `$ч`, `$é`, `$𝐚`)
// and not a twigil or a special (`$*x`, `$!x`, `$/`). Twigils and specials are
// ASCII punctuation, and the lexer lets only a letter start a name at a byte
// >= 0x80, so such a byte always starts one; the exception is the match cursor
// `$¢` (U+00A2, C2 A2), a special like `$/`. `_` is the caller's to decide,
// with or without `$_` itself. `ascii::isalpha` here took `$ч := …` for a
// special: it copied where it should have bound.
// A routine named as a value: `&return`, `&foo`, `infix:<o>`. Some of these the
// engine answers with an undefined Any it calls as a coercion (an identity), so
// a store into an `&` container keeps that as it was (#301) rather than taking
// it for a Nil, which resets the container to (Callable).
inline bool routineRefExpr(const Expr* e);
inline bool nameLetterAt(const std::string& n, size_t i) {
    const unsigned char c = (unsigned char)n[i];
    if (c < 0x80) return ascii::isalpha(c);
    return !(c == 0xC2 && (unsigned char)n[i + 1] == 0xA2);
}
// Does this first byte start a TYPE name rather than a native one? The engine
// reads an upper-case ASCII letter as a type (`Int`, `Foo`) and a lower-case
// one as a native (`int`, `str`, `num64`, `buf8`). Every native is ASCII, so a
// letter beyond ASCII (`Еоо`, `Éa`, `甲`, `𝐀`) always names a type; under
// `ascii::isupper` alone, `my Еоо $x` declared an untyped `$x`.
inline bool typeNameLead(unsigned char c) { return ascii::isupper(c) || c >= 0x80; }
bool isNativeTypeName(const std::string& n);   // InterpreterModules.cpp
bool programDeclaresType(const std::string& n);  // …and is `n` a class the running program declares (`class long`)?
// Is `t`, the type a variable, attribute or parameter is declared with, one
// whose stores are checked by name and whose unset value is its type object?
// Any type but a native (its store converts on a lane of its own) and a type
// capture (`::T`). Not by the case of its first letter: `class foo_t`, `buf8`,
// a lowercase subset or role are types like any other (#280), and a class the
// program declares under a native's name (`class long`) is that class.
inline bool nominalDeclType(const std::string& t) {
    return !t.empty() && (typeNameLead((unsigned char)t[0]) ||
                          (t[0] != ':' && (!isNativeTypeName(t) || programDeclaresType(t))));
}
// An anonymous `my $`'s slot, `$` + "\x01anonN" (Parser's freshAnonSlot): a
// plain scalar no source text can name, so the lanes and kernels that take a
// `my $x` take it too (rakudo#1416)
inline bool anonScalarSlot(const std::string& n) { return n.size() > 6 && n.compare(0, 6, "$\x01" "anon") == 0; }

struct VarExpr : Expr {
    std::string name; // includes sigil
    bool declare = false;        // `my $x` style declaration
    // Was this `$_` SYNTHESIZED by the parser for a bare `.method`? Rakudo
    // spells that `Term::TopicCall` and a written-out `$_.method` an
    // `ApplyPostfix`, and the two DEPARSE identically — so a view that guessed
    // would answer a different tree for the same program depending on how it
    // happened to be written. Rides the padding beside `declare`; sizeof is
    // unchanged.
    bool synthTopic = false;
    // Read in a HEREDOC body whose marker line closed this many blocks after
    // the opener (`sub f() { my $a; qq:to/END/ }` then `$a` on the next line):
    // the body is parsed where the line ENDS, so the name must be declared
    // that many scopes out (DeclCheck; S02-literals/heredocs.t).
    unsigned char heredocOuter = 0;
    bool nativeStrRead = false;  // names a `my str $x`: a read goes out marked native, a store is Interpreter::nativeStrStore
    // A read of a variable DECLARED as a native int (`my int $x`, `int $p`,
    // `my uint8 $b`), resolved lexically by the parser: the nearest declaration
    // of the name wins, so an untyped `is rw` parameter bound to a native is
    // not one. Integer operators on it are the native, wrapping candidates.
    bool nativeIntRead = false;
    bool nativeNumRead = false;  // …and the same for a variable declared `num` / `num64`
    // …and any `$` use the parser resolved to a lexical declaration (its type,
    // if it was declared with one, is d().readType): what a compiled store into
    // it checks and resets to (Codegen::scalarStore)
    bool lexResolved = false;
    // …and resolved to a typed, read-only `$` PARAMETER (`Channel $in`):
    // Rakudo binds that to the value itself, in no Scalar, so `for $in`
    // iterates what a Channel, a Supply or a Match lists (issue #146)
    bool bareParam = false;
    bool pkgSymbol = false;      // `Foo::<bar>` — a package symbol-table slot; assigning autovivifies it
    // Written as a pseudo-package lookup (`MY::<$x>`, `LEXICAL::<$y>`): a MISS is
    // an answer, not a compile error. Rakudo hands back Nil before 6.e and a
    // Failure from 6.e on; a bare `$x` that is not declared stays fatal.
    bool viaPseudoPkg = false;
    bool processScoped = false;  // written `PROCESS::<$x>` / `$PROCESS::x` — assignment
                                 // installs into the PROCESS scope, not the current one
    bool ownDecl = false;        // dp (below) is this node's own block, freed with it
    // Pad resolution (PADS-PLAN.md): filled once by resolvePads when this
    // reference is dominated by a declaration of its owner or of an inline
    // block inside it. padOwner is that PadLayout's ADDRESS: compared against
    // the frames' layouts, and read through (Interpreter::padOwnerLayout) only
    // once a frame carrying it has matched, or by a thread that came through
    // resolvePads for this owner — so DecidedOnce's relaxed ordering is
    // enough: a reader seeing a stale pair fails the compare and takes the
    // map path. A layout outlives every frame carrying it (frames own a
    // shared_ptr; an owner's is cached, a block's held by its Block).
    DecidedOnce<int> padSlot{-1};
    DecidedOnce<const void*> padOwner{nullptr};
    // Derived from `name`, filled at construction so it is read-only at run time
    // (no lazy fill, so no race under RAKUPP_PARALLEL, and nothing to serialise —
    // a deserialised node runs the same constructor). The attribute paths rebuilt
    // both of these with substr on EVERY read and write, and the write path did it
    // inside the MRO walk: two std::string allocations per attribute access.
    //   attrBare — `$!x` / `@.x` → "x", the key attrs is stored under
    //   attrTwin — `@!x` → "@x", the sigil-disambiguated twin the paths try first
    std::string attrBare, attrTwin;
    // a `$!x` / `$.x` read's lane (Interpreter::attrReadLane): -1 undecided, 0 none,
    // 1 `$!x`, 2 `$.x`; and what it has learned of the classes read there
    mutable DecidedOnce<signed char> attrLane{-1};
    mutable SiteCache attrSite;
    // …where the attribute sits in an object of a known layout, and what an
    // assignment to `$!x` has learned of each class (selfAttrLvalueLane: SPEED-PLAN S2)
    mutable SlotMemo attrSlot;
    mutable SiteCache attrLvSite;
    // Idempotent, and called from BOTH places a VarExpr gets its name: the
    // constructor, and the AST-cache reader — which default-constructs the node
    // and assigns `name` afterwards, so a deserialised node would otherwise carry
    // an empty cache and every attribute read in a precompiled module would miss.
    void syncAttrCache() {
        attrBare.clear(); attrTwin.clear();
        if (name.size() > 2 && (name[1] == '!' || name[1] == '.')) {
            attrBare = name.substr(2);
            if (name[0] != '$') attrTwin = std::string(1, name[0]) + attrBare;
        }
    }
    // A READ of this name goes straight to its lookups: no pseudo-package and
    // none of the spellings eval answers by name first (`CORE-SETTING-REV`,
    // `&CORE::…`). 1 yes, 0 no, -1 not yet decided (see eval's VarExpr arm).
    mutable DecidedOnce<signed char> plainRead{-1};
    // The declaration's fields (VarDeclInfo), or the shared defaults when the
    // node has none of its own: never null, so d() is one load (a null test
    // there cost a typed declaration ~100 instructions over its field reads).
    // dm() is for writing, and gives the node its own block the first time.
    // Ownership is the flag, not a comparison with &kNoDeclInfo, which a
    // shared-library build may hold a copy of per library.
    VarDeclInfo* dp = const_cast<VarDeclInfo*>(&kNoDeclInfo);
    const VarDeclInfo& d() const { return *dp; }
    VarDeclInfo& dm() { if (!ownDecl) { dp = new VarDeclInfo(); ownDecl = true; } return *dp; }
    bool hasDecl() const { return ownDecl; }
    explicit VarExpr(std::string n): Expr(NK::VarExpr), name(std::move(n)) { syncAttrCache(); }
    ~VarExpr() override { if (ownDecl) delete dp; }
    VarExpr(const VarExpr&) = delete;
    VarExpr& operator=(const VarExpr&) = delete;
};
// Whether `v` names a `my str`: its slot has no width to say so, as an `int`'s has
inline bool isNativeStrVar(const VarExpr* v) {
    return v->nativeStrRead || (v->declare && v->name[0] == '$' && v->d().declType == "str");
}

// bareword used as a term (type name, enum, sub w/o parens handled separately)
struct NameTerm : Expr {
    std::string name;
    std::string ofType; // type parameters for `Array[Int]` / `Hash[Int,Str]` (comma-joined)
    int defConstraint = 0; // type smiley: 1 = `:D` (defined), 2 = `:U` (type object)
    bool noAutoQuote = false; // a slang's sigilless variable (Slang::Emoji's 👍): `👍 => v` keys on its VALUE
    // set only on the throwaway NameTerm a ::($name) lookup builds: an unknown
    // name must throw X::NoSuchSymbol there, never mint a stub type object.
    // Parsed and serialized nodes keep the default.
    bool symbolicStrict = false;
    // `$?PACKAGE` / `$?MODULE`: the enclosing package ITSELF — a lexical `my package`
    // that no global lookup finds still answers as its type (S10-packages/scope.t)
    bool pkgSelf = false;
    // Whether `name` is a CORE enum member (coreEnumValue) / a core type name
    // in evalRareExpr's list — questions of the name alone, asked on every
    // mention of a class otherwise: 1 yes, 0 no, -1 not yet asked.
    mutable DecidedOnce<signed char> coreEnum{-1};
    mutable DecidedOnce<signed char> coreType{-1};
    // …and, once coreEnum is 1, the member itself (a `const Value*` into
    // coreEnumValueRef's table, which is never freed). eval answers it from here
    // while no scope has bound a core enum member's name
    // (g_coreEnumNameBound); otherwise the scope is asked first, as before.
    mutable PublishedOnce<const void*> coreVal{nullptr};
    // …and for a core type name past that list (`WhateverCode`, `DateTime`):
    // the symbol generation + 1 under which evalRareExpr answered its type
    // object, which eval answers again while no scope has bound such a name
    // (g_boundTypeMask). 0: not yet, or not a name answered that way.
    mutable DecidedOnce<uint64_t> typeMemo{0};
    mutable DecidedOnce<uint64_t> typeTerm{0};   // whether it can only be a type (Interpreter::termNamesType)
    // SPEED-PLAN S1: the same as Call::sealedName, for a type the sealed program
    // declares only at its top level; the slot keeps that type object
    bool sealedName = false;
    mutable PublishedOnce<Value*> sealedSlot{nullptr};
    explicit NameTerm(std::string n): Expr(NK::NameTerm), name(std::move(n)) {}
};

struct ListExpr : Expr {
    std::vector<ExprPtr> items;
    bool parenned = false; // came from `( … )` → a distinct nested list, not a comma-chain to merge into
    bool semicolon = false; // `( a; b )` semicolon-list: each item is one segment's value (multidim)
    bool userComma = false; // the program declares its own `infix:<,>` — eval asks it first
    bool fromSignature = false; // `my :($a, $b) := …` — binding it checks the arity, as a signature does
    ListExpr(): Expr(NK::ListExpr) {}
};

// symbolic reference: `::($name)` — look up a symbol at runtime by its (string) name.
// `pkg` holds an optional package qualifier: `Foo::($bar)` → pkg="Foo".
struct SymbolicRef : Expr {
    ExprPtr nameExpr;
    std::vector<ExprPtr> segs; // trailing `::seg` path parts (literal StrLit or dynamic `::(…)`)
    std::string pkg;      // optional package qualifier `Foo::($bar)` → "Foo"
    std::string sigil;    // sigil form `$::(…)`/`@::(…)`/`%::(…)`/`&::(…)`; empty = bare `::(…)`
    bool globalStash = false;   // `GLOBAL::{EXPR}`: a READ of GLOBAL's table (a missing key is Any)
    SymbolicRef(): Expr(NK::SymbolicRef) {}
};

struct ArrayLit : Expr { // [ ... ]  or a word-list < ... > / qw
    std::vector<ExprPtr> items;
    bool isList = false; // word-lists are flattening Lists; bracket [..] literals are not
    bool fromCommaList = false; // [a, b] / [x,]: members are ITEMS — a List member stays one element
    ArrayLit(): Expr(NK::ArrayLit) {}
};

struct HashLit : Expr { // { key => val, ... } hash constructor
    std::vector<ExprPtr> items;
    HashLit(): Expr(NK::HashLit) {}
};

struct Assign : Expr {
    ExprPtr target;
    std::string op; // "=", "+=", ":=" ...
    ExprPtr value;
    // TARG lever A: 1 = this node is `$padvar = EXPR` with a plain scalar
    // target (non-declare, no coercion) — eligible for the simple-assign
    // lane, subject to the per-activation slot checks. Decided once.
    // 6 = `my $x = EXPR` with no type, trait or constraint on the
    // declaration and an EXPR that has no side effects (declLaneRhs).
    // 16 = the same declaration with a method call on the right (declCallLane).
    DecidedOnce<signed char> simpleSlot{-1};
    // a compound assignment to a CONSTRAINED `$` variable is type-checked
    // (Interpreter::compoundCheckSlot): -1 undecided, 0 no, 1 nominal type,
    // 2 coercion / `where` / subset. Lexical, so decided once.
    DecidedOnce<signed char> typedCheck{-1};
    // 1 when evalAssignInner guards this store so a next/last/redo/return on
    // the right side's path may go cooperative (coopStoreShape): -1 undecided.
    DecidedOnce<signed char> coopStore{-1};
    // `=$=` / `=@=` / `=%=` — assignment with the container semantics named by the
    // operator rather than by the target's sigil. The parser rewrites `op` to "="
    // and records the sigil here, so every `op == "="` test downstream still holds.
    char containerSigil = 0;
    // the program declares its OWN `infix:<op>` for this compound operator
    // (`multi sub infix:<+=>(… is rw, …)`): evalAssign calls it (parse-time
    // flag, so the common `$x += 1` pays nothing)
    bool userOp = false;
    // written `×=` `÷=` `−=`: see uniOpWritten (in the padding after userOp)
    bool uniSpelled = false;
    Assign(): Expr(NK::Assign) {}
    // The name `op` was written with (`×=` for an `*=` written so).
    inline const std::string& written() const;
};

// `×` `÷` `−` `≤` `≥` `≠` (and `×=` `÷=` `−=`) name operators of their own —
// `&infix:<×>` is bound, shadowed and given candidates apart from `&infix:<*>`
// — over the same BUILT-IN as `*` `/` `-` `<=` `>=` `!=`. The lexer reads them
// as the ASCII spelling and the parser marks the node (Binary::uniSpelled,
// Assign::uniSpelled), so the built-in runs under the ASCII name while a user
// operator is looked up under the written one. A metaop carries the written
// name in its op string instead (`[×]`, `Z×`, `>>×>>`), folded by uniOpAscii
// where the built-in runs.
//
// The written name for ASCII `op` (`*` → `×`, `*=` → `×=`), or null.
inline const std::string* uniOpWritten(const std::string& op) {
    static const std::string kW[] = {"\xC3\x97", "\xC3\xB7", "\xE2\x88\x92",          // × ÷ −
                                     "\xE2\x89\xA4", "\xE2\x89\xA5", "\xE2\x89\xA0",  // ≤ ≥ ≠
                                     "\xC3\x97=", "\xC3\xB7=", "\xE2\x88\x92="};      // ×= ÷= −=
    if (op.size() == 1) switch (op[0]) {
        case '*': return &kW[0]; case '/': return &kW[1]; case '-': return &kW[2];
        default: return nullptr;
    }
    if (op.size() == 2 && op[1] == '=') switch (op[0]) {
        case '<': return &kW[3]; case '>': return &kW[4]; case '!': return &kW[5];
        case '*': return &kW[6]; case '/': return &kW[7]; case '-': return &kW[8];
        default: return nullptr;
    }
    return nullptr;
}
// …and back: the ASCII built-in a name spelled so stands for, or null. One
// byte rejects every ASCII operator.
inline const char* uniOpAscii(const std::string& op) {
    if (op.size() < 2 || op.size() > 4 || (unsigned char)op[0] < 0xC3) return nullptr;
    static const char* const kPairs[][2] = {
        {"\xC3\x97", "*"}, {"\xC3\xB7", "/"}, {"\xE2\x88\x92", "-"},
        {"\xE2\x89\xA4", "<="}, {"\xE2\x89\xA5", ">="}, {"\xE2\x89\xA0", "!="},
        {"\xC3\x97=", "*="}, {"\xC3\xB7=", "/="}, {"\xE2\x88\x92=", "-="}};
    for (auto& p : kPairs) if (op == p[0]) return p[1];
    return nullptr;
}
// The name with any such spelling folded: what a built-in kernel is asked for.
inline std::string uniOpFold(const std::string& op) { const char* a = uniOpAscii(op); return a ? a : op; }
inline const std::string& Assign::written() const {
    const std::string* w = uniSpelled ? uniOpWritten(op) : nullptr;
    return w ? *w : op;
}

struct Binary : Expr {
    std::string op;
    ExprPtr lhs, rhs;
    bool parenned = false; // written `( … )`: a junction chain does not continue through it
    bool curryClosed = false; // written `(( … ))`: a WhateverCode it builds is finished
    // eval-dispatch cache: -1 unknown, 0 needs a special-cased handler, 1 is a
    // plain operator that goes straight to eval-both-operands + applyArith.
    // (Computed once; a benign same-value race under RAKUPP_PARALLEL.)
    mutable DecidedOnce<signed char> simpleOp{-1};
    // Which of evalBinary's special-cased arms answers `op` (binaryArm in
    // InterpreterCore.cpp): -1 not yet decided, 0 none — so `~~` and `|` skip
    // the ~100 string tests of the arms above theirs. Same race note as simpleOp.
    mutable DecidedOnce<signed char> specialArm{-1};
    // Fast-path SHAPE, decided once from the syntax and cached here: -1 not yet
    // looked at, 0 none, 1 `$var OP literal`, 2 `literal OP $var`,
    // 3 `$var OP $var`. litVal holds the literal's Value for shapes 1 and 2.
    //
    // Only the SHAPE is cached — never the variable, never its value. Both are
    // looked up, and type-checked, on every evaluation. A literal cannot change,
    // so building it once is safe.
    //
    // litVal is a raw pointer that is never freed once published: the node
    // outlives every evaluation, so there is nothing to reclaim before exit, and
    // unlike a re-assigned shared_ptr it cannot be yanked out from under a
    // reader under RAKUPP_PARALLEL. void* keeps Value out of Ast.h, the dodge
    // the Rat literal cache uses.
    //
    // PublishedOnce, not DecidedOnce: the pointer is only half the story, and a
    // reader has to see the Value it points at as well. See PublishedOnce above
    // — with relaxed ordering this raced on arm64, and a racing double-build now
    // frees the loser instead of leaking it.
    mutable DecidedOnce<signed char> fastShape{-1};
    // A numeric SUBTREE the interpreter evaluates without building a Value at
    // each node (Interpreter::typedTreeValue): -1 not yet looked at, 0 no,
    // 1 yes, 2 yes and both operands literals (`1/3`), whose Value is built
    // once into litVal and shared while no operator shadows this one. Only
    // the shape is decided once; every leaf is read and its type
    // checked on every evaluation. typedMiss counts evaluations in a row the
    // leaves did not allow it, and retires the handler past a limit. (In the
    // padding before litVal: sizeof(Binary) is unchanged.)
    mutable DecidedOnce<signed char> typedTree{-1};
    mutable DecidedOnce<unsigned char> typedMiss{0};
    // written `×` `÷` `−` `≤` `≥` `≠`: see uniOpWritten (the last padding byte
    // before litVal, so sizeof(Binary) is still unchanged)
    bool uniSpelled = false;
    mutable PublishedOnce<const void*> litVal{nullptr};
    Binary(): Expr(NK::Binary) {}
    // The name `op` was written with: what a user operator is looked up by.
    const std::string& written() const {
        const std::string* w = uniSpelled ? uniOpWritten(op) : nullptr;
        return w ? *w : op;
    }
};

struct Unary : Expr {
    std::string op;
    bool postfix = false;
    bool fatalExempt = false; // see Call::fatalExempt (and fatalPrefix)
    ExprPtr operand;
    // Which part of evalUnary answers `op` (unaryPath in InterpreterCore.cpp),
    // decided on the first evaluation and cached here: -1 not yet decided. It
    // lets `$i++` skip the ~40 arms that each compare `op` to their own spelling.
    // (A benign same-value race under RAKUPP_PARALLEL, like Binary::simpleOp.)
    mutable DecidedOnce<signed char> evalPath{-1};
    Unary(): Expr(NK::Unary) {}
};

struct Call : Expr { // sub call by name: foo(args)  or  foo args
    std::string name;
    ExprPtr callee;     // when invoking a code expression: $code(...)
    std::vector<ExprPtr> args;
    // Was it written WITH parentheses? Rakudo keeps two classes apart on
    // exactly this — `Call::Name` and `Call::Name::WithoutParentheses` — so
    // `.AST` cannot answer without the bit, and the listop spelling is the
    // commoner one: 1,571 of raku-corpus's 1,870 programs contain it. Never
    // read at eval. It is the one of P1's four surface facts that does not fit
    // in existing padding, and it is paid once per Call at PARSE time.
    bool parenned = false;
    bool dotAmp = false;   // `inv.&code` — a method-shaped call, so a WhateverCode curry runs on through it
    bool fatalExempt = false; // in a boolean/definedness context: `use fatal` leaves its Failure alone
    // The LEXICAL LOOKUP KEY for `name` — "&" + name. evalCall resolves every
    // named call through `find("&" + c->name)`, so the concatenation ran on
    // each of fib's 1.6M calls only to produce the same four bytes again.
    // Published once, like closedPat: payload is an immutable heap std::string,
    // derived from `name`, so nothing serialises it — it refills on first use.
    mutable PublishedOnce<const void*> ampName{nullptr};
    // Whether a type the program declared carries `name`, as of a registry
    // generation: (generation << 1) | answer. See declaredTypeOutranksRoutine,
    // which asked three hash maps on every call before this cached it.
    mutable std::atomic<uint64_t> typeRegProbe{~0ull};
    // Whether `name` is one of the forms evalCall answers by NAME before any
    // routine lookup (`CORE::…`, temp, let, take-rw, lazy, `infix:<…>`,
    // __stash__, cas, undefine, `atomic-…`): 1 yes, 0 no, -1 not yet decided.
    // See callSpecialName; a plain call skips every one of those compares.
    // (2 and 3: none of them, and a `so` or a `not` of one operand: soNotLane.)
    mutable DecidedOnce<signed char> specialName{-1};
    mutable DecidedOnce<signed char> placeArgs{-1};   // an argument is a place found by running code (HeldPlaces.cpp)
    // SPEED-PLAN S1: in a SEALED main program, a name every declaration of which
    // is at the unit's top level (markSealedNames, SealReport.cpp). Its routine
    // lives in the program's root scope for good, so the first look-up that
    // finds it THERE keeps the slot and every later call reads it (evalCall).
    bool sealedName = false;
    mutable PublishedOnce<Value*> sealedSlot{nullptr};
    Call(): Expr(NK::Call) {}
};

inline bool callSpecialName(const Call* c) {
    signed char v = c->specialName;
    if (v >= 0) return v == 1;
    const std::string& n = c->name;
    const bool s = n.compare(0, 6, "CORE::") == 0 || n.compare(0, 7, "infix:<") == 0 ||
                   n.compare(0, 7, "atomic-") == 0 || n == "temp" || n == "let" || n == "take-rw" ||
                   n == "lazy" || n == "__stash__" || n == "cas" || n == "undefine";
    const NK k = c->args.size() == 1 && c->args[0] && !c->callee && !c->dotAmp ? c->args[0]->kind : NK::Pair;
    const bool operand = k == NK::VarExpr || k == NK::MethodCall || k == NK::Index || k == NK::Call || k == NK::SelfTerm;
    c->specialName = s ? 1 : operand && n == "so" ? 2 : operand && n == "not" ? 3 : 0;
    return s;
}

// `&name` for a Call, built at most once per node (see Call::ampName). A caller
// on the losing side of the race frees its own copy and uses the winner's.
inline const std::string& callAmpName(const Call* c) {
    if (const void* p = c->ampName.get()) return *static_cast<const std::string*>(p);
    auto* mine = new std::string("&" + c->name);
    const void* won = c->ampName.publish(mine);
    if (won != mine) delete mine;
    return *static_cast<const std::string*>(won);
}

// A call that can DEFINE SYMBOLS a static walker cannot see: EVAL compiles new
// code into the caller's scope, EVALFILE is EVAL over a file. The sub form and
// the method form both count. Four walkers consult this rule — the flat-scan
// guard, Lint, DeclCheck, SlimScan — and each used to spell its own subset
// (the flat-scan guard missed $path.EVALFILE, Lint missed the method form).
inline bool nameEvalsCode(const std::string& n) { return n == "EVAL" || n == "EVALFILE"; }

// The "method" of a hyper INVOCATION, `@c».(args)`: a MethodCall with this
// name and `hyper` set calls each element rather than naming a method on it
// (hyperMethodEach). The leading \x01 keeps it out of any user's namespace.
inline constexpr const char kHyperInvoke[] = "\x01invoke";

struct MethodCall : Expr {
    bool fatalExempt = false; // see Call::fatalExempt
    ExprPtr inv;
    std::string method;
    std::string methodQual; // `$obj.Class::method` — dispatch to Class's method, past any override
    ExprPtr methodExpr; // indirect call $obj."$name"() — method name computed at runtime
    std::vector<ExprPtr> args;
    bool maybe = false; // .?
    char allMode = 0;   // .+ / .* — every candidate's result, as a List
    bool bang = false;  // $obj!priv — private-method call syntax
    bool mutate = false; // .= mutating call
    bool hyper = false;  // >>.method  (apply to each element)
    bool meta = false;   // .^method  (metamodel call, e.g. .^name)
    bool curryClosed = false; // written in DOUBLE parens: a method call on it does not extend a WhateverCode
    // `$x.name` with nothing else about it — no arguments, no `.^`/`!`/`».`/
    // `.?`/`.+`/`.=`, no computed or qualified name: such a call may be an
    // attribute ACCESSOR, answered before evalMethodCallExpr's special arms.
    // -1 undecided, 0 no, 1 yes (decided once, from the syntax)
    mutable DecidedOnce<signed char> plainShape{-1};
    // `(1, 2).map({ … })`: a reader whose invocant yields bare values (the `for`
    // loop's test, immutableLoopSource), so its block binds values, not
    // containers (bareReaderBlocks). -1 undecided, 0 no, 1 yes (from the syntax)
    mutable DecidedOnce<signed char> bareReader{-1};
    // `….map(…).grep(…).first` — a `.first`/`.head` whose invocant is a plain
    // one-argument map/grep: the links below it are built lazily, so a block
    // runs only for what the consumer reads (evalMethodCallExpr's lazy chain).
    // -1 undecided, 0 no, 1 yes (decided once, from the syntax)
    // A call none of evalMethodCallExpr's special arms is written for — no
    // `.^`/`».`/`.?`/`.+`/`.=`, no computed or qualified name, none of the names
    // they test — which fatalCheckedMethodCall takes without them (leanCallShape).
    // -1 undecided, 0 no, 1 yes, 3 yes and a `.defined` or an `.isa`, 5 yes and
    // a `.value` or a `.key`; 2 is a `.WHAT`, `.DEFINITE` or `.^name` of a
    // variable (decided once, from the syntax)
    mutable DecidedOnce<signed char> leanCall{-1};
    // …and, of a call that is 1 there, the built-in method it may be answered
    // as without the method chain: 0 none, else the lane (CoreLanes.cpp).
    // Decided before leanCall is, from the name and the argument as written.
    mutable DecidedOnce<signed char> coreLane{0};
    // …and 1 while that lane is asked with the invocant read where it stands:
    // a variable with a pad slot, at a call that has not met an object there
    mutable DecidedOnce<signed char> laneInPlace{0};
    mutable DecidedOnce<signed char> places{-1};   // …the invocant (1), an argument (2)
    mutable SiteCache site;   // …and what such a call has learned of its invocants' classes (Interpreter::siteMethodCall)
    // SPEED-PLAN S2: where the attribute `.method` names sits in an object of a
    // known layout (read or written), and what `$obj.name = V` has learned of
    // each class (attrLvalueLane)
    mutable SlotMemo slot;
    mutable SiteCache lvSite;
    // SPEED-PLAN S3a: the loop a `.map`/`.grep` chain read whole is (a
    // ChainPlan, ChainKernel.h), noChainPlan() for a call that is none, null undecided
    mutable PublishedOnce<void*> chainPlan{nullptr};
    bool eagerList = false;   // …the right side of an `@x = …`, read whole (markEagerChains, at start-up; not kept in the AST cache)
    MethodCall(): Expr(NK::MethodCall) {}
};

// A prefix operator that `use fatal` reaches: a call in Rakudo, which can hand
// back a Failure (`+"a"`); `?`, `!`, `so` and `not` test one
inline bool fatalPrefix(const Unary* u) {
    return !u->postfix && !u->fatalExempt && (u->op == "+" || u->op == "-" || u->op == "~" || u->op == "^");
}

struct Index : Expr { // base[idx] or base{key}
    ExprPtr base;
    ExprPtr index;
    bool isHash = false;
    bool multiDim = false; // @a[X;Y]: index is a ListExpr of dims, sliced level-by-level
    bool zen = false;          // an adverbed ZEN slice `%h{}:k` / `@a[]:v` (its index is a stand-in Whatever)
    bool semicolonSub = false; // %h{a;b;c}: a `{; }` multidim brace subscript (parsed as nested Index)
    // `%h<a>` against `%h{'a'}` — Rakudo keeps them apart
    // (`Postcircumfix::LiteralHashIndex` against `HashIndex`) and the two mean
    // the same thing, so only the spelling the parser saw can tell the view
    // which to build. Rides the hole after `semicolonSub`; sizeof unchanged.
    bool angleKey = false;
    bool fatalExempt = false; // see Call::fatalExempt: a subscript is a call (`postcircumfix:<[ ]>`)
    bool coreOnly = false;    // the built-in subscript itself: no user `postcircumfix` is asked again (never parsed)
    std::string adverb; // :exists / :delete / :k / :v / :kv / :p  (may start with '!')
    // Fast-path shape for `@arr[$i]` / `@arr[0]`, decided once from the syntax:
    // -1 not yet looked at, 0 none, 1 plain lexical base with a plain lexical
    // index, 2 plain lexical base with an integer literal index, 3 a multidim
    // `@m[$i; 2]` of plain lexicals and literals (shapedLaneShape). Same rule as
    // Binary::fastShape — the SHAPE is cached, never the container or the index
    // value, both of which are read and checked on every evaluation.
    mutable DecidedOnce<signed char> fastShape{-1};
    mutable DecidedOnce<signed char> placeRuns{-1};   // placeRuns(), HeldPlaces.cpp
    mutable DecidedOnce<long long> litIdx{0}; // the constant subscript, for shape 2 (same value from every thread)
    Index(): Expr(NK::Index) {}
};

// A call in a BOOLEAN or DEFINEDNESS context — `f() // 0`, `if f()`, `?f()`,
// `so f()`, `defined f()` — tests its Failure rather than using it, so
// `use fatal` leaves the Failure alone there (S04-exceptions/fail.t). A
// subscript and a prefix operator are calls too (`postcircumfix:<[ ]>`).
inline void markFatalExempt(Expr* e) {
    if (!e) return;
    if (e->kind == NK::Call) static_cast<Call*>(e)->fatalExempt = true;
    else if (e->kind == NK::MethodCall) static_cast<MethodCall*>(e)->fatalExempt = true;
    else if (e->kind == NK::Index) static_cast<Index*>(e)->fatalExempt = true;
    else if (e->kind == NK::Unary) static_cast<Unary*>(e)->fatalExempt = true;
}

struct Ternary : Expr {
    ExprPtr cond, then, els;
    Ternary(): Expr(NK::Ternary) {}
};

// nqp:: compatibility subset (see docs/dev/MODULE-FINDINGS.md #4b). These nodes
// exist ONLY when the parser saw `use nqp` and met an nqp::op call — programs
// that never use nqp build no such node and pay nothing anywhere.
enum class NqpOpc : uint16_t {
    // lazy forms (args evaluated by the op itself)
    Stmts, While, Until, IfNull,
    // int ops (int64 semantics, no bignum promotion)
    IseqI, IsneI, IsltI, IsleI, IsgeI, IsgtI, AddI, SubI, MulI, BitandI,
    BitorI, BitxorI, BitshiftlI, BitshiftrI,
    // num ops
    IseqN, IsneN, AtposN,
    // buffer read/write (flag = size|endian, MoarVM encoding)
    ReadUInt, ReadInt, ReadNum, WriteUInt, WriteInt, WriteNum,
    Slice, Decode, SetElems, BindposN, AddBigI,
    // identity/box helpers
    Decont, P6BoxS, Can,
    // string ops
    Ordat, Eqat, Substr, Chars, Concat, Join, Index, Chr,
    StrFromCodes, StrToCodes, FindNotCClass, IsCClass,
    // list ops
    List, ListI, ListS, Elems, Atpos, AtposI, Bindpos, BindposI,
    Push, PushI, PushS, PopS, ShiftI, Splice,
    // hash ops
    Hash, Bindkey, Atkey, ExistsKey, DeleteKey, IsNull,
    // object/meta ops
    Create, Istype, Getattr, Bindattr, P6BindAttrInvRes, P6ScalarWithValue,
    Null, IsNanOrInf,
    // appended (AST-cache safe): the AttrX::Mooish surface
    What, IsList, IsCont, IsTrue, IsConcrete, P6Definite, CloneOp, Shift, LockOp, UnlockOp,
    // appended: raw file handles (Crypt::Random reads /dev/urandom this way)
    OpenFh, ReadFh, CloseFh,
    // appended: nqp::stat / nqp::lstat — Path::Finder's whole stat-matcher
    // surface (.inode/.device/.uid/.gid/.nlinks/…) and its symlink-loop guard
    Stat, Lstat,
    // appended: nqp::getcomp('Raku') — the running compiler as an object. The
    // REPL-sandbox pattern (Jupyter::Kernel, Text::CodeProcessing) asks for it
    // and hands it straight to REPL.new.
    GetComp,
    // appended: identity (`nqp::eqaddr($x, IterationEnd)` — Hash::int's STORE
    // loop), the native-kind probe AttrX::Mooish sizes attribute storage by,
    // and the Unicode property trio Text::MiscUtils measures display width
    // with (`unipropcode('East_Asian_Width')` then `getuniprop_str($ord, $code)`).
    Eqaddr, ObjPrimSpec, UniPropCode, GetUniPropStr, GetUniPropBool, GetUniPropInt,
    HllBool,   // nqp::hllbool($i) — a Raku Bool from a native truth value (Hash::int's EXISTS-KEY)
    // appended: the case- (and mark-) insensitive searches has-word scans with
    Indexic, Indexicim, Indexim,
    // appended: nqp::sha1($str) — App::RaCoCo keys its coverage cache on it,
    // and reads the digest back as MoarVM writes it, in UPPERCASE hex
    Sha1,
    // appended: the directory-walk and file-test surface `paths` and
    // `path-utils` (lizmat's, under App::Rak) are written against, plus the
    // small integer/string leaves they and String::Utils reach for
    OpenDir, NextFileDir, CloseDir,           // nqp::opendir / nextfiledir / closedir
    FileReadable, FileWritable, FileExecutable, FileIsLink,
    Handle,                                    // nqp::handle(expr, 'CATCH', handler) — lazy
    IsneS, IseqS, IsltS, IsleS, IsgtS, IsgeS, NotI, ModI, FindCClass,
    StatTime, LstatTime,                       // nqp::stat_time / lstat_time — a Num, not an Int
    Rindex, Flip, Split,                       // string leaves paths / String::Utils reach for
    IsNullS,                                   // nqp::isnull_s — a native str holds no null, so "" stands in
    X,                                         // nqp::x(str, count) — string repetition
    // appended: the integer/list/system leaves lizmat's modules are written
    // against. MoarVM is NOT self-consistent here and the probe is the
    // authority: div_i and div_I FLOOR (-7 div 2 is -4) while mod_i TRUNCATES
    // (-7 mod 2 is -1) — see t/regression/lizmat-nqp-ops.raku.
    DivI, DivBigI, IsneBigI,                   // nqp::div_i / div_I / isne_I
    IsFalse,                                   // nqp::isfalse — the negation of istrue
    Pop, Print, SayOp, TimeOp, ReadLink,       // nqp::pop / print / say / time / readlink
    RepeatWhile, RepeatUntil,                  // lazy: body runs before the test
    // appended: the rest of the bignum `_I` family and the boxing leaves. Every
    // one of these is the bignum-safe spelling of arithmetic rakupp already
    // does correctly, so they delegate to applyArith rather than re-deriving
    // it. NOTE the asymmetry the probe found: mod_I FLOORS (Raku's `%`) while
    // the native mod_i beside it TRUNCATES.
    BoxI, BoxN,
    IseqBigI, IsltBigI, IsleBigI, IsgeBigI, IsgtBigI, CmpBigI,
    CmpS, CmpI,   // three-way compare on a native str / int (-1, 0, 1)
    MulBigI, SubBigI, ModBigI, NegBigI, AbsBigI, PowBigI, GcdBigI, LcmBigI,
    BitandBigI, BitorBigI, BitxorBigI, BitshiftlBigI, BitshiftrBigI,
    IsBigI, ToStrBigI, FromStrBigI, SqrtN,
    // appended: the rest of the Unicode property family, on MoarVM's numbers
    // (unipropcode answers an Int since 2026-10-10 — String::Utils' `my int`)
    UniPvalCode, MatchUniProp, HasUniProp,
    // appended: a BOOTException and its accessors, the op that throws one, and
    // an object's identity as an Int — Red raises its resumable warning
    // through the first, and compares shared ASTs through `where`. Not
    // `GetMessage`: <windows.h> makes that a macro, and BuiltinsNqp.cpp sees
    // it after this header, so `O::GetMessage` named nothing on Windows
    NewException, SetExMessage, SetExType, SetPayload, GetExMessage, GetExType, GetPayload, ThrowOp, Where,
    TimeN,                                     // nqp::time_n — seconds as a Num (GLib::Timeout)
    BaseBigI,   // base_I: an integer written in a base
    Unshift,    // nqp::unshift and its _i/_n/_s spellings
    // appended: the native num family beside the int one, whole — a module that
    // needs one of these needs its neighbours (Point uses five)
    AddN, SubN, MulN, DivN, ModN, NegN, AbsN, PowN, FloorN, CeilN,
    IsltN, IsleN, IsgtN, IsgeN,
    ExpN, LogN, SinN, CosN, TanN, AsinN, AcosN, AtanN, Atan2N, SinhN, CoshN, TanhN,
    InfN, NegInfN, NanN,
    NegI, AbsI, BitnegI, GcdI, LcmI, PowI, BitnegBigI, // the int leaves still missing
    Lc, Uc, Tc, Tclc, Fc,                      // case change on a str
    Eqatic, Eqatim, Eqaticim,                  // eqat ignoring case, marks, both
    Radix, RadixBigI,                          // [value, digits, position] of a number in a str
    Ord,                                       // nqp::ord(str, at = 0)
    GetRUsage, GetHllSym, FindMethod, TryFindMethod,
    Die, Sleep, IsHash,
};
struct NqpOp : Expr {
    NqpOpc op;
    std::vector<ExprPtr> args;
    explicit NqpOp(NqpOpc o): Expr(NK::NqpOp), op(o) {}
};

struct RangeExpr : Expr {
    ExprPtr from, to;
    bool exFrom = false, exTo = false;
    RangeExpr(): Expr(NK::Range) {}
};

struct PairExpr : Expr {
    std::string key;     // used when keyExpr is null (bareword / literal key)
    bool colonForm = false; // written as :key(value) — kept for diagnostics spelling
    bool quotedKey = false; // 'a' => 1 — quoted-key pairs are POSITIONAL args, never named
    bool parenned = false;  // ( :k(v) ) / ( k => v ) — parens make the pair POSITIONAL too
                            // (`%h.push((:$x))` pushes a Pair; `%h.push(:$x)` passes a named arg)
    ExprPtr keyExpr;     // dynamic key, e.g. $var => ... or (expr) => ...
    ExprPtr value;
    PairExpr(): Expr(NK::Pair) {}
};

// A `require` in expression position is a Unary whose operand names the
// module. With a `<&sym …>` list the operand is a Pair marked by this key:
// the name, and the list's words in one string (Parser::requireTail). Not a
// field of Unary: every prefix operator of a program would carry it.
inline constexpr const char* kRequireListKey = "\x01require";
inline Expr* requireOperand(const Unary* u, std::string* words = nullptr) {
    Expr* e = u->operand.get();
    if (!e || e->kind != NK::Pair) return e;
    auto* p = static_cast<PairExpr*>(e);
    if (p->key != kRequireListKey || !p->keyExpr || !p->value || p->value->kind != NK::StrLit) return e;
    if (words) *words = static_cast<StrLit*>(p->value.get())->v;
    return p->keyExpr.get();
}

// The SYNTACTIC half of "is this argument a NAMED one": a bare `k => v` /
// `:k(v)` whose key is a plain identifier. A quoted key, parens around the pair,
// a dynamic key (which leaves `key` empty) or a non-identifier key (`3 => 4`)
// all make it positional. Interpreter's syntacticNamedArg() adds the runtime
// half — that the value really is a Pair — while the PARSER needs the syntactic
// test on its own, for the `;`-segments of an argument list, which discard
// their named arguments. Shared so the two cannot drift apart.
inline bool syntacticNamedPair(const Expr* a) {
    if (!a || a->kind != NK::Pair) return false;
    auto* pe = static_cast<const PairExpr*>(a);
    if (pe->quotedKey || pe->parenned) return false;
    const std::string& k = pe->key;
    // Raku identifiers are Unicode: `:μ(5)` is as much a named argument as `:mu(5)`.
    bool ident = !k.empty() && (ascii::isalpha((unsigned char)k[0]) ||
                                k[0] == '_' || (unsigned char)k[0] >= 0x80);
    for (size_t ci = 1; ident && ci < k.size(); ci++)
        if (!ascii::isalnum((unsigned char)k[ci]) && k[ci] != '-' && k[ci] != '_' &&
            k[ci] != '\'' && (unsigned char)k[ci] < 0x80)
            ident = false;
    return ident;
}

// The Parameter meta-object a parameter's traits mix into, held by the Param
// itself so it survives to every later `.signature.params`. Defined in Value.h,
// which is where a Value is complete; a parameter that no trait ever touched
// never allocates one.
struct ParamMetaBox;

struct Param {
    std::string name;   // includes sigil; empty for anon
    char sigil = '$';
    std::string type;   // type constraint name (for multi-dispatch); "" = unconstrained
    std::string typeShown; // how .raku writes the type when `type` stands in for it:
                           // `::?CLASS $c` in a ROLE binds as Mu but reads `::?CLASS`
    ExprPtr whereExpr;  // `where` constraint (checked in multi-dispatch)
    ExprPtr litVal;     // literal parameter, e.g. MAIN('population') — arg must equal this
    ExprPtr defaultVal; // may be null
    std::string defaultRaku; // pre-rendered default, for a .assuming residual signature
    std::string litRaku;     // …and its pre-rendered literal: such a copy can't own litVal
    const Expr* defaultFrom = nullptr; // …and the default itself, borrowed from the AST, for its `.default`
                             // (priming a named param turns it into `:$a = <primed value>`)
    bool hadWhere = false;   // residual-signature copies can't own whereExpr; remember it was there
    bool typeCapture = false; // `::T $x` — `type` names a type variable, not a real type
    // …and the capture's NAME, kept apart from `type` because a capture may ALSO
    // carry a constraint (`::T Red::Model:U \type`), where `type` is the
    // constraint and this is the name the body reads the bound type back through.
    std::string captureName;
    // `T $y` after `::T $x` in the SAME signature: `type` is the captured type,
    // whatever else of that name exists (set by parseSignature)
    bool typeFromCapture = false;
    // `::T:U $x` / `::T:D` / `::T:_` — the smiley form, a CONSTRAINT that captures
    // nothing. T need not name any type: Rakudo accepts the parameter with no T
    // declared anywhere (YAMLish: `::GrammarType:U :$schema`), so the undeclared-
    // type checks pass it by. Only this parameter: a later `T $y` is still invalid.
    bool typeMayBeUndeclared = false;
    // `CORE::Int $x`: `type` is the SETTING's Int, whatever a scope makes of the
    // short name — DateTime::Timezones writes `CORE::DateTime $self` beside a
    // DateTime of its own — so no lexical lookup re-reads it
    bool typeIsSetting = false;
    std::string namedKey; // external name for `:name($var)` (else = var name)
    bool aliasBoth = false; // `:name(:$var)` — BOTH the alias and the var name bind
    std::vector<std::string> aliasKeys; // nested aliases `:x(:y(:z($a)))` — every layer's key answers
    std::string pod;      // `#= description` trailing declarator pod (drives $*USAGE)
    std::string podTrail, podLead; // for .WHY: the `#=` part, and a `#|` it displaced from `pod`
    char slurpyKind = 0;  // 'f'=*@ (flatten), 'n'=**@ (no-flatten), '1'=+@ (single-arg rule)
    bool named = false;
    bool slurpy = false;
    bool optional = false;
    bool required = false; // explicit `!` on a named param
    bool invocant = false; // declared before ':' in signature
    bool pastDoubleSemi = false; // after `;;` — not a multi-invocant
    // `|c`, which the parser spells `\` and slurpy; `+a` is that with a slurpyKind
    bool isCapture() const { return sigil == '|' || (sigil == '\\' && slurpy && !slurpyKind); }
    // `*%h` or `|c`: a named argument no other parameter claims is its. Not `+a`.
    bool takesAnyNamed() const { return isCapture() || (slurpy && sigil == '%'); }
    std::vector<long long> shapeDims; // `@a[3]` / `@a[4,*]`: required shape (-1 = any size, -2 = an expression)
    std::vector<ExprPtr> shapeDimExprs; // `($n, @a[$n])`: the -2 dimensions, evaluated at bind time (null elsewhere)
    int defConstraint = 0; // type smiley: 0=none, 1=:D (defined), 2=:U (undefined)
    bool coerce = false;   // coercion type `Int(Str)` / `Int()`: the bound value is coerced to `type`
    std::string coerceFrom; // the FROM type inside the parens ("" for `Foo()` = Any) — it is the
                            // coercion param's NOMINAL rank in multi dispatch: `IO::Path(Str)` sits
                            // where a Str param would, `IO()` where an untyped one would
    bool isRw = false;     // `is rw` — writes copy back to the caller's lvalue
    bool isCopy = false;   // `is copy` — a fresh mutable copy (vs a readonly plain param)
    bool isRaw = false;    // `is raw` — bound without a container (introspected by .raw)
    // USER traits: `is option("=s%")` / a bare `is getopt` — name plus argument
    // expression (null when bare). The built-in flags above never appear here.
    // They are dispatched to a user `trait_mod:<is>(Parameter, :NAME(…))` when
    // the routine is declared, which is how Getopt::Long reads its own option
    // specs off a signature.
    std::vector<std::pair<std::string, ExprPtr>> userTraits;
    // …and the meta-object those traits mix into, built once. `.signature.params`
    // renders a fresh Parameter hash from this struct every time it is asked, so
    // without a cache here a trait's work would be invisible one line later.
    mutable std::shared_ptr<ParamMetaBox> metaBox;
    // destructuring sub-signature: `[$a,$b]` / `($a,$b)` / `|c($x)` — the inner
    // params the argument is unpacked into (null when not a destructuring param).
    std::shared_ptr<std::vector<Param>> subSig;
    std::string subSigRet;   // its `-->` type: `&cmp (Int, Int --> Int)`
    // `&code:(Int --> Bool)` — the signature a Callable argument must have
    // (Rakudo's Signature.ACCEPTS(Signature)); codeSigRet is its `-->` type
    std::shared_ptr<std::vector<Param>> codeSig;
    std::string codeSigRet;
    // Whether the WHOLE signature this param belongs to qualifies for
    // bindParams' positional fast path. A static property of the signature, so
    // it is decided on first call and read from the first param thereafter
    // (-1 = undecided). Only element [0] is ever consulted.
    // A `where` whose value is a Code that reads nothing the dispatch or the
    // bind supplies per call (no `self`, attribute, parameter or type
    // capture): -1 undecided, 0 no, 1 yes. whereCode then holds the Code,
    // built once for one declaration scope (Interpreter::staticWhereCode).
    mutable DecidedOnce<signed char> whereStatic{-1};
    mutable PublishedOnce<const void*> whereCode{nullptr};
    mutable DecidedOnce<signed char> sigSimple{-1};
    // Two more things every bind used to re-derive from the `type` STRING:
    //   natSpec  — Value::natWidthOfType's answer, as bits<<1|signed. That
    //              function substr()s the type name, so it ALLOCATED once per
    //              typed parameter per call. Pure function of `type`; cached
    //              unconditionally. -1 = undecided.
    //   typeKnown — that `type` names something we can enforce, i.e. the four
    //              classes_/subsets_/isKnownTypeName/isNativeTypeName lookups at
    //              the top of typeCheckBind. Cached only once TRUE: a name that
    //              is unresolvable now can become resolvable later (a class
    //              declared further down, a module loaded), so the negative
    //              answer must never stick.
    mutable DecidedOnce<int> natSpec{-1};
    //   nativeName — isNativeTypeName(type), a chain of string compares, the
    //              same way: pure, cached unconditionally. -1 = undecided.
    mutable DecidedOnce<signed char> nativeName{-1};
    //   natKind — Interpreter::paramNativeKind's answer (a NatKind), cached
    //              once it cannot change: always but for NativeCall's C
    //              spellings, which a program may declare a type by. -1 =
    //              undecided.
    mutable DecidedOnce<signed char> natKind{-1};
    mutable DecidedOnce<signed char> typeKnown{0};
    // `sub f(a)`, `multi g(Less)`: `type` names an enum MEMBER, so the parameter
    // is a literal — that member and no other (Interpreter::memberParam decides,
    // once: -1 not asked yet, 0 a type, 1 a member).
    mutable DecidedOnce<signed char> memberLit{-1};
    //   leanType — the core type callPlainSub binds this parameter by itself
    //              (a LeanType in InterpreterCore.cpp), set with the routine's
    //              plainShape.
    mutable DecidedOnce<signed char> leanType{0};
    //   whereMatched — the dispatch saw this `where` set a `$/`. That one is the
    //              chosen routine's to read (`multi f($x where /(\d+)/) { $0 }`),
    //              so the bind runs the `where` again, in the routine's scope.
    mutable DecidedOnce<signed char> whereMatched{0};
    //   aliasTarget — typeAliasTarget(type), resolved ONCE. That call is a hashed
    //   std::string lookup and multi dispatch asks it per parameter per CANDIDATE,
    //   twice in the same pass; the pointer is into typeAliasCache_, which is only
    //   ever inserted into (unordered_map mapped-value references survive inserts).
    mutable const std::string* aliasTarget = nullptr;
    //   padSlot/padOwner — TARG C2: this param's slot in its body's
    //   PadLayout, annotated by resolvePads on first build (params sit at the
    //   front of the layout). padOwner is the layout's address for the same
    //   identity compare VarExpr uses — the binder writes the slot directly
    //   only when the frame carries THAT layout; every other case (primed
    //   copies, no layout) keeps the define() path.
    mutable DecidedOnce<int> padSlot{-1};
    mutable DecidedOnce<const void*> padOwner{nullptr};
    //   acceptClass — TARG lever C: which core-type fast-accept applies to
    //   `type` (0 none, 1 Int, 2 Str, 3 Num, 4 Bool, 5 native-int, 6 native-
    //   num, 7 native-str). The class is a property of the NAME; whether a
    //   user subset/class shadows the name is re-checked per call (two hash
    //   counts), so a late `subset Int` still gets the full matcher.
    mutable DecidedOnce<signed char> acceptClass{-1};
    //   objAcceptKey/objAcceptCls — the same for a USER CLASS and for Mu, resolved
    //   per symbol generation: (generation + 1) << 2 | kind (0 none, 1 the class
    //   in objAcceptCls — a ClassInfo* — and its subclasses, 2 Mu: anything).
    //   Accept-only, before any other check (typeCheckBindImpl).
    mutable DecidedOnce<uint64_t> objAcceptKey{0};
    mutable DecidedOnce<const void*> objAcceptCls{nullptr};
};

// The name a binding error shows: an anonymous `$`/`@`/`%`/`&` (or no name at
// all) is `<anon>`, as Rakudo reports it; a sigilless `\x` keeps its bare name.
// The module search directories relative to the CURRENT directory, searched by
// default (`lib`, `rakulib`; docs/guide/MODULES.md). RAKUPP_NO_CWD_LIB=1 turns
// them off — for running another project's test suite from its checkout root,
// whose own `lib/` (Rakudo's copies of NativeCall, experimental, …) is not
// meant for this engine.
extern bool g_sandboxed;   // Sandbox.h, which cannot be included from here
inline std::vector<std::string> defaultCwdLibPaths() {
    // …and under --sandbox: a sandboxed program loads modules only from where
    // the host said they live (-I, RAKULIB, the store), not from wherever it
    // happens to be started
    if (g_sandboxed) return {};
    const char* e = std::getenv("RAKUPP_NO_CWD_LIB");
    if (e && *e && std::string(e) != "0") return {};
    return {"lib", "rakulib"};
}

inline std::string paramShownName(const Param& p) {
    if (p.name.empty() || (p.sigil != '\\' && p.name.size() == 1)) return "<anon>";
    return p.name;
}

// A compiled routine's signature, as `--exe` describes it: the plain fields of
// each parameter (defaults pre-rendered), so `&f.signature` reads the names
// and types the source wrote rather than the closure's positional bridge.
struct RtSigParam {
    const char* name; const char* type; const char* namedKey; const char* coerceFrom;
    const char* defaultRaku; const char* litRaku; const char* aliasKeys;   // aliasKeys: space-separated
    unsigned flags; char sigil; char slurpyKind; signed char defConstraint;
};
enum : unsigned {
    RSP_NAMED = 1, RSP_SLURPY = 2, RSP_OPTIONAL = 4, RSP_REQUIRED = 8, RSP_INVOCANT = 16,
    RSP_PASTSEMI = 32, RSP_COERCE = 64, RSP_RW = 128, RSP_COPY = 256, RSP_WHERE = 512,
    RSP_ALIASBOTH = 1024, RSP_RAW = 2048,
};
enum : unsigned { RSC_BLOCK = 1, RSC_HADSIG = 2 };

struct SubTraitSpec { std::string name; ExprPtr arg; }; // `is traced` / `is role('admin')`

// Frees a BlockExpr's closure template (makeClosure's, opaque here); set by
// the interpreter, so a tool that never makes closures has nothing to free.
inline std::atomic<void (*)(void*)> g_closureTmplFree{nullptr};
struct BlockExpr : Expr {
    std::vector<Param> params; // for pointy blocks / placeholder
    std::vector<StmtPtr> body;
    bool isSub = false;        // anonymous `sub {…}` / `method {…}` term — a Sub, not a Block
    bool isMethodTerm = false; // …and `method {…}` in particular takes an invocant
    bool isSubmethodTerm = false; // `submethod (…) {…}` as a term: a Submethod
    bool isPointy = false;     // `-> {…}` / `<-> {…}` — a WRITTEN signature, even an empty one
    bool sigParens = false;    // `sub () {…}` — an anonymous routine that WROTE its (maybe empty) signature
    std::string termName;      // `method m1(…) {…}` as a TERM still names (and, in a class, adds) the method
    bool anonTerm = false;     // `anon sub f {…}`: named, but installs `&f` nowhere
    bool retLiteralPresent = false; // `-> --> Nil {…}` / `sub (--> 5) {…}`: the body's last statement is that literal
    std::string retType;       // `--> T` in the signature of a pointy block / anon routine
    bool retRw = false;        // `is rw` / `is raw` on an anonymous routine term
    std::vector<SubTraitSpec> userTraits; // `sub (…) is memoized(%c) {…}` — a user trait_mod:<is> runs on it
    std::string pod;           // `#|` / `#=` declarator pod of the block / anon routine (.WHY)
    std::string podTrail;      // …its `#=` part alone
    int podLine = 0;
    std::string phaser;        // `my $x = BEGIN { … }` — an expression-position BEGIN/CHECK/INIT
    // The code every closure of this block shares, built by the first one
    // (makeClosure's ClosureTemplate: a CodeInfo and the context it was built
    // in). Null until then; freed with the node.
    mutable std::atomic<void*> closureTmpl{nullptr};
    // `try`, `do` and `quietly` run this body where it stands, in a pooled scope
    // carrying the body's own pad, when nothing in it needs a call of its own
    // (Interpreter::runsInPlace): 1, or 0 and it is called as a closure;
    // -1 = not yet decided. The layout is written before the flag publishes it.
    mutable std::shared_ptr<const PadLayout> inPlaceLayout;
    mutable PublishedOnce<signed char> inPlace{-1};
    mutable DecidedOnce<signed char> hoistNeed{-1};   // as Block's: does it declare under a modifier or in a branch?
    BlockExpr(): Expr(NK::BlockExpr) {}
    ~BlockExpr() override {
        if (void* t = closureTmpl.load(std::memory_order_acquire))
            if (auto f = g_closureTmplFree.load(std::memory_order_acquire)) f(t);
    }
};

// ---- Statements ----
struct ExprStmt : Stmt {
    ExprPtr e;
    // exprYieldsContainer(e), which exec asks after every evaluation and which
    // reads nothing but the AST: 1 yes, 0 no, -1 not yet decided
    DecidedOnce<signed char> yieldsContainer{-1};
    ExprStmt(): Stmt(NK::ExprStmt) {}
};

struct NamedRegexDecl : Stmt { // lexical `my regex/token/rule NAME { … }`, callable as <NAME>
    std::string name, pattern, kind;
    NamedRegexDecl(): Stmt(NK::NamedRegexDecl) {}
};

struct VarDecl : Stmt {
    std::string scope; // my, our, has, state
    std::vector<std::string> names; // for `my ($a,$b)`
    std::string op = "=";
    ExprPtr init; // may be null
    VarDecl(): Stmt(NK::VarDecl) {}
};


struct SubDecl : Stmt {
    std::string name; // empty for anon
    std::string pkgOfExport; // a `sub EXPORT` written inside a package (`unit module Foo`): Foo
    ExprPtr nameExpr; // `sub ::(EXPR) (…) {…}` / `method ::('name')` — computed when the decl runs
    std::vector<Param> params;
    std::vector<std::vector<Param>> altParams; // extra `(sig1) | (sig2)` signatures, share the body
    std::vector<StmtPtr> body;
    std::vector<SubTraitSpec> traits; // non-built-in `is` traits, dispatched to user trait_mod:<is> multis
    // `method loader is rw handles <load-delegate>` — names this routine's
    // RESULT answers on the class's behalf (PDF::COS routes its whole loader API
    // through one such method).
    std::vector<std::string> handles;
    bool retRw = false;  // `is rw` / `is raw` on the ROUTINE: its result is the CONTAINER its final
                         // expression names, so `$obj.meth(…) = v` writes through it
    ExprPtr retLiteral; // `--> 1` literal return: the body yields this value
    bool retLiteralPresent = false; // stays true after retLiteral is moved into the body
    bool retViaReturns = false; // the type came from a `returns` trait (checked at declaration)
    bool assocRight = false; // `is assoc<right>` on an operator: `[op]` reduces from the right
    bool assocNon = false;   // `is assoc<non>`: the operator does not chain
    bool assocChain = false; // `is assoc<chain>`: `[op] a, b, c` is `a op b && b op c`
    // its precedence and associativity traits, for `.prec`, as flat (trait, argument)
    // pairs: `equiv`/`tighter`/`looser` and the operator named, or `assoc` and its word
    std::vector<std::string> precTraits;
    bool isMulti = false;
    bool isProto = false; // `proto` — defines the dispatch group; not a candidate itself
    bool hadSig = false;  // explicit `(...)` signature (even empty) — placeholders then illegal
    bool isMethod = false;
    bool isSubmethod = false;
    bool isPrivate = false; // `method !name` — private method, called only via self!name
    bool deprecated = false;   // `is DEPRECATED` / `is DEPRECATED("use X")`
    bool testAssertion = false; // `is test-assertion`: a failing test inside reports the CALLER's line
    bool isNodal = false;       // `is nodal`: a hyper applies it to each node and does not descend
    bool hiddenBt = false;      // `is hidden-from-backtrace`: a backtrace leaves its frame out
    ExprPtr deprecatedWith;    // …its argument: what to use instead
    // How the return type was SPELLED: 'o' for `of Int`, 'r' for `returns Int`,
    // 'a' for `--> Int`, 0 for none. The three mean the same thing at run time
    // and this is never read there — it is the fourth of P1's surface facts,
    // recorded now so the one AST-cache bump covers all four rather than the
    // signature view costing users a second invalidation later. Rides the hole
    // after `isPrivate`; sizeof unchanged.
    char retTypeSpell = 0;
    std::vector<ExprPtr> immediateArgs; // `sub f($n) {…}(1)` — declare, then call at once
    bool immediateCall = false;
    bool isExport = false; // `is export` — visible to importers of the enclosing module
    std::vector<std::string> exportTags; // `is export(:foo :bar)` — the tag names (empty = the
                                         // default `is export`); a non-DEFAULT/MANDATORY tag is
                                         // published only when the importer requests it (`use Mod :foo`)
    bool isOur = false;    // `our sub` — also installed in the package/global scope (visible to sibling blocks)
    std::string retType;   // `of Num` / `returns Int` / `--> T` return type (for .returns/.of)
    std::string pod;       // `#|` leading declarator pod (.WHY)
    std::string podTrail;  // …its `#=` trailing part alone (pod holds both, joined)
    bool isNative = false;    // `is native` — a C FFI call
    std::string nativeLib;    // `is native('lib')` — "" ⇒ the default namespace (libc etc.)
    std::string nativeLibSub; // `is native(&sub)` — a sub name called at runtime for the lib path
    ExprPtr nativeLibExpr;    // `is native(EXPR)` — any other argument (a constant,
                              // %?RESOURCES<libraries/…>), evaluated when the declaration
                              // executes (module scope = Rakudo's trait-application time)
    std::string nativeSym;    // `is symbol('name')` — "" ⇒ the sub's own name
    ExprPtr nativeSymExpr;    // `is symbol(EXPR)` — a COMPUTED name, evaluated with the
                              // declaration like nativeLibExpr above. OpenSSL::Stack picks
                              // `sk_num` or `OPENSSL_sk_num` by asking the loaded library
                              // its version, so the literal form cannot express it.
    SubDecl(): Stmt(NK::SubDecl) {}
};

struct AttrDecl {
    std::string name;   // bare name, no sigil/twigil
    std::vector<std::string> doesRoles; // `has $.x does R` — roles mixed into its initial value
    std::string pod, podTrail; // `#|` / `#=` declarator pod (.WHY); pod holds both
    int declLine = 0;
    char sigil = '$';
    std::string containerIs; // `has %.a is Set` — container type trait
    bool pub = true;    // has $.x (public accessor) vs has $!x (private)
    bool twigilWritten = false; // spelled `$.x`/`$!x`, not a bare `has $x` (which also
                                // names `$x` in the class); false is the lenient default
    bool rw = false;    // `is rw` — public accessor is writable
    bool readonly = false; // `is readonly` — stays read-only even in an `is rw` class
    bool required = false; // `is required` — .new must be given a value for it
    bool built = false;    // `is built` — a PRIVATE attr .new may still set by name
    bool notBuilt = false; // `is built(False)` — a PUBLIC attr .new may NOT set
    std::string requiredWhy; // `is required("reason")` — carried into the exception message
    std::string type;   // declared type name (`has Int $.x`), "" = none (Mu)
    bool coerce = false; // coercion-type attribute: `has IO::Path() $.filename`
    std::string coerceFrom; // …its SOURCE type, `has Int(Rat) $.x`: "Rat" ("" = Any)
    std::vector<std::string> handles; // `handles <m1 m2>` — delegate these methods to the attr
    std::vector<std::string> handlesTo; // parallel to `handles`: the name to call ON the
                                        // attribute when the delegation RENAMES
                                        // (`handles(:terminal<t>)` exposes .terminal, calls
                                        // .t); "" = same name. May be shorter than `handles`
                                        // — treat a missing entry as "".
    int defConstraint = 0; // type smiley: 0=none, 1=:D (defined), 2=:U (undefined)
    bool objKeyed = false; // `has %!h{Mu:U}` — an object-keyed hash: TYPE-OBJECT
                           // subscript keys stay distinct ("(Name)") instead of
                           // stringifying to "" like a plain hash's
    bool inlined = false;  // declared with `HAS`, not `has`: in a CStruct/CUnion
                           // the member IS the struct, laid out in place, where
                           // `has` stores a POINTER to one (C's `struct T t;` vs
                           // `struct T *t;`)
    // USER traits (`is json-name('licenseId')`, `is unmarshalled-by(-> $d {…})`,
    // bare `is json-skip`): name + argument expression (null for bare). The
    // built-in traits above never appear here; these are what the JSON::Name /
    // JSON::Unmarshal trait_mods would store on the Attribute meta-object.
    std::vector<std::pair<std::string, ExprPtr>> userTraits;
    ExprPtr whereExpr;  // `has Numeric $.lat where {…}` — checked on construction and assignment
    ExprPtr def;        // optional default
    ExprPtr defaultTrait; // `is default(V)` — what `$!a.VAR.default` answers (and the value when there is no `= …`)
    bool deprecated = false;      // `has $.foo is DEPRECATED` — its accessor is reported when used
    std::string deprecatedWith;   // …`is DEPRECATED("'bar'")`: the advice, as written (a literal)
    ExprPtr shape;      // `has @.a[3;3]` — a SHAPED array attribute's dimensions
};

struct GrammarRuleDecl { std::string name, pattern, kind; std::vector<std::string> params;
                         // `multi rule expr(0)` / `multi token pred(3)`: the LITERAL value at
                         // each positional slot (empty where the slot is a variable). Empty
                         // overall for an ordinary rule, which is nearly all of them.
                         std::vector<std::string> lits;
                         std::string pod, podTrail; int declLine = 0; }; // declarator pod (.WHY)
struct ClassDecl : Stmt {
    std::string name;
    std::string parent; // first `is Parent` / `does Role`
    std::vector<std::string> extraParents; // additional `is Parent` (multiple inheritance)
    std::vector<std::string> roles; // additional `does Role` (methods composed in)
    std::vector<std::string> hidesNames; // `hides Parent` — an unknown one is X::InvalidType
    bool isHidden = false;       // `is hidden`
    bool unitForm = false;       // `unit class C;` — the rest of the file is its body (the `.AST` view)
    bool isExport = false;       // `is export` — `import` of its package binds the short name
    std::vector<std::string> exportTags; // …`is export(:a :b)`: its tags (none = DEFAULT)
    std::vector<std::string> trustsNames; // `trusts Foo` — an unknown one is X::Undeclared
    std::vector<AttrDecl> attrs;
    std::vector<std::unique_ptr<SubDecl>> methods;
    std::vector<GrammarRuleDecl> rules; // grammar token/rule/regex
    bool isRole = false;
    bool parentIsDoes = false; // the first inheritance target came from `does` (composition), not `is`
    bool isGrammar = false;
    bool isModuleDecl = false;     // `module Foo` as against `package Foo` — the two
                                   // answer different metaobjects (ModuleHOW / PackageHOW)
    bool isMonitor = false;        // `monitor Foo {…}` — a class whose methods lock per instance
    bool isAugment = false;        // augment class Foo { … } — merge methods into an existing type
    bool isMy = false;             // `my class`/`my grammar` — lexically scoped, redeclarable across EVALs
    bool isAnonDecl = false;       // `anon class C {…}` — the type is NAMED C but the
                                   // name is installed NOWHERE, not even in its own body
    bool classRw = false;          // `class Foo is rw` — every public attribute is writable
    ExprPtr nameExpr;              // `class ::(EXPR) { … }` — the name, computed when the decl runs
    bool isStubDecl = false;       // body was a bare `...` — a forward declaration, redeclarable
    std::string pod;               // `#|` leading declarator pod (.WHY)
    std::string podTrail;          // …its `#=` trailing part alone (pod holds both, joined)
    bool parameterized = false;    // role R[T] — parameterizations coexist by name
    std::string ver, auth, api;
    // `module Zef:ver($?DISTRIBUTION.meta<version> // '*')` — the adverb may be an
    // EXPRESSION, evaluated when the declaration runs (zef computes all three).
    ExprPtr verExpr, authExpr, apiExpr;    // name adverbs: class Foo:ver<1.2>:auth<zef:x>:api<2>
    std::string repr;              // `is repr("CStruct")` — native memory layout (NativeCall)
    std::vector<Param> roleParams; // `role R[$x, Bool :$opt]` — value/type parameters
    std::vector<std::pair<std::string, std::vector<ExprPtr>>> roleArgs; // `does R[args]` per composed role
    // `unit model Foo is table<sqlite_master>` — a CLASS-level user trait:
    // `is <lowercase name>`, which Raku's capitalisation convention keeps clear
    // of a superclass. Dispatched to `trait_mod:<is>(TheType, :name(arg))` once
    // the declaration is built.
    std::vector<std::pair<std::string, ExprPtr>> userTraits;
    // A module-supplied declarator (`model Foo { … }`, from Red's
    // EXPORTHOW::DECLARE): the name of the HOW this type's metaobject is an
    // instance of. Empty for `class`/`role`/`grammar`, which use rakupp's own.
    std::string howName;
    bool isPackage = false;        // package / module: body runs in a namespace
    // Did the declaration have BRACES? `module Foo { … }` runs its body in a
    // namespace; `unit module Foo;` has no body of its own — the rest of the
    // file is it — so the interpreter sets the package prefix and walks on.
    // An EMPTY braced body is the case the two forms otherwise look identical
    // in: `module Foo {}` carries no statements either, and was taken for the
    // unit form, so it set the prefix and namespaced everything after it
    // (`module foo {}; class Bar {}` named Bar `foo::Bar`). The parser knows
    // which form it read; this is where it says so.
    bool bracedBody = false;
    std::vector<StmtPtr> body;     // package/module body statements
    ClassDecl(): Stmt(NK::ClassDecl) {}
};

struct SelfTerm : Expr { SelfTerm(): Expr(NK::SelfTerm) {} };

struct Block : Stmt {
    std::vector<StmtPtr> stmts;
    // -1 = not yet decided, 0 = no hoistable decl, 1 = has one. See
    // Interpreter::hoistExprDecls: a static property of this AST, so it is
    // decided once instead of re-walked on every entry to the block.
    DecidedOnce<signed char> hoistNeed{-1};
    // Loop-body flatness (PADS-PLAN.md follow-up): 1 = nothing in this body
    // can DEFINE a name into the iteration scope (no declares, no CATCH or
    // phaser, no EVAL/use/sub decl in scope-sharing positions), so a reusing
    // loop may overwrite the topic in place instead of clearing and
    // re-inserting per iteration. Decided once; see Interpreter::flatLoopBody.
    DecidedOnce<signed char> flatLoop{-1};
    // 1 = as an `if` branch this block cannot tell whether it has a scope of
    // its own, so it is run in the enclosing one (Interpreter::scopelessBlock);
    // 0 = it can; -1 = not yet decided.
    DecidedOnce<signed char> scopeless{-1};
    // 1 = a `state`, a `once` or a flip-flop may be written in this block, so
    // each entry gives it a state frame of its own (Interpreter::blockHoldsState);
    // 0 = none is; -1 = not yet decided.
    DecidedOnce<signed char> holdsState{-1};
    // Which per-entry work this block's OWN statements ask of execBlock: bit 1
    // = a CATCH/CONTROL, 2 = a PRE/ENTER/FIRST, 4 = a LEAVE/KEEP/UNDO/POST,
    // 8 = a named sub or a type to hoist (-1 = not yet scanned). A static
    // property of the AST, decided once, so a block with none of them skips
    // the scans and the phaser runners at every entry — for a loop body, at
    // every iteration. See blockEntryWork in InterpreterCore.cpp.
    DecidedOnce<signed char> entryWork{-1};
    // This block's own pad, when it is an inline statement block (an `if`,
    // loop, `given`/`when` or bare block body) that declares plain `my`s and
    // its owner's resolvePads gave them slots; null otherwise. execBlock puts
    // it on the scope it enters, so those `my`s are slots, not map entries.
    // Set once, inside the owner's resolvePads, before any of the owner's code
    // runs with the annotations that name it. Not serialized.
    std::shared_ptr<const PadLayout> padLayout;
    // -1 = not yet decided, 0 = nothing to do, 1 = this block declares a `my`
    // that a named sub hoisted into it closes over, so the container has to
    // exist from block ENTRY rather than from the declaration statement. See
    // Interpreter::predeclareSubClosures; decided once, like the two above.
    DecidedOnce<signed char> subClosureDecls{-1};
    // Which loop phasers this body declares: bit 1 = NEXT, 2 = LAST, 4 = FIRST
    // (-1 = not yet scanned). A static property of the AST, decided once so
    // runLoopBody skips the per-iteration statement scan — and every phaser
    // branch — for the common phaser-less body.
    DecidedOnce<signed char> loopPhasers{-1};
    // 1 = one of this block's OWN statements is a `when` or `default` (not one
    // in a block nested in it), so the block is where a `succeed` ends; 0 = not;
    // -1 = not yet scanned. See whenHome in InterpreterCore.cpp.
    DecidedOnce<signed char> whenHome{-1};
    bool isCatch = false;   // CATCH { } phaser
    std::string phaser;     // "BEGIN"/"CHECK"/"INIT"/"END"/... (empty = plain block)
    bool stmtForm = false;  // `PHASER statement;` (no braces): runs in the ENCLOSING
                            // scope, so `INIT my $x = …` declares $x there
    // INIT only: this block was collected by the program-init walk and has
    // already run, so its textual position must be SKIPPED. Set once, before
    // the mainline (hence before any user thread), then only read. Not
    // serialized — it is a property of one run, not of the AST.
    bool initHoisted = false;
    // END only: this block's index in the interpreter's END registry, or -1 for
    // one the whole-unit walk did not reach (which runs where it is written, as
    // it always did). A registered END does NOT run at its textual position:
    // reaching it only CAPTURES the scope the body will run in at exit. Like
    // initHoisted, a property of one run rather than of the AST — not serialized.
    int endSlot = -1;
    // Where the phaser keyword sat in the token stream — a source order finer
    // than `line`, which cannot separate two phasers written on one line (a
    // `-e` one-liner has only one). Set by the parser for phaser blocks only,
    // and read by the JS backend, which meets a sub's body after the mainline
    // that calls it and so cannot use its own emission order. Not serialized.
    int srcPos = 0;
    // The registered ENDs nested anywhere inside this block. Entering it
    // re-captures every one of them, because Rakudo's compiler flattens the
    // blocks between a phaser and its routine into a single frame. Filled once,
    // when the unit registers — which is before any of its blocks can run, so
    // reading it needs no lock. A property of one run; not serialized.
    std::vector<Block*> endsWithin;
    Block(): Stmt(NK::Block) {}
};

struct EnumDecl : Stmt {
    std::string name;   // may be empty (anonymous enum)
    ExprPtr values;     // expression evaluating to words / pairs
    bool isExport = false; // `is export` — importers of a braced module see the value names
    std::vector<std::string> exportTags; // …`is export(:a :b)`: its tags (none = DEFAULT)
    std::string pod, podTrail; // declarator pod (.WHY)
    std::string ofType;  // `my Str enum …` / `enum E of Str …` — every value must be one
    bool isMy = false;   // `my enum` — lexical: no module publishes its type or its members
    std::vector<SubTraitSpec> traits;   // `enum E is tag<x> <a b>`: a user trait_mod:<is>'s
    EnumDecl(): Stmt(NK::EnumDecl) {}
};

struct IfStmt : Stmt {
    std::string thenVar; // `if EXPR -> $x { }` / `with EXPR -> $x { }` binds the value
    std::vector<std::pair<ExprPtr, std::unique_ptr<Block>>> branches; // if/elsif
    std::vector<std::string> branchVars; // `elsif EXPR -> $x { }` per-branch binders ("" = none)
    std::vector<std::vector<Param>> branchParams; // per-branch DESTRUCTURING binder —
                                   // `if $r.errors -> @ ($head, *@tail) {…}` — bound
                                   // through bindParams like `for`/`while` do (empty
                                   // = the plain-name binder in branchVars)
    std::string elseVar; // `else -> $x { }` binds the last (falsy) condition value
    std::vector<Param> elseParams; // `else -> ($a, $b) { }` — same, for the else branch
    std::unique_ptr<Block> elseBlock; // may be null
    bool isUnless = false;
    bool modifier = false; // `STMT if COND` postfix form — a `my` in STMT declares in the ENCLOSING scope
    // Whether anything reads a condition's VALUE, not just its truth: a
    // binder on a branch or on else, or a placeholder (or @_) in a branch body
    // that receives it. 1 yes, 0 no, -1 not yet decided (see exec's IfStmt arm).
    mutable DecidedOnce<signed char> condValueUsed{-1};
    IfStmt(): Stmt(NK::IfStmt) {}
};

struct WhileStmt : Stmt {
    DecidedOnce<signed char> hasStateCache{-1}; // derived: subtree has a `state` decl (-1 unknown); not serialized
    ExprPtr cond;
    std::unique_ptr<Block> body;
    bool isUntil = false;
    std::string var; // `while EXPR -> $x { }` binds each cond value to $x
    std::vector<Param> params;  // full pointy signature — `while $c.receive ->
                                // (:key($k), :value($v)) {…}` destructures each
                                // value, bound through bindParams like `for` does
    bool asExpr = false; // used in value context: collect each iteration's value into a List
    bool modifier = false; // `STMT while COND` postfix form — no implicit block (a `my` in STMT leaks out)
    PublishedOnce<void*> loopKernel{nullptr};       // as ForStmt's (IntKernel.cpp)
    DecidedOnce<unsigned char> loopKernelTries{0};
    WhileStmt(): Stmt(NK::WhileStmt) {}
};

struct ForStmt : Stmt {
    DecidedOnce<signed char> hasStateCache{-1}; // derived: subtree has a `state` decl (-1 unknown); not serialized
    ExprPtr list;
    std::vector<std::string> vars; // loop variables ($_ if empty)
    // What each of `vars` was declared with, parallel to it. The plain-name
    // path keeps only names, and the two traits that survive it change what a
    // WRITE to the variable means, so they have to come along: a plain `$i` is
    // readonly, `is raw` takes its writability from what it binds (like `$_`),
    // and `is rw` aliases. Per-parameter because Rakudo is: `-> $a is rw, $b`
    // refuses a write to `$b`.
    enum : unsigned char { VT_RW = 1, VT_RAW = 2 };
    std::vector<unsigned char> varTraits;
    bool rwVars = false;           // `<-> $i` / `-> $i is rw`: writes copy back to the source
                                   // (statement-level: it is what the aliasing paths consult)
    bool destructure = false;      // `-> ($a,$b,$c)`: unpack each element into vars
    std::vector<Param> params;     // full pointy signature when it has sub-signatures
                                   // (named/nested destructure) — bound via bindParams
    std::unique_ptr<Block> body;
    bool asExpr = false; // used in value context: collect each iteration's value into a List
    bool modifier = false; // `EXPR for LIST` — no implicit block (a `my` in EXPR leaks out)
    bool emptyPointy = false; // `for @l -> { … }`: a signature of NO parameters (not serialized)
    mutable DecidedOnce<signed char> takes{-1}; // does it bind its items' containers: Interpreter::loopTakes
    // `hyper for` ('h') / `race for` ('r'): the iterations run over worker
    // threads, in batches (Interpreter's runHyperLoop); 0 is an ordinary loop
    char hyper = 0;
    // The loop kernel (IntKernel.cpp) of a `for` over an integer Range, or a
    // sentinel saying it can never have one; decided on the loop's first entry
    // and tried again a few times (loopKernelTries) while the reason is a value
    // rather than the syntax. A property of one run: not serialized, never freed.
    PublishedOnce<void*> loopKernel{nullptr};
    DecidedOnce<unsigned char> loopKernelTries{0};
    ForStmt(): Stmt(NK::ForStmt) {}
};

// `for ^$n -> int $i`: the lone `int` / `int64` / `Int` parameter that the
// counted-range path, the loop kernels and the --cnp site take as they
// take `-> $i`; null for any other signature (AstSerial.cpp says why)
const Param* countedForParam(const ForStmt* fs);

struct ReturnStmt : Stmt {
    ExprPtr value; // may be null
    bool isRw = false; // `return-rw` — return the container itself, not a decontainerized copy
    // exprYieldsContainer(value), asked on every return, decided once (see ExprStmt)
    mutable DecidedOnce<signed char> yieldsContainer{-1};
    ReturnStmt(): Stmt(NK::ReturnStmt) {}
};

// `coop` on a LABELLED last/next: it reaches the loop wearing its label through
// statement-level constructs alone — `if`, `given`/`when`, bare blocks and
// statement loops, no phaser, CATCH, closure or expression between — so the
// interpreter may hand it there as a flag rather than an exception (set by
// markCoopLoopControl; derived, not serialized).
struct LastStmt : Stmt { std::string target; bool coop = false; LastStmt(): Stmt(NK::LastStmt) {} };
struct NextStmt : Stmt { std::string target; bool coop = false; NextStmt(): Stmt(NK::NextStmt) {} };
struct RedoStmt : Stmt { std::string target; RedoStmt(): Stmt(NK::RedoStmt) {} };

struct UseStmt : Stmt {
    std::string module;
    std::string verReq; // `use Foo:ver<0.0.14+>` — version constraint ('' = any)
    std::string authReq; // `use Foo:auth<zef:x>` — not a load constraint here; a missing
                         // module's fetch reads it as intent (DEPS-PLAN's typo guard)
    std::string fromLang; // `use NQPHLL:from<NQP>` — a foreign-language load; NQP is a no-op here (see exec)
    ExprPtr ifCond; // `use Foo:if(EXPR)` — load only when EXPR is true (the ecosystem `if` dist's adverb)
    ExprPtr fileExpr; // `require Stub:file($path)` — load that FILE into the package Stub
    std::string arg; // first string argument, e.g. `use lib 'lib'`
    std::vector<std::string> importArgs; // `use Mod <tag !flag>` — passed to sub EXPORT
    ExprPtr argExpr; // computed argument, e.g. `use lib $?FILE.IO.parent`
    bool isNo = false; // `no strict` / `no worries` — the negated pragma form
    bool isNeed = false; // `need Mod` — compiles/loads but imports NOTHING
    // `use Mod ()` — an EXPLICIT empty import list. Rakudo loads the module
    // and imports nothing at all, which is the whole point of the spelling:
    // `use P5index ()` must leave the built-in `index` alone. The empty parens
    // used to reach the sub-EXPORT expression branch, which parsed them as an
    // empty list and left the DEFAULT import running.
    bool emptyImport = false;
    // `require Mod` — the bareword runtime form, which the parser also builds a
    // UseStmt for. It differs from `use` in one way that matters downstream:
    // Rakudo does not run a module's `sub EXPORT` for `require` at all, so a
    // failing EXPORT must not fail the load the way it does for `use`.
    bool isImport = false; // `import Foo` — bring an ALREADY-DECLARED package's
                           // exported routines into this scope (no load)
    bool isRequire = false;
    UseStmt(): Stmt(NK::UseStmt) {}
};

struct EmptyStmt : Stmt { EmptyStmt(): Stmt(NK::EmptyStmt) {} };

// subset NAME of BASE where EXPR — a refinement type participating in dispatch
struct SubsetDecl : Stmt {
    std::string name;
    std::string baseType;  // "" = Any
    int defConstraint = 0; // the base type's smiley: 1 = :D, 2 = :U (0 = none)
    bool coerceBase = false; // `subset CC of Str() where …`: the base is a COERCION —
                             // a value is coerced to it before the where clause runs
    std::string coerceFrom;  // …and what it coerces FROM (`of Num(Str)`: "Str"; "" = Any)
    ExprPtr where;         // may be null (pure alias)
    std::string pod, podTrail; // declarator pod (.WHY)
    bool isMy = false;     // `my subset F` — lexical: not registered under the package-qualified name
    bool isAnon = false;   // `anon subset F` — its name redeclares nothing
    bool isExport = false; // `is export` — its module has an EXPORT package
    std::vector<std::string> exportTags; // …`is export(:a :b)`: its tags (none = DEFAULT)
    std::vector<SubTraitSpec> traits;    // any other `is NAME(…)`, for a user trait_mod:<is>
    SubsetDecl(): Stmt(NK::SubsetDecl) {}
};

struct WhateverExpr : Expr { bool hyper = false; bool curryClosed = false; std::string src; WhateverExpr(): Expr(NK::Whatever) {} }; // hyper: `**` (HyperWhatever); curryClosed: `((*))` is a Whatever VALUE; src: the text of the curry it is in (CurryText.cpp)
void stampCurryText(const Expr* e, const std::string& text);   // CurryText.cpp
const std::string* curryTextOf(const Expr* e);
bool isCurryExpr(const Expr* e);

struct GivenStmt : Stmt {
    ExprPtr topic;
    std::string var; // `given X -> $y { }`: also bind $y to the topic
    std::vector<Param> params;     // `with X -> ($a, $b) { }` — a destructuring binder
                                   // for the topic, bound through bindParams
    std::vector<Param> elseParams; // …and the same for `else -> ($a, $b) { }`
    bool modifier = false; // `EXPR with X` — no implicit block (a `my` in EXPR leaks out)
    std::unique_ptr<Block> body;
    int defGuard = 0; // 0=given (always), 1=with (run if defined), 2=without (run if undefined)
    bool hasElse = false;
    std::unique_ptr<Block> elseBody; // for `with X {} else {}`
    std::string elseVar; // `else -> $pos { }` binds the (undefined) topic
    bool elseOuterTopic = false; // the else is an `elsif` chain: it sees the OUTER $_
    mutable DecidedOnce<signed char> takes{-1}; // Interpreter::givenTakes
    GivenStmt(): Stmt(NK::GivenStmt) {}
};

struct WhenStmt : Stmt {
    ExprPtr cond;          // null for `default`
    bool isDefault = false;
    std::unique_ptr<Block> body;
    WhenStmt(): Stmt(NK::WhenStmt) {}
};

struct LoopStmt : Stmt {   // C-style: loop (init; cond; incr) { }
    DecidedOnce<signed char> hasStateCache{-1}; // derived: subtree has a `state` decl (-1 unknown); not serialized
    ExprPtr init, cond, incr;
    std::unique_ptr<Block> body;
    bool asExpr = false; // used in value context: collect each iteration's value into a List
    PublishedOnce<void*> loopKernel{nullptr};       // as ForStmt's (IntKernel.cpp)
    DecidedOnce<unsigned char> loopKernelTries{0};
    LoopStmt(): Stmt(NK::LoopStmt) {}
};

struct RepeatStmt : Stmt { // repeat { } while/until cond
    DecidedOnce<signed char> hasStateCache{-1}; // derived: subtree has a `state` decl (-1 unknown); not serialized
    ExprPtr cond;
    bool isUntil = false;
    std::unique_ptr<Block> body;
    std::string var; // `repeat until COND -> $x { }` — the previous condition's value (Any at first)
    PublishedOnce<void*> loopKernel{nullptr};       // as ForStmt's (IntKernel.cpp)
    DecidedOnce<unsigned char> loopKernelTries{0};
    RepeatStmt(): Stmt(NK::RepeatStmt) {}
};

struct Program {
    std::vector<StmtPtr> stmts;
    // Type-ish names DECLARED anywhere in this unit (class/grammar/role/module/
    // package, subset, enum + statically visible enum members), collected by
    // the parser. The interpreter's bare-name fallback stays lenient only for
    // these (forward references); any other unknown bare name is refused, as
    // Rakudo refuses it at compile time. typeNamesOpaque = "cannot know" —
    // the default, kept by a DESERIALIZED cached/embedded Program and set by
    // the parser for units with computed declarations (`class ::(EXPR)`, enum
    // members from a runtime expression) — and means the old fully-lenient
    // rule.
    std::set<std::string> declaredTypeNames;
    // …and the TERM names it declares without a sigil (`constant FOO`, `my \x`):
    // a parameter may be a value constraint on one (`sub f(FOO)`), and a
    // hoisted routine is declared before the constant has run
    std::set<std::string> declaredTermNames;
    std::set<std::string> labelNames;   // `L:` statement labels — a bare `L` is the Label
    std::map<std::string, int> labelLines; // … and the line each one was written on
    std::map<std::string, std::string> labelContext; // … and the source around it (`.gist`)
    bool typeNamesOpaque = true;
    // Does this unit `use`/`need`/`import` a MODULE (as opposed to a pragma)?
    // An import brings in type names this unit never spells, and a top-level
    // `my Imported $x` is created before the `use` that would introduce the
    // name has run — so the declaration-type check stands down entirely for
    // such a unit rather than refuse a type it simply cannot see yet.
    // Conservative default, kept by a DESERIALIZED Program.
    bool importsModules = true;
    // Did the parser see an END phaser anywhere in this unit? False lets the
    // interpreter skip the whole-unit END walk, which is nearly every program.
    // A DESERIALIZED (cached/embedded) Program keeps the conservative default
    // and is walked — one traversal per unit, and never a lost phaser.
    bool mayHaveEnd = true;
    // …and an `our` declaration? False lets the interpreter skip the walk that
    // installs every `our`'s cell before the unit runs (preinstallOurCells);
    // a deserialized Program keeps the conservative default, as above.
    bool mayHaveOur = true;
    // …and a `use`/`need` inside a routine body, which the interpreter loads
    // when the routine's declaration is reached rather than at its first call
    // (Interpreter::preloadRoutineUses). Same conservative default.
    bool mayHaveRoutineUse = true;
    // Language revision this unit was written in (0=6.c, 1=6.d, 2=6.e), from
    // its `use v6.X` pragma. A unit has exactly one — the pragma has to be the
    // first statement — so it lives here rather than on every routine node.
    int langRev = 1;
    // Did this unit say `use experimental :rakuast`? Recorded by the parser,
    // beside the revision and for the same reason: the interpreter reads it
    // before it hoists the unit's subs, so a routine declared under the pragma
    // is stamped with it — and keeps the RakuAST:: namespace open in its own
    // body when a program that never asked for it calls it. The blob carries no
    // Program field, so `deserializeAst` recovers this one from the statements:
    // a cached or AOT-embedded unit (both go through it) hoists exactly as a
    // freshly parsed one does.
    bool usesRakuAst = false;
};

// Print a program's AST as an indented plain-text tree (for --dump-ast).
void dumpAst(const Program& prog, std::ostream& out);

// Set `coop` on the labelled last/next statements inside `loop` (a statement
// that wears a label) that target it — see LastStmt. Run where a label is
// attached: by the parser, and by the AST reader for a cached or embedded unit.
void markCoopLoopControl(Stmt* loop);
bool stmtsSayLoopCtl(const std::vector<StmtPtr>& ss);   // an unlabelled `next`/`last` a loop could read as a flag (AstSerial.cpp)

// Real AOT: emit a self-contained C++ program that rebuilds this exact AST at
// startup and interprets it (no lexing/parsing at run time). Throws AstEmitError
// on any construct it can't reconstruct (the caller then falls back to bundling).
struct AstEmitError { std::string msg; };
struct BundledModule;
void emitAstProgram(const Program& prog, std::ostream& out,
                    const std::string& fileName, const std::string& finish,
                    const std::vector<BundledModule>& mods);

// Emit C++ that registers a compiled binary's embedded modules at startup (see
// collectModuleGraph). Writes nothing when there are none. Shared by --aot and
// --exe so a binary from either carries its dependencies the same way.
struct BundledModule;
void emitModuleTable(const std::vector<BundledModule>& mods, std::ostream& decls,
                     std::ostream& calls, bool withSources = false);

// An operand that IS a native int in Rakudo's static sense: a read of a
// variable declared native int, or a native arithmetic operation (whose result
// nativeIntArith tagged). Anything else only carries a native's tags.
inline bool nativeIntNode(const Expr* e) {
    if (!e) return false;
    if (e->kind == NK::VarExpr) return static_cast<const VarExpr*>(e)->nativeIntRead;
    if (e->kind == NK::Binary) {
        const std::string& o = static_cast<const Binary*>(e)->op;
        return o == "+" || o == "-" || o == "*" || o == "**" || o == "div" || o == "%" || o == "mod";
    }
    if (e->kind == NK::Unary) {
        auto* u = static_cast<const Unary*>(e);
        return !u->postfix && u->op == "-" && nativeIntNode(u->operand.get());
    }
    return false;
}

// An integer literal, signed or not, or literals an operator folds (`2**62`,
// `1 +< 40`, `-2**62`): Rakudo folds those to one literal at compile time, which
// a native int operator takes as it takes a written one. (One wider than 64
// bits is still an Int: the run-time operation sees its value and grows.)
inline bool intLitFolded(const Expr* x) {
    if (x && x->kind == NK::Binary) {
        auto* b = static_cast<const Binary*>(x);
        const std::string& o = b->op;
        return (o == "+" || o == "-" || o == "*" || o == "**" || o == "+<" || o == "+>" || o == "div" || o == "%" ||
                o == "mod" || o == "+&" || o == "+|" || o == "+^") && intLitFolded(b->lhs.get()) && intLitFolded(b->rhs.get());
    }
    if (x && x->kind == NK::Unary) {
        auto* u = static_cast<const Unary*>(x);
        return !u->postfix && (u->op == "-" || u->op == "+" || u->op == "\xE2\x88\x92") && intLitFolded(u->operand.get());
    }
    return x && x->kind == NK::IntLit;
}

// The same question with no value to look at, for the compiling backends: an
// integer operator is native when each operand is a native int or an integer
// literal (at least one of them native), all the way down.
inline bool nativeIntStatic(const Expr* e) {
    if (!e) return false;
    if (e->kind == NK::VarExpr) return static_cast<const VarExpr*>(e)->nativeIntRead;
    const auto intLit = intLitFolded;
    if (e->kind == NK::Binary) {
        auto* b = static_cast<const Binary*>(e);
        const std::string& o = b->op;
        if (!(o == "+" || o == "-" || o == "*" || o == "**" || o == "div" || o == "%" || o == "mod")) return false;
        const bool ln = nativeIntStatic(b->lhs.get()), rn = nativeIntStatic(b->rhs.get());
        return (ln || rn) && (ln || intLit(b->lhs.get())) && (rn || intLit(b->rhs.get()));
    }
    if (e->kind == NK::Unary) {
        auto* u = static_cast<const Unary*>(e);
        return !u->postfix && u->op == "-" && nativeIntStatic(u->operand.get());
    }
    return false;
}

// Is `e` a native NUMERIC value (int or num) with no value to look at: a read
// of a native, or `+ - * **` whose operands are natives or literals of the
// OTHER side's kind (an Int literal beside a native int, a Num literal beside
// a native num), at least one a native. `/` is never native. The same rule the
// interpreter applies (nativeIntArith, tagNativeNum), oracle-checked.
// `kind` says what the value is: 'i' a native int, 'n' a native num.
inline bool nativeNumericStatic(const Expr* e, char* kind = nullptr) {
    if (!e) return false;
    char k = 0;
    if (e->kind == NK::VarExpr) {
        auto* v = static_cast<const VarExpr*>(e);
        k = v->nativeIntRead ? 'i' : v->nativeNumRead ? 'n' : 0;
    }
    else if (e->kind == NK::Binary) {
        auto* b = static_cast<const Binary*>(e);
        const std::string& o = b->op;
        const bool intOnly = o == "div" || o == "%" || o == "mod";
        if (!(o == "+" || o == "-" || o == "*" || o == "**" || intOnly)) return false;
        char lk = 0, rk = 0;
        const bool ln = nativeNumericStatic(b->lhs.get(), &lk), rn = nativeNumericStatic(b->rhs.get(), &rk);
        auto litOf = [](const Expr* x, char want) {
            if (want == 'i') return intLitFolded(x);
            if (x && x->kind == NK::Unary && !static_cast<const Unary*>(x)->postfix)
                x = static_cast<const Unary*>(x)->operand.get();
            if (!x) return false;
            return x->kind == NK::NumLit && !static_cast<const NumLit*>(x)->isRat &&
                   !static_cast<const NumLit*>(x)->imaginary;
        };
        if (!(ln || rn)) return false;
        if (!ln && !litOf(b->lhs.get(), rk)) return false;
        if (!rn && !litOf(b->rhs.get(), lk)) return false;
        k = (lk == 'n' || rk == 'n') ? 'n' : 'i';
        if (intOnly && k != 'i') return false;
    }
    else if (e->kind == NK::Unary) {
        auto* u = static_cast<const Unary*>(e);
        if (u->postfix || u->op != "-" || !nativeNumericStatic(u->operand.get(), &k)) return false;
    }
    if (kind) *kind = k;
    return k != 0;
}

// A `--> Nil` / `--> True` in a signature is a return VALUE, kept apart from a
// return type — but it still belongs to the signature: Rakudo renders
// `:(| --> Nil)` and answers Nil to `.returns`. The literal as written ("Nil",
// "Empty", "True", "False"), or "" for anything else.
// The type NAMED by a declared return type: `Map()` (a coercion) and `Map` (a
// check) both name Map. Coercing-ness is retTypeCoerces() below.
// A COERCION keeps its source in the parens: `Str(Numeric:D)`, `Foo\x01D()`.
inline bool retTypeCoerces(const std::string& rt) {
    return rt.size() > 2 && rt.back() == ')' && rt.find('(') != std::string::npos;
}
inline std::string retTypeName(const std::string& rt) {
    std::string t = retTypeCoerces(rt) ? rt.substr(0, rt.find('(')) : rt;
    // a `\x01D`/`\x01U` suffix records a `--> T:D`/`--> T:U` smiley
    if (t.size() > 2 && t[t.size() - 2] == '\x01') t.resize(t.size() - 2);
    return t;
}
inline char retTypeSmiley(const std::string& rt) {
    std::string t = retTypeCoerces(rt) ? rt.substr(0, rt.find('(')) : rt;
    return t.size() > 2 && t[t.size() - 2] == '\x01' ? t.back() : 0;
}
// the SOURCE type of a coercion (`Numeric:D` of `Str(Numeric:D)`), "" for `()`
inline std::string retTypeCoerceFrom(const std::string& rt) {
    if (!retTypeCoerces(rt)) return "";
    size_t o = rt.find('(');
    return rt.substr(o + 1, rt.size() - o - 2);
}
// (here, not in Value.h: the code generator applies a return type too)

// `when X::Y {`: a bare type-like name with a statement's block right after
// it, which the parser notes and the interpreter refuses when nothing declares
// the name (Interpreter::refuseGobbledBlocks)
struct GobbleSiteInfo { std::string name, shown; int line; };

inline std::string retLiteralText(const Expr* e) {
    if (!e) return "";
    if (e->kind == NK::NameTerm) {
        const std::string& n = static_cast<const NameTerm*>(e)->name;
        if (n == "Nil" || n == "Empty") return n;
    }
    if (e->kind == NK::BoolLit) return static_cast<const BoolLit*>(e)->v ? "True" : "False";
    return "";
}

// A proto whose whole body is `{*}`: it names a dispatch group and is no
// candidate of it (the interpreter's ci().isProto; codegen's protoNotCandidate).
// A proto with a body of its own runs that body around the dispatch.
inline bool bareProto(const SubDecl* d) {
    return d->isProto && d->body.size() == 1 && d->body[0]->kind == NK::ExprStmt &&
           static_cast<const ExprStmt*>(d->body[0].get())->e &&
           static_cast<const ExprStmt*>(d->body[0].get())->e->kind == NK::Whatever;
}

// A body that ends in a CATCH or CONTROL answers with what sinking the statement
// before it leaves (InterpreterCore.cpp, which says what each of these is).
enum class SunkTail : unsigned char { Nothing, Scalar, Whole };
size_t endBeforeHandlers(const std::vector<StmtPtr>& body);
SunkTail sunkTailOf(const Stmt* s);

inline bool routineRefExpr(const Expr* e) {
    if (!e) return false;
    if (e->kind == NK::VarExpr) { const std::string& n = static_cast<const VarExpr*>(e)->name; return n.size() > 1 && n[0] == '&'; }
    if (e->kind == NK::NameTerm) return static_cast<const NameTerm*>(e)->name.find(":<") != std::string::npos;
    if (e->kind == NK::Call)
        return static_cast<const Call*>(e)->args.empty() && static_cast<const Call*>(e)->name.find(":<") != std::string::npos;
    return false;
}
} // namespace rakupp
