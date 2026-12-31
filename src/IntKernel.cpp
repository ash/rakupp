// Kernels: code whose values are all machine integers or plain strings runs on
// int64s and std::strings instead of Values.
//
// Two shapes get one:
//
//  * A SUB KERNEL. A plain sub whose body uses nothing but its own `$`
//    parameters, integer literals, `+ - * div % %%`, the six comparisons,
//    `&& || ! not` in a condition, `?? !!`, `if`/`elsif`/`else`/`unless`,
//    `return`, and calls to subs that qualify themselves (fib, ackermann, tak,
//    gcd). Such a body has no side effects: it reads its arguments and computes.
//
//  * A LOOP KERNEL. A `for` over an integer Range (or a `while`, or a C-style
//    `loop` once its init has run) whose body reads and writes
//    only `$` variables holding a plain Int, Num, Str or Bool, its own `my`
//    locals and loop variables, through the integer operators above, `**`,
//    `min`, `max`, `gcd`, `lcm`, Num `+ - * / **` and comparisons, the six string
//    comparisons, `~` and `=`, `+=`, `-=`, `*=`, `/=` (Nums), `~=`, `++`,
//    `--`, the methods `.chars .abs .sign .Str .Num .Int .ord .uc .lc
//    .substr`, with `if`/`unless`, nested `for` over integer ranges,
//    `while`/`until`, `last` and `next`, and `given`/`when` over a plain
//    topic. The kernel works on
//    COPIES of those variables (the frame) and writes them back only when the
//    whole loop is done, so until then nothing it did is visible to anything.
//    It may also use plain `@` and `%` containers of the program IN PLACE:
//    `@a[i]` and `%h{k}` read, stored, `+= -= *= ~=` and `++`/`--`,
//    `@a.push`, `.elems`, each element checked as it is read. Those writes
//    are visible at once, so each is logged first, and a bail takes them all
//    back before anything else happens (KConts).
//
// That is what makes the whole scheme safe. A kernel that meets anything it
// cannot answer exactly — an argument that is not a plain Int, a result that
// would need a BigInt, a zero divisor, the generic path's recursion limit —
// BAILS: it abandons the attempt and the call or the loop runs the ordinary way
// from the start, so the program sees exactly what it would have seen without
// kernels, error messages included.
//
// The checks that can change between runs are made once per ENTRY into a
// kernel, not per recursive call or per iteration: no routine in the kernel's
// call graph is wrapped, no operator it uses is shadowed by a user `infix:<…>` /
// `prefix:<…>`, every argument is a plain Int, every variable a loop kernel
// copies still holds the type it was compiled for and every one it writes is a
// plain, writable container, and no other thread is running. Inside a run
// nothing can change them, because the body cannot run user code.
//
// RAKUPP_NO_KERNELS=1 turns the whole thing off (A/B and gates);
// RAKUPP_KERNEL_TRACE=1 names each sub and loop as its kernel is decided.
#include "InterpreterParts.h"
#include "RatNum.h"
#include "IntOps.h"
#include "NumTheory.h"
#include "ComplexOps.h"
#include "BuiltinsShared.h"   // graphemeCount
#include "PlainFill.h"
#include "ChainKernel.h"
#include "AttrLayout.h"
#include <algorithm>
#include <iterator>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <optional>
#include <numeric>
#if defined(_MSC_VER) && !defined(__clang__)
#include <intrin.h>   // _AddressOfReturnAddress
#endif

// Every Num operation rounds on its own, as the generic path's do: nothing
// here may fuse a multiply and an add.
#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace rakupp {

extern std::atomic<uint64_t> g_symbolGen;   // Interpreter.cpp: moves on every structural symbol change

namespace {

// Exact numbers (an Int or a Rat in one slot pair) compute in 128 bits.
constexpr bool kHasExact = RAKUPP_HAS_INT128 != 0;
// The word in front of a loop frame: the denominator of the exact number a
// node has just returned. (A register in KRun cost fib 5%, and a slot of the
// frame that moved every other slot by one cost mainwhen 4%; neither uses it.)
constexpr int kDenSlot = -1;

// A Num travels through the int64 world of the kernels as its bits.
inline int64_t dbits(double d) { int64_t r; std::memcpy(&r, &d, sizeof r); return r; }
inline double bitsd(int64_t r) { double d; std::memcpy(&d, &r, sizeof d); return d; }

enum class KOp : uint8_t {
    Param, Lit,
    Add, Sub, Mul, Div, Mod, DivBy, Neg,
    Lt, Le, Gt, Ge, Eq, Ne,
    And, Or, Not,
    Cond,     // a ? b : c (also an if/else in value position)
    Call,
    Seq,      // statements; the value is the last one's
    If,       // a statement: a ? b : c, c may be null
    Ret,      // return a
    Inl,      // a method body compiled in place: run a, take a `return`'s mark off, answer the slot (if any)
    // loop kernels: statements that write the frame
    Set,      // slot = a
    AddTo, SubTo, MulTo,   // slot OP= a
    PreInc, PreDec, PostInc, PostDec,
    For,      // for a .. b { c } with the loop variable in slot
    While,    // while a { c }
    Repeat,   // repeat { c } while a
    Last, Next,
    Given,    // given a { c }: the topic a in slot (SGiven: a string topic)
    SGiven,
    When,     // when a { c }: a is the smartmatch already, c the body; then leave the given
    CLoop,    // loop (; a; b) { c }: a C-style loop whose init has already run
    SInt,     // an Int's text (into a string temporary)
    SCond,    // a ?? b !! c over strings
    SInl,     // a method of statements compiled in place whose value is a Str: Inl's, from string slot `slot`
    SSeq,     // Seq's, ending in a Str: kids[0..nargs-2] run, kids[nargs-1] answers
    Chars,    // a.chars
    // strings: SVar, SLit and SCat yield a string (sfn), the rest an integer
    SVar, SLit, SCat, SSet, SApp,
    SEq, SNe, SLt, SLe, SGt, SGe,
    // Nums: a double travels as its bits in the int64 a node returns and a
    // slot holds (Param, Lit, Set, Cond carry it unchanged)
    NAdd, NSub, NMul, NDiv, NPow, NNeg,
    NLt, NLe, NGt, NGe, NEq, NNe,
    NAddTo, NSubTo, NMulTo, NDivTo,
    NPreInc, NPreDec, NPostInc, NPostDec,
    NOfInt,   // an Int as a Num, as the generic path converts one
    NRand,    // the term `rand`, or `a.rand` (KConts::rnd)
    NWhole,   // a Num's `.Int`/`.truncate`, `.floor`, `.ceiling`, `.round` (`lit`), past int64 a bail
    NTruth,   // a Num as a condition: true when not zero
    NSqrt, NAbs,   // `.sqrt`, `.abs` of a Num (a negative's square root bails)
    SNum,     // a Num's text
    // more integer operators and pure methods
    Pow, Min, Max, Abs, Sign, IsPrime, Gcd, Lcm,
    BAnd, BOr, BXor, Shl, Shr,   // +& +| +^ +< +>
    Ord, Uc, Lc, Substr,
    OrdAt,    // nqp::ordat(a, b), or with no b nqp::chars(a): plain ASCII text only
    // exact numbers (KT::Exact): an Int or a Rat. A node returns the
    // numerator and leaves the denominator in the loop frame's kDenSlot, 0
    // for an Int; a variable is two integer slots, the numerator and then
    // the denominator.
    XVar, XLit, XOfInt,
    XAdd, XSub, XMul, XDiv, XNeg,
    XLt, XLe, XGt, XGe, XEq, XNe,
    XSet, XAddTo, XSubTo, XMulTo, XDivTo,
    XPreInc, XPreDec, XPostInc, XPostDec,
    XTruth, SExact, XNumer, XDenom, XToNum,
    // Complex numbers (KT::Cx): the real part's bits, the imaginary part's in
    // kDenSlot. An R names a Real operand, the right one but in CxRSub (a - b).
    CxMake, CxOfNum, CxRe, CxIm, CxAbs, CxConj, CxNeg, CxTimesI, CxTruth, SCx,
    CxAdd, CxSub, CxMul, CxDiv, CxAddR, CxSubR, CxRSub, CxMulR, CxDivR, CxPow, CxPowR,
    CxEq, CxNe,
    CxAddTo, CxSubTo, CxMulTo, CxDivTo, CxAddRTo, CxSubRTo, CxMulRTo, CxDivRTo,
    CxFn, CxCis,          // a method of one (KNode::cf); e ** (i * a) of a Num
    NFn,                  // `.sin .cos .tan .exp .log` … of a Num (KNode::nf)
    // containers of the program, read and written IN PLACE (an `@a` or `%h`
    // in the loop's scope): `lit` is the container's index in KRun::conts,
    // `a` the subscript, `nargs` the kFlag bits below. Every write is logged
    // first, so a bail can put the container back (KRun::undo).
    CGet, SCGet,          // @a[i] / %h{k} as an Int / a Str (`slot`: a string temporary)
    GGet,                 // @g[a][b] as an Int: row a of grid `lit`, its element b
    CBGet, GBGet,         // the same two reads of a container of Bools, as 0 or 1
    CNGet, GNGet,         // …and of a container of Nums, boxed or words (plainPackedWords), as a Num's bits
    CElems,               // @a.elems / %h.elems
    CSet, SCSet,          // … = b
    CAddTo, CSubTo, CMulTo, CSApp,
    CPreInc, CPreDec, CPostInc, CPostDec,
    CPush, SCPush,        // @a.push(a)
    CPop, SCPop,          // @a.pop as an Int / a Str (`slot`: a string temporary)
    CNSet, CNAddTo, CNSubTo, CNMulTo, CNDivTo,   // the stores, steps, push and pop of a container of Nums
    CNPreInc, CNPreDec, CNPostInc, CNPostDec, CNPush, CNPop,
    CBSet, CBPush, CBPop, // …and of one of Bools
    CXGet, CXSet, CXAddTo, CXSubTo, CXMulTo, CXDivTo, CXPush, CXPop,   // …and of one of Complexes, always boxed
    MGet, MSet, MAddTo, MSubTo, MMulTo, MDivTo,   // @m[a;b] of a `my num @m[R;C]`, and its stores of c (shapedNums)
    Bail, SBail,          // give up: a multi call no candidate takes (the walk says so)
    OMake,                // object slot `slot` = a new object of mk's class, from the frame (OBJECT-KERNEL-PLAN 5b)
    OCopy,                // object slot `slot` = object slot `lit`
    OPush,                // @a.push(object slot `slot`)
};
// KNode::nargs on a container node
constexpr uint8_t kCHash = 1;     // %h, not @a
constexpr uint8_t kCStrKey = 2;   // the key is a Str node (an Int key is its decimal text)
constexpr uint8_t kCNotNum = 4;   // `op=` on a Num whose right side was written as an Int or a Rat: a hole takes that, not a Num
constexpr uint8_t kCReal = 8;     // `op=` on a Complex by a Real (with kCNotNum: one written as an Int or a Rat)
constexpr uint8_t kGWrote = 1;    // on a grid read: the loop also stores into a container, which may be one of the rows

struct IKernel;
struct KNode;
struct KRun;
using KFn = int64_t (*)(const KNode*, int64_t*, KRun&);
using SFn = const std::string& (*)(const KNode*, int64_t*, KRun&);

struct MakePlan;
struct KNode {
    union { KFn fn = nullptr; SFn sfn; };   // set by link once the kernel is built
    KOp op;
    uint8_t nargs = 0;
    int32_t slot = 0;           // Param/Set/…/For: an integer slot; SVar/SSet/SApp/SCat: a string slot
    union { int64_t lit = 0; const std::string* str; };   // Lit / SLit
    KNode* a = nullptr;
    KNode* b = nullptr;
    KNode* c = nullptr;
    union { IKernel* callee = nullptr; int64_t den; const CowStr* cow; const MakePlan* mk; double (*nf)(double); Cx (*cf)(Cx); };   // Call / XLit: the denominator / SLit: its text, to share
    KNode** kids = nullptr;     // Call: nargs arguments; Seq: nargs statements
};

constexpr int kMaxParams = 6;

constexpr int kMaxFrame = 32;   // a sub kernel's parameters and `my`s

struct PickFact;
struct IKernel {
    Callable* owner = nullptr;
    int nparams = 0;
    unsigned natParams = 0;                // bit i: parameter i is an `int`, which a native int binds to as well
    int nframe = 0;                        // parameters + locals: the frame a call allocates
    KNode* body = nullptr;
    std::vector<std::unique_ptr<KNode>> nodes;
    std::vector<std::unique_ptr<KNode*[]>> lists;
    std::vector<std::unique_ptr<std::string>> strs;   // SLit texts
    std::vector<std::unique_ptr<CowStr>> cows;        // …and the same texts as a store shares them
    std::vector<IKernel*> callees;         // direct, may include this
    std::vector<Value> keepAlive;          // the callees' Code values (not this one)
    std::vector<Callable*> calleeOwners;   // the routines `callees` run (alive: keepAlive, or this one's caller)
    // How each callee was found: `&name` in `scope`, and what it found. A
    // routine bound to a variable (`my &g = &a`) can be re-bound, and so can a
    // sub under `:=`, so every entry looks again (callsBound).
    Env* scope = nullptr;
    std::vector<std::pair<std::string, Callable*>> calls;
    // Filled once the compile session that built this kernel succeeds:
    std::vector<IKernel*> graph;           // every kernel reachable, this included
    std::vector<std::string> binOps;       // every infix spelling the graph uses
    bool usesPrefix = false;               // any prefix `-` / `!` / `not`
    // a multi's: what its dispatch chose when this was compiled, and the symbol
    // generation that was last confirmed under (multiHolds)
    bool failed = false;                   // it does not compile, though the session that tried goes on
    std::shared_ptr<PickFact> multi;
    std::atomic<uint64_t> multiGen{0};

    KNode* node(KOp op) { nodes.emplace_back(new KNode{}); nodes.back()->op = op; return nodes.back().get(); }
    KNode** list(size_t n) { lists.emplace_back(new KNode*[n]); return lists.back().get(); }
    const std::string* text(std::string s) { strs.emplace_back(new std::string(std::move(s))); return strs.back().get(); }
    KNode* slit(std::string s) {
        KNode* n = node(KOp::SLit);
        n->str = text(std::move(s));
        cows.emplace_back(new CowStr(*n->str));
        n->cow = cows.back().get();
        return n;
    }
};

// --- compiling ---------------------------------------------------------------

// Void: an expression with no value a kernel can use (a string assignment)
enum class KT { Int, Bool, Str, Void, Num, Exact, Cx };
// An exact number and a Complex take two integer slots, and a node that makes
// one leaves the second word in kDenSlot: XVar, XLit and XSet carry either.
constexpr bool twoWords(KT t) { return t == KT::Exact || t == KT::Cx; }

// A loop kernel's names. Every `$` variable the loop reads or writes gets a
// slot in the frame: an integer slot (a Num's too, as its bits) or a string
// slot, by the type its value
// has when the kernel is compiled — which is the type it must still have at
// every later entry.
// (obj: an object held as slots, LoopCx::vobjs; src: an `@` or `%` parameter,
// the container of that name in srcScope — null: the loop's own scope)
struct LSym { std::string name; KT t; int slot; bool ro; int obj = -1; std::string src{}; Env* srcScope = nullptr; };
// (a `my Int $x` or `my num $x` of the loop's is a slot like any other: no
// assignment a kernel makes changes the type of what a slot holds)
// An object the loop makes and never lets out (objNew): no ObjectData, only
// its attributes, each a slot of the frame with the type of what it was given
// (Void: never given, which reads as Any and so is not read here).
struct VAttr { std::string name; KT t = KT::Void; int slot = -1; };
// (fresh: made by a `.new` on every road to here and held by no name — the
// only kind a variable of the program may be given, since the object made
// for it when the loop ends is then one nothing else could have held)
// (box: the object slot that holds the object itself, for one that leaves the
// loop — pushed, or handed to a variable of the program — and so must be the
// same object wherever it goes; -1 for one that exists only as its slots)
// (owner: whose object it is, for a write to its attributes (phase 4) — the
// index in LoopCx::vobjs of the name that holds it, kOuterOwner - i for the
// i-th object of the program, -1 for one no name holds, kMixedOwner for a
// group that is a COPY of what may be a name's (`?? !!`, a body's `return`s):
// read, never written. srcs: the names such a copy may be the object of.)
constexpr int kMixedOwner = -3, kOuterOwner = -10;
struct VObj {
    ClassInfo* cls = nullptr; std::vector<VAttr> attrs; bool fresh = false; int box = -1;
    int owner = -1; std::vector<int> srcs;
    bool named() const { return (owner != -1 && owner != kMixedOwner) || !srcs.empty(); }
};
// What OMake makes: the class, its fill as it was when the kernel was compiled
// (asked again at entry when the symbol generation has moved), and where each
// attribute's value is in the frame (Void: the fill's default).
struct MakePlan { std::shared_ptr<ClassInfo> cls; PlainFill plan; std::vector<VAttr> src; };
// What `.name(nargs…)` on an instance of `ci` was when a kernel was compiled
// (objMethodOf): asked again when the symbol generation has moved.
struct ObjFact { ClassInfo* ci; std::string name; size_t nargs; int kind; Callable* mc; };
// Which candidate of a multi (`mc`, the dispatcher) takes arguments of these
// kernel types: `pick`, or null for a multi sub none of whose candidates does,
// where the built-in answers. Asked again as an ObjFact is.
// (win: per pattern of the outcomes of its candidates' `where`s and literals,
// Interpreter::MultiTests)
struct PickFact { Callable* mc; size_t ncand; std::vector<KT> ats; std::vector<const Callable*> win; };
// An object of the program the loop only reads (`$p.len2` with `$p` made
// before the loop): its class, and its attributes copied into slots at each
// entry, each of the type it had when the kernel was compiled.
// (dirty: the slot that says the loop assigned it — `$p = $p.shift(1)` — in
// which case its variable is given a new object, made from the slots, when
// the loop ends; -1 for one that is only read)
// (wr: per attribute, whether the loop writes it — `$p.bump` — in which case
// the object's own attribute takes the slot's value when the loop ends)
struct LOuterObj { std::string name; ClassInfo* ci; uint64_t serial; VObj o; int dirty = -1; std::vector<char> wr; bool readOnly = false; };   // (readOnly: a class whose construction no plan covers, so its objects are neither written nor made here)
// Where a method body of statements, compiled in place, leaves its value: one
// slot (an Int, a Num or a Bool), or the slots of the object it answers
// (`cls`, from objClass before anything is compiled). Every `return` and the
// last statement store there; the first one compiled says of what types.
// (direct: every end answers `self` — a method that writes and hands itself
// back, `$c.add(1).add(2)` — so the answer IS the invocant's slots, not a copy)
struct InlRet { ClassInfo* cls = nullptr; bool have = false; KT t = KT::Void; int slot = -1; VObj obj; bool direct = false; };
// (`nat`: a full-width native's, `int` or `num` — see nativeInt64Value)
// (scope: where a body compiled in place finds the name, its routine's own
// scope; null for a name of the loop's)
struct LOuter { std::string name; KT t; int slot; bool written; bool nat = false; Env* scope = nullptr; };
// One variable (or container) under a second name: `name` in `scope` is what
// `at` in LoopCx::outer (conts) is. Asked again at each entry.
struct LAlias { Env* scope; std::string name; size_t at; bool cont; };
// A routine a body compiled in place calls: `key` in that body's own scope.
struct BodyCall { Env* scope; std::string key; Callable* c; };
// A container of the program the loop reads or writes in place: `@a` or `%h`,
// and the kind of element it holds (Int or Str, from its contents or from the
// first value the loop stores; Void while neither has said).
struct LCont { std::string name; bool hash; KT elem; bool written; bool native = false; bool pushed = false; bool objs = false; bool grid = false; bool shaped = false; int oobj = -1; std::string attr{}; Env* scope = nullptr; unsigned stores = 0; bool alone = false; };   // (stores: written to so far, as compiled; alone: written where the order of a read and the write is told by the container's index here, so no two may be one container)   // (oobj, attr: the `@!attr` / `%!attr` of an object of the program, only read)   // (grid: an Array of Arrays of Ints, read as `@g[i][j]` only; shaped: a `my num @m[R;C]`, `@m[i;j]`)   // (objs: holds or is pushed objects; no element of it is read)   // (native: a `my num @a`, which no push or pop of a kernel takes; pushed: `.push`ed onto)
struct LoopCx {
    Env* env = nullptr;                      // where the loop's free names resolve (this entry)
    // other threads are live (PARALLEL-SCALING-PLAN P5): a variable another
    // thread can reach is read under its stripe, and a container declines
    bool threads = false;
    const Interpreter* interp = nullptr;
    const Callable* sub = nullptr;           // set for a sub body compiled as statements: no free names
    std::vector<std::vector<LSym>> scopes;   // the kernel's own: loop variables and `my`s
    std::vector<LOuter> outer;               // variables of the program, copied in and out
    std::vector<LCont> conts;                // containers of the program, used in place
    unsigned draws = 0;                      // the `rand`s compiled so far
    std::vector<KNode*> gridReads;           // every `@g[i][j]` compiled (kGWrote is set once the loop is known whole)
    std::vector<LAlias> aliases;
    std::vector<BodyCall> bodyCalls;
    // per body in `bodies`: nobody takes its value, nor any enclosing one's, so
    // no expression is being worked out around it that a write could be told from
    std::vector<char> sunk;
    // Containers an element of which the statement being compiled has read, and
    // those the statements around the calls it is in had read before the call:
    // a store into one of these from a call whose value is taken is refused
    // (`@a[0] + f()` where f writes @a[0]: the walk's operand is the element itself).
    std::vector<int> readNow, readBefore;
    bool lateWrite = false;
    // …and each body's own scope as it was, asked again at each entry
    std::vector<std::pair<const Callable*, std::shared_ptr<Env>>> homes;
    int nint = 0, nstr = 0;                  // frame sizes, temporaries included
    int loops = 0;                           // loops enclosing the statement being compiled
    int givens = 0;                          // `given`s enclosing it, inside the innermost loop
    // The statements being compiled, and the innermost `given`'s body: a `when`
    // ends the block that has it among its own statements, so the kernel, whose
    // match leaves the `given`, takes only one written in that body
    const std::vector<StmtPtr>* stmtsNow = nullptr;
    const std::vector<StmtPtr>* givenBody = nullptr;
    bool inModifier = false;                 // a statement-modifier body: no `my` (it would leak out)
    bool usesInc = false;                    // any `++` / `--`
    bool usesMethods = false;                // a built-in method (`.chars`), which `augment` could replace
    std::vector<std::string> builtins;       // built-in subs it calls (`cos($x)`), which `.wrap` could replace
    // Int variables that are assigned a Rat somewhere in the loop: compiled as
    // exact slots from the start, which takes a second compile once the first
    // has found them (`again`)
    std::vector<std::string> promote;
    bool again = false;
    bool promoted(const std::string& n) const {
        for (auto& p : promote) if (p == n) return true;
        return false;
    }
    std::string why;                         // the first thing refused, for the trace
    int whatever = -1;                       // the slot a `*` reads: a chain stage's argument (lchain) or a `where`'s, else none
    KT whateverT = KT::Int;                  // …and its type
    // objects held as slots, and the methods compiled in place for them
    std::vector<VObj> vobjs;                 // the ones a `my` names (LSym::obj)
    std::vector<const VObj*> selfs;          // the invocants of the method bodies being compiled, innermost last
    std::vector<const Callable*> bodies;     // …and those methods
    std::vector<InlRet*> rets;               // …and, for a body of statements, where its value goes (else null)
    std::vector<Stmt*> exits;                // a loop kernel's own `return`s (tryLoopKernel runs the one that ended it)
    int exitSlot = -1;                       // …and the slot that says which, from 1
    size_t floor = 0;                        // scopes below this are the caller's: a method body does not see them
    std::vector<std::pair<const NameTerm*, ClassInfo*>> classes;   // each class term, resolved once
    std::vector<Value> inlined;              // every method compiled in place (its Code value)
    std::vector<PickFact> picks;             // every multi call it settled
    std::vector<ObjFact> facts;              // every `.name` it resolved on a class, and what it found
    std::vector<LOuterObj> oobjs;            // objects of the program, read only
    // objects that leave the loop: the object slots, the names that have one
    // (found by a first compile, which asks for another: `again`), the plans
    // writes to attributes: the owners written, and those two names may hold
    // (never both: a write through one name would not reach the other's slots)
    std::vector<int> owritten, oaliased;
    bool objWrites = false, subsObjCall = false;   // …and a subscript that calls a method (its order of evaluation)
    int nobj = 0;
    std::vector<std::string> boxed;
    std::vector<std::unique_ptr<MakePlan>> makes;
    bool isBoxed(const std::string& n) const {
        for (auto& b : boxed) if (b == n) return true;
        return false;
    }
};

struct Compiler {
    Env* global;
    LoopCx* L = nullptr;             // set when compiling a loop kernel
    std::vector<IKernel*> session;   // kernels created by this compile, in order
    std::vector<std::string> ops;
    bool prefix = false;
    bool resolveFailed = false;      // a call named a routine that could not be linked (not the syntax)
    // the interpreter's `constant` names, while no other thread can be adding
    // to them (null otherwise: a constant term then refuses)
    const std::unordered_set<std::string>* constants = nullptr;
    Interpreter* interp = nullptr;

    bool compileSub(Callable& c, IKernel*& out);
    KNode* expr(IKernel& k, const Callable* c, Expr* e, bool cond, KT& t);
    KNode* binop(IKernel& k, const Callable* c, const std::string& op, const std::string& written,
                 Expr* lhs, Expr* rhs, bool cond, KT& t, KT* argTypes = nullptr);
    KNode* chain(IKernel& k, const Callable* c, ChainExpr* ch, KT& t);
    KNode* stmts(IKernel& k, const Callable& c, const std::vector<StmtPtr>& ss, bool tail);
    KNode* stmt(IKernel& k, const Callable& c, Stmt* s, bool tail);
    // loop kernels
    KNode* lstmts(IKernel& k, const std::vector<StmtPtr>& ss);
    KNode* lstmt(IKernel& k, Stmt* s);
    KNode* lbody(IKernel& k, Block* b, bool ownScope);
    KNode* lrange(IKernel& k, Expr* e, KNode*& hi);
    KNode* ltail(IKernel& k, const std::vector<StmtPtr>& ss);
    KNode* lif(IKernel& k, IfStmt* is, bool tail);
    KNode* lchain(IKernel& k, const ChainPlan& p, size_t i, int cur);   // SPEED-PLAN S3a
    const LSym* lookup(const std::string& name);
    // objects held as slots (OBJECT-KERNEL-PLAN.md)
    ClassInfo* kernelClass(const NameTerm* nt);
    ClassInfo* objClass(Expr* e);
    const LOuterObj* outerObj(const VarExpr* v);
    int objMethod(ClassInfo* ic, const std::string& name, size_t nargs, Callable*& mc);
    KNode* objExpr(IKernel& k, const Callable* c, Expr* e, VObj& out);
    KNode* objNew(IKernel& k, const Callable* c, MethodCall* m, VObj& out);
    KNode* objCall(IKernel& k, const Callable* c, const VObj& self, KNode* selfNode, const std::string& name,
                   const std::vector<ExprPtr>* args, VObj* objOut, KT& t, bool sink = false);
    KNode* attrVar(IKernel& k, const Callable* c, VarExpr* v, KT& t);
    KNode* inlBody(IKernel& k, Callable* mc, const VObj& self, std::vector<LSym> params, const std::vector<char>& given,
                   VObj* objOut, KT& t, bool sink, std::vector<KNode*>& seq);
    bool compileMulti(Callable& c, IKernel& k);
    // One argument into the parameter that takes it (`p`: null for a multi's, not chosen yet)
    bool bindArg(IKernel& k, const Callable* c, const Param* p, Expr* ae, bool sink, bool anyRw, std::vector<KNode*>& seq, LSym& out);
    KNode* multiBodies(IKernel& k, const Interpreter::MultiTests& mt, const VObj& self, const std::vector<LSym>& args, bool isSub, KT& t, bool sink);
    KNode* paramTest(IKernel& k, const Param& p, const LSym& arg);
    template <class Leaf>
    KNode* testTree(IKernel& k, const std::vector<KNode*>& tests, size_t nwin, KT t, Leaf&& leaf, size_t i = 0, uint32_t bits = 0);
    // `seq`, then `val`, the value of the whole
    KNode* seqVal(IKernel& k, std::vector<KNode*>& seq, KNode* val, KT t) {
        if (!val || seq.empty()) return val;
        if (seq.size() >= 255) return refuse("a call with too many parts");
        // (a Seq answers its last statement's int64, and an exact number's
        // denominator stays where that statement left it; a Str's road is SSeq)
        seq.push_back(val);
        KNode* n = k.node(t == KT::Str ? KOp::SSeq : KOp::Seq);
        n->kids = k.list(seq.size()); n->nargs = (uint8_t)seq.size();
        for (size_t i = 0; i < seq.size(); i++) n->kids[i] = seq[i];
        return n;
    }
    // The scope the names of the body being compiled in place resolve from:
    // its routine's own. Null in the loop itself, whose names are L->env's.
    Env* bodyEnv() const {
        if (!L || L->bodies.empty()) return nullptr;
        const Callable* b = L->bodies.back();
        return b->closure ? b->closure.get() : global;
    }
    // The variable of the program `name` is there, when it has a slot already
    LOuter* outerNamed(Env* scope, const std::string& name) {
        for (auto& o : L->outer) if (o.scope == scope && o.name == name) return &o;
        for (auto& a : L->aliases) if (!a.cont && a.scope == scope && a.name == name) return &L->outer[a.at];
        return nullptr;
    }
    // `name`, a variable of the program, is written here. From a body compiled
    // in place only where no value is being worked out around the call, and
    // not where a parameter reads the very slot (it was given the variable,
    // and holds the value it had then).
    bool markOuterWritten(const std::string& name) {
        Env* const bs = bodyEnv();
        LOuter* o = outerNamed(bs, name);
        if (!o) return true;
        if (bs) {
            if (!L->sunk.back()) { refuse("a variable of the program written by a call whose value is taken: " + name); return false; }
            for (auto& sc : L->scopes)
                for (auto& s : sc)
                    if (s.ro && s.obj < 0 && s.src.empty() && s.slot == o->slot && (s.t == KT::Str) == (o->t == KT::Str)) {
                        refuse("a variable of the program written while a parameter reads it: " + name);
                        return false;
                    }
        }
        o->written = true;
        return true;
    }
    void wroteCont(LCont& ct) {
        ct.written = true;
        ct.stores++;
        const int ci = (int)(&ct - L->conts.data());
        if (!L->bodies.empty()) ct.alone = true;
        for (int x : L->readBefore) L->lateWrite = L->lateWrite || x == ci;
    }
    void homed(const Callable* mc) {
        for (auto& h : L->homes) if (h.first == mc) return;
        L->homes.push_back({mc, mc->closure});
    }
    void readCont(int ci) { L->readNow.push_back(ci); }
    int attrCont(const VarExpr* v, bool hash, std::string& why);
    void inlined(const Value& v) {
        for (auto& x : L->inlined) if (x.code() == v.code()) return;
        L->inlined.push_back(v);
    }
    bool pickCand(const Value& multi, const std::vector<KT>& ats, Interpreter::MultiTests& mt);
    KNode* subCall(IKernel& k, const Callable* c, Call* call, const Value& f, bool sink, KT& t);
    KNode* nqpOp(IKernel& k, const Callable* c, NqpOp* q, KT& t);
    int objCont(const std::string& name, const std::string& attr, bool hash, std::string& why);
    int gridOf(const std::string& name, Value& cv, std::string& why);
    int contOf(const std::string& name, Value& cv, bool hash, std::string& why);
    bool sinkCall = false;   // the call about to be compiled is a statement: nobody takes its value
    // Where an attempt to compile something started, to go back to when it
    // failed and another way is tried (what it found out about the program stays).
    struct Held {
        size_t scopes, vobjs, selfs, bodies, rets, sunk, floor;
        int loops, givens;
        bool inModifier;
        const std::vector<StmtPtr>* stmtsNow; const std::vector<StmtPtr>* givenBody;
        explicit Held(const LoopCx& x) : scopes(x.scopes.size()), vobjs(x.vobjs.size()), selfs(x.selfs.size()),
            bodies(x.bodies.size()), rets(x.rets.size()), sunk(x.sunk.size()), floor(x.floor), loops(x.loops), givens(x.givens),
            inModifier(x.inModifier), stmtsNow(x.stmtsNow), givenBody(x.givenBody) {}
        void back(LoopCx& x) const {
            x.scopes.resize(scopes); x.vobjs.resize(vobjs); x.selfs.resize(selfs); x.bodies.resize(bodies);
            x.rets.resize(rets); x.sunk.resize(sunk); x.floor = floor; x.loops = loops; x.givens = givens;
            x.inModifier = inModifier; x.stmtsNow = stmtsNow; x.givenBody = givenBody;
        }
    };
    // `&name` is called here: found again at each entry, from the loop's scope
    // or the body's own
    void calledAs(IKernel& k, const std::string& key, Callable* f) {
        if (Env* const bs = bodyEnv()) {
            for (auto& b : L->bodyCalls) if (b.scope == bs && b.key == key) return;
            L->bodyCalls.push_back({bs, key, f});
            return;
        }
        for (auto& kc : k.calls) if (kc.first == key) return;
        k.calls.push_back({key, f});
    }
    ClassInfo* objClassIn(Callable* mc, ClassInfo* ic, const std::vector<ExprPtr>& args);
    bool objClassStmts(const std::vector<StmtPtr>& ss, bool tail, ClassInfo*& cls, int& seen);
    bool objCopy(IKernel& k, const VObj& from, const VObj& to, std::vector<KNode*>& seq);
    bool objShared(const VObj& o);
    void objFresh(const VObj& like, VObj& out);
    KNode* objSeq(IKernel& k, std::vector<KNode*>& seq);
    KNode* inlRet(IKernel& k, Expr* e, bool ret);
    KNode* inlTail(IKernel& k, const std::vector<StmtPtr>& ss);
    int objBox(IKernel& k, Expr* e, const VObj& o, int dst, std::vector<KNode*>& seq);
    // writes (phase 4)
    static bool ownerIn(const std::vector<int>& v, int o) {
        for (int x : v) if (x == o) return true;
        return false;
    }
    bool markAliased(int o) {
        if (o == -1 || o == kMixedOwner || ownerIn(L->oaliased, o)) return true;
        if (ownerIn(L->owritten, o)) { refuse("an object written through one name and held by another"); return false; }
        L->oaliased.push_back(o);
        return true;
    }
    // the object gets a name (or another one): whoever may hold it already is aliased
    bool nameIt(const VObj& o) {
        if (!markAliased(o.owner)) return false;
        for (int x : o.srcs) if (!markAliased(x)) return false;
        return true;
    }
    static void mergeOwner(VObj& into, const VObj& from) {
        if (from.owner != -1 && from.owner != kMixedOwner) into.srcs.push_back(from.owner);
        for (int x : from.srcs) into.srcs.push_back(x);
        if (from.owner != -1) into.owner = kMixedOwner;
    }
    const VAttr* markWritten(const VObj& o, const std::string& attr);
    KNode* attrStore(IKernel& k, const Callable* c, const VObj& obj, KNode* pre, const std::string& attr, Assign* a, KT& t);
    bool objCallIn(const Expr* e);
    bool inlAllSelf = true;   // objClassStmts: every end it has seen is `self`
    KNode* needBox(const std::string& name) {
        if (L->isBoxed(name)) return refuse("an object that leaves the loop: " + name);
        L->boxed.push_back(name);
        L->again = true;
        return refuse("an object that leaves the loop by its name (compiled again): " + name);
    }
    // `slot = v`, in a fresh slot of v's type
    KNode* keep(IKernel& k, KNode* v, KT vt, int& slot) {
        slot = vt == KT::Str ? L->nstr++ : twoWords(vt) ? exactSlot() : L->nint++;
        KNode* n = k.node(vt == KT::Str ? KOp::SSet : twoWords(vt) ? KOp::XSet : KOp::Set);
        n->slot = slot; n->a = v;
        return n;
    }
    KNode* slotRead(IKernel& k, KT st, int slot) {
        KNode* n = k.node(st == KT::Str ? KOp::SVar : twoWords(st) ? KOp::XVar : KOp::Param);
        n->slot = slot;
        return n;
    }
    // containers (task 1)
    int cont(std::string name, bool hash, std::string& why, bool grid = false);
    KNode* contRef(IKernel& k, const Callable* c, Index* ix, KOp op, KT& elem);
    KNode* gridRef(IKernel& k, const Callable* c, Index* ix, KT& t);
    KNode* shapedRef(IKernel& k, const Callable* c, Index* ix, KOp op);
    // An Int or a Str as a string (an Int's text is what `~` and interpolation
    // make of it); null for anything else.
    KNode* asStr(IKernel& k, KNode* n, KT t) {
        if (!n) return nullptr;
        if (t == KT::Str) return n;
        if (t == KT::Bool && L && !L->sub) {   // "True" or "False", as Bool.Str
            KNode* s = k.node(KOp::SCond); s->a = n;
            s->b = k.slit("True");
            s->c = k.slit("False");
            return s;
        }
        if ((t != KT::Int && t != KT::Num && !twoWords(t)) || !L || L->sub) return nullptr;
        KNode* s = k.node(t == KT::Cx ? KOp::SCx : t == KT::Num ? KOp::SNum : t == KT::Exact ? KOp::SExact : KOp::SInt);
        s->a = n; s->slot = L->nstr++;
        return s;
    }
    // An Int or an exact number as an exact number; null for anything else.
    KNode* asExact(IKernel& k, KNode* n, KT t) {
        if (!n) return nullptr;
        if (t == KT::Exact) return n;
        if (t != KT::Int) return nullptr;
        if (n->op == KOp::Lit) { KNode* l = k.node(KOp::XLit); l->lit = n->lit; l->slot = 0; return l; }
        KNode* c = k.node(KOp::XOfInt); c->a = n;
        return c;
    }
    // A slot pair for an exact variable
    int exactSlot() { const int s = L->nint; L->nint += 2; return s; }
    // `Complex.new`'s argument, as a Num: a computed Rat is one too here
    KNode* realPart(IKernel& k, KNode* n, KT t) {
        if (KNode* x = asNum(k, n, t)) return x;
        if (t != KT::Exact) return nullptr;
        KNode* c = k.node(KOp::XToNum); c->a = n;
        return c;
    }
    // An Int or a Num as a Num: an Int literal is converted here, as the
    // generic path would convert it at run time; null for anything else.
    // A Rat literal is taken only beside a Num (ratLitBesideNum), where the
    // generic path reads it as its .Num: that Num is computed here, once.
    KNode* asNum(IKernel& k, KNode* n, KT t) {
        if (!n) return nullptr;
        if (t == KT::Num) return n;
        if (t == KT::Exact && n->op == KOp::XLit) {
            KNode* l = k.node(KOp::Lit);
            l->lit = dbits(n->den ? Value::rat(BigInt((long long)n->lit), BigInt((long long)n->den)).toNum()
                                  : (double)n->lit);
            return l;
        }
        if (t != KT::Int) return nullptr;
        if (n->op == KOp::Lit) { KNode* l = k.node(KOp::Lit); l->lit = dbits((double)n->lit); return l; }
        KNode* c = k.node(KOp::NOfInt); c->a = n;
        return c;
    }
    // A Real as a Complex; null for anything but a Complex, or a number asNum takes
    KNode* asCx(IKernel& k, KNode* n, KT t) {
        if (!n || t == KT::Cx) return n;
        if (!(n = asNum(k, n, t))) return nullptr;
        KNode* c = k.node(KOp::CxOfNum); c->a = n;
        return c;
    }
    // …and one a Real beside a Complex may be: an Int, a Num or a Rat literal
    static bool realOperand(const KNode* n, KT t) { return t == KT::Num || t == KT::Int || (t == KT::Exact && n && n->op == KOp::XLit); }
    KNode* cxBinop(IKernel& k, KOp kop, const std::string& op, KNode* l, KT lt, KNode* r, KT rt, KT& t);
    KNode* mathOf(IKernel& k, const std::string& name, KNode* a, KT at, KT& t);
    bool ownName(const std::string& name) const;
    // `$x * 1.0000001`: a Rat literal (an exact constant) beside a Num, which
    // the generic path reads as the literal's .Num. A computed Rat is refused.
    static bool ratLitBesideNum(const KNode* n, KT t, KT other) {
        return t == KT::Exact && other == KT::Num && n && n->op == KOp::XLit;
    }
    // An expression read as a condition: a Num is true when it is not zero
    // (its bits are not: -0e0).
    KNode* cexpr(IKernel& k, const Callable* c, Expr* e, KT& t) {
        KNode* n = expr(k, c, e, true, t);
        if (n && (t == KT::Num || twoWords(t))) {
            KNode* b = k.node(t == KT::Num ? KOp::NTruth : t == KT::Cx ? KOp::CxTruth : KOp::XTruth); b->a = n; n = b; t = KT::Bool;
        }
        return n;
    }
    // The truth of a condition cexpr reduced to a constant — a literal, a
    // top-level constant, `!`/`not` of one — or -1 when it is decided at run
    // time. Only for what cexpr returns: a bare Lit there is an Int or a Bool
    // (a Num or a Rat comes wrapped in its truth node), so its truth is `!= 0`.
    static int constTruth(const KNode* n) {
        if (n->op == KOp::Lit) return n->lit != 0;
        if (n->op == KOp::Not) { const int v = constTruth(n->a); return v < 0 ? v : !v; }
        return -1;
    }
    // Whether an expression certainly declares nothing (conservative: a node
    // kind not listed may).
    static bool declaresNothing(const Expr* e) {
        if (!e) return true;
        switch (e->kind) {
            case NK::IntLit: case NK::NumLit: case NK::StrLit: case NK::BoolLit:
            case NK::NameTerm: case NK::SelfTerm:
                return true;
            case NK::VarExpr: return !static_cast<const VarExpr*>(e)->declare;
            case NK::InterpStr:
                for (auto& p : static_cast<const InterpStr*>(e)->parts) if (!declaresNothing(p.get())) return false;
                return true;
            case NK::Binary: {
                auto* b = static_cast<const Binary*>(e);
                return declaresNothing(b->lhs.get()) && declaresNothing(b->rhs.get());
            }
            case NK::Unary: return declaresNothing(static_cast<const Unary*>(e)->operand.get());
            case NK::ChainExpr:
                for (auto& o : static_cast<const ChainExpr*>(e)->operands) if (!declaresNothing(o.get())) return false;
                return true;
            case NK::Call:
                for (auto& a : static_cast<const Call*>(e)->args) if (!declaresNothing(a.get())) return false;
                return true;
            case NK::MethodCall: {
                auto* m = static_cast<const MethodCall*>(e);
                if (!declaresNothing(m->inv.get())) return false;
                for (auto& a : m->args) if (!declaresNothing(a.get())) return false;
                return true;
            }
            default: return false;
        }
    }
    // The conditions of an if/elsif chain, front to back (`unless` negated),
    // and the truth of each one that is a constant (constTruth; -1 if not).
    // A branch whose condition is a constant False is never taken, and the
    // branches and the `else` after a constant True are never reached, so the
    // caller compiles none of those bodies: the generic path never runs them
    // either, and what they hold — a `note` under `if DEBUG` with `constant
    // DEBUG = False` — no longer keeps the rest of the routine or loop out of
    // a kernel. Only `conds.size()` branches may be reached; `elseLive` says
    // whether the `else` may. A statement modifier's body declares into the
    // enclosing scope even when it never runs, so unless it certainly
    // declares nothing it is compiled (and judged) as if its condition were
    // decided at run time.
    bool ifConds(IKernel& k, const Callable* c, IfStmt* is, std::vector<KNode*>& conds,
                 std::vector<int>& truth, bool& elseLive) {
        elseLive = true;
        for (size_t bi = 0; bi < is->branches.size(); bi++) {
            KT ct;
            KNode* cn = cexpr(k, c, is->branches[bi].first.get(), ct);
            if (!cn) return false;
            if (ct == KT::Str || ct == KT::Void) { refuse("a Str as a condition"); return false; }
            if (is->isUnless && bi == 0) { KNode* nn = k.node(KOp::Not); nn->a = cn; cn = nn; }
            int v = constTruth(cn);
            if (v >= 0 && is->modifier)
                for (auto& s : is->branches[bi].second->stmts)
                    if (s->kind != NK::ExprStmt || !declaresNothing(static_cast<ExprStmt*>(s.get())->e.get())) v = -1;
            conds.push_back(cn); truth.push_back(v);
            if (v == 1) { elseLive = false; break; }
        }
        return true;
    }
    KNode* refuse(const std::string& why) {
        if (L && L->why.empty()) L->why = why;
        return nullptr;
    }
    void noteOp(const std::string& op) {
        for (auto& o : ops) if (o == op) return;
        ops.push_back(op);
    }
};

int paramIndex(const Callable& c, const std::string& name) {
    const auto& ps = *c.ci().params;
    for (size_t i = 0; i < ps.size(); i++)
        if (ps[i].name == name) return (int)i;
    return -1;
}

// A full-width native int: what a kernel's int64 holds exactly (a sized one
// wraps at its own width, which no bail would catch)
bool nativeIntTypeName(const std::string& t) { return t == "int" || t == "int64"; }
// Is `name` a parameter of `c` declared `int`? Its reads are then marked
// nativeIntRead, and that is the one mark a plain read of it carries.
bool nativeIntParam(const Callable& c, const std::string& name) {
    const int i = paramIndex(c, name);
    return i >= 0 && nativeIntTypeName((*c.ci().params)[i].type);
}

bool plainVarRead(const VarExpr* v, bool topicCall = false) {
    return !v->declare && !v->viaPseudoPkg && !v->pkgSymbol && !v->processScoped &&
           !v->nativeIntRead && !v->nativeNumRead && !v->nativeStrRead && (topicCall || !v->synthTopic);
}
// …or of a variable declared `int` / `num` (of any width: its value says which)
bool nativeVarRead(const VarExpr* v) {
    return (v->nativeIntRead || v->nativeNumRead) && !v->declare && !v->viaPseudoPkg && !v->pkgSymbol &&
           !v->processScoped && !v->nativeStrRead && !v->synthTopic;
}

// …or `str`
bool nativeStrVarRead(const VarExpr* v) {
    return v->nativeStrRead && !v->nativeIntRead && !v->nativeNumRead && !v->declare && !v->viaPseudoPkg &&
           !v->pkgSymbol && !v->processScoped && !v->synthTopic;
}

// `$name`: no twigil, not the topic, not a package name. (The topic is a loop
// kernel's own variable when it is the loop's, and found as a local first.)
bool plainScalarName(const std::string& n) {
    if (n.size() < 2 || n[0] != '$') return false;
    const char c = n[1];
    if (!(ascii::isalpha((unsigned char)c) || c == '_')) return false;
    if (n == "$_") return false;
    return n.find("::") == std::string::npos;
}

// A value a kernel slot may hold as its number or its text alone. Read-only
// bindings are fine for a read; a slot the kernel writes is checked again as a
// container at entry (bindOuter).
inline bool plainIntValue(const Value& v) {
    return v.t == VT::Int && !v.x_ && v.pk_ == PK::None && !v.natBits() && !v.natSigned && !v.natFloat &&
           !v.b && !v.isList && !v.objKeyed && !v.namedArg && v.enumName().empty() && v.enumType().empty() &&
           v.hashKind.empty() && v.s.empty();
}
inline bool plainNumValue(const Value& v) {
    return v.t == VT::Num && !v.x_ && v.pk_ == PK::None && !v.natBits() && !v.natSigned && !v.natFloat &&
           !v.b && !v.isList && !v.objKeyed && !v.namedArg && v.enumName().empty() && v.enumType().empty() &&
           v.hashKind.empty() && v.s.empty();
}
// A FULL-WIDTH native's value, `int` / `int64` or `num` / `num64`: the same
// number a plain one is, and arithmetic on it the same until a result leaves
// int64, where the kernel bails and the native path wraps. The write-back sets
// the number in place, so the cell stays the native it was. (A sized native
// wraps or rounds at its own width, which nothing here would do.)
inline bool nativeInt64Value(const Value& v) {
    return v.t == VT::Int && v.natBits() == 64 && v.natSigned && !v.natFloat && !v.x_ && v.pk_ == PK::None &&
           !v.b && !v.isList && !v.objKeyed && !v.namedArg && v.enumName().empty() && v.enumType().empty() &&
           v.hashKind.empty() && v.s.empty();
}
inline bool nativeNum64Value(const Value& v) {
    return v.t == VT::Num && v.natBits() == 64 && v.natFloat && !v.x_ && v.pk_ == PK::None &&
           !v.b && !v.isList && !v.objKeyed && !v.namedArg && v.enumName().empty() && v.enumType().empty() &&
           v.hashKind.empty() && v.s.empty();
}
// A Rat whose numerator and denominator both fit an int64 (not a FatRat, not
// a zero denominator, no tag, no cold block: its parts are its PK::Rat body)
inline bool plainRatValue(const Value& v) {
    if (v.t != VT::Rat || v.x_ || v.pk_ != PK::Rat || v.natBits() || v.natSigned || v.natFloat || v.b ||
        v.isList || v.objKeyed || v.namedArg || !v.enumName().empty() || !v.enumType().empty() ||
        !v.hashKind.empty() || !v.s.empty() || v.fatRat())
        return false;
    const RatBody& x = *v.ratBody();
    if (!x.num.fitsLL() || !x.den.fitsLL()) return false;
    return x.den.toLL() > 0;
}
// A Complex with nothing but its imaginary part in the cold block
inline bool plainCxValue(const Value& v) {
    if (v.t != VT::Complex || !v.x_ || v.pk_ != PK::None || v.natBits() || v.natSigned || v.natFloat || v.b || v.isList ||
        v.objKeyed || v.namedArg || !v.enumName().empty() || !v.enumType().empty() || !v.hashKind.empty() || !v.s.empty())
        return false;
    const ValueExt& x = *v.x_;
    return !x.big && !x.pairKey && !x.cont && !x.seqTok && !x.holdsCells;
}
inline Cx cxOfValue(const Value& v) { return {v.n, v.im()}; }
inline Value cxValue(int64_t re, int64_t im) { return Value::complex(bitsd(re), bitsd(im)); }
inline bool plainBoolValue(const Value& v) {
    return v.t == VT::Bool && !v.x_ && v.pk_ == PK::None && !v.natBits() && !v.natSigned && !v.natFloat &&
           !v.isList && !v.objKeyed && !v.namedArg && v.enumName().empty() && v.enumType().empty() &&
           v.hashKind.empty() && v.s.empty();
}
inline bool plainStrValue(const Value& v) {
    return v.t == VT::Str && !v.x_ && v.pk_ == PK::None && !v.natBits() && !v.natSigned && !v.natFloat &&
           !v.b && !v.isList && !v.objKeyed && !v.namedArg && v.enumName().empty() && v.enumType().empty() &&
           v.hashKind.empty();
}

// An `@a` / `%h` a loop kernel may read and write in place: one whose element
// store is a plain store and nothing more. Not a List or a Map (immutable),
// not typed, shaped, native or lazy, no `is default`, no bound elements, no
// object keys, no Set/Bag/Mix or other tagged kind. (`rowRead`: a grid's
// row, only read, may be itemized — `@g[i] = [...]` stores one so.)
inline bool plainContainer(const Value& v, bool hash, bool rowRead = false) {
    if (v.isList || (v.itemized && !rowRead) || v.objKeyed || v.namedArg || !v.enumName().empty() || !v.enumType().empty() ||
        !v.hashKind.empty() || !v.s.empty() || v.natBits() || v.natSigned || v.natFloat)
        return false;
    if (hash ? (v.t != VT::Hash || v.pk_ != PK::Hash || !v.hash() || v.hash()->hasObjKeys())
             : (v.t != VT::Array || v.pk_ != PK::List || !v.arr()))
        return false;
    if (v.x_) {
        const ValueExt& x = *v.x_;
        if (x.holdsCells || x.big || x.pairKey || x.seqTok) return false;
        if (x.cont) {
            const ValueContExt& c = *x.cont;
            if (c.elemDefault || c.ext || c.shape || !c.ofType.empty()) return false;
        }
    }
    return true;
}
// …or a packed Num array (a self-packed one, JSC-VALUES-2026-11-07, or a
// `my num @a`), whose words a kernel reads and stores in place as Nums:
// nothing in a kernel can unpack, grow or replace it. An untyped Array that
// packed itself is a container of its Ints or Nums like a plain Array of
// them, and the same kernel takes either: CGet, CNGet, the stores and the op=
// and step nodes look, on each access, whether the container is words (it may
// pack, or unpack, between two entries of one compiled loop). A `my int @a`
// is no such container: its stores wrap, and a kernel's Ints do not.
inline bool plainPackedWords(const Value& v, bool isNum) {
    return v.t == VT::Array && v.packedLive() && v.packed()->isNum == isNum &&
           (isNum || v.packed()->selfPacked) && !v.isList && !v.itemized && !v.objKeyed &&
           v.hashKind.empty() && v.s.empty() && v.enumName().empty() && v.enumType().empty() && !v.elemDefault() &&
           !v.shape();
}
// …or a `my num @m[R;C]`, every row of which is still its words: `@m[i;j]` is
// then the word i*C + j would name in one block, and a store of a Num is a
// store of its bits, as shapedLeafRow's lanes do it
inline bool shapedNums(const Value& v) {
    if (v.t != VT::Array || v.pk_ != PK::List || !v.arr() || v.isList || v.itemized || v.objKeyed || v.readonly || !v.hashKind.empty() ||
        !v.s.empty() || !v.enumName().empty() || !v.enumType().empty() || v.elemDefault() || v.ext() || v.holdsContainers() ||
        !v.shape() || v.shape()->size() != 2 || (*v.shape())[0] != (long long)v.arr()->size() || v.arr()->empty())
        return false;
    for (const Value& r : *v.arr())
        if (r.t != VT::Array || !r.packedLive() || !r.packed()->isNum || r.packed()->selfPacked || r.readonly || r.elemDefault() ||
            (long long)r.packed()->w.size() != (*v.shape())[1])
            return false;
    return true;
}
// …and an element a container store may simply replace: a plain Int or Str,
// or the Any of a hole
inline bool plainAnyValue(const Value& v) {
    return v.t == VT::Any && !v.x_ && v.pk_ == PK::None && !v.natBits() && !v.b && !v.isList &&
           v.hashKind.empty() && v.s.empty();
}
bool plainContName(const std::string& n, char sigil) {
    if (n.size() < 2 || n[0] != sigil) return false;
    const char c = n[1];
    if (!(ascii::isalpha((unsigned char)c) || c == '_')) return false;
    return n.find("::") == std::string::npos;
}

// Can evaluating `e` change anything? (An assignment or a ++/-- anywhere in it.)
// With a name, whether it can change that variable.
bool sideEffect(const Expr* e, const std::string* name = nullptr) {
    if (!e) return false;
    auto hits = [&](const Expr* t) { return !name || (t && t->kind == NK::VarExpr && static_cast<const VarExpr*>(t)->name == *name); };
    switch (e->kind) {
        case NK::Assign: {
            auto* a = static_cast<const Assign*>(e);
            return hits(a->target.get()) || sideEffect(a->target.get(), name) || sideEffect(a->value.get(), name);
        }
        case NK::Unary: {
            auto* u = static_cast<const Unary*>(e);
            return ((u->op == "++" || u->op == "--") && hits(u->operand.get())) || sideEffect(u->operand.get(), name);
        }
        case NK::Binary: {
            auto* b = static_cast<const Binary*>(e);
            return sideEffect(b->lhs.get(), name) || sideEffect(b->rhs.get(), name);
        }
        case NK::ChainExpr:
            for (auto& o : static_cast<const ChainExpr*>(e)->operands) if (sideEffect(o.get(), name)) return true;
            return false;
        case NK::Ternary: {
            auto* t = static_cast<const Ternary*>(e);
            return sideEffect(t->cond.get(), name) || sideEffect(t->then.get(), name) || sideEffect(t->els.get(), name);
        }
        case NK::Index: return sideEffect(static_cast<const Index*>(e)->index.get(), name);
        case NK::MethodCall: {
            auto* m = static_cast<const MethodCall*>(e);
            if (m->method == "push" && !name) return true;
            for (auto& a : m->args) if (sideEffect(a.get(), name)) return true;
            return sideEffect(m->inv.get(), name);
        }
        case NK::InterpStr:
            for (auto& p : static_cast<const InterpStr*>(e)->parts) if (sideEffect(p.get(), name)) return true;
            return false;
        case NK::Call:
            for (auto& a : static_cast<const Call*>(e)->args) if (sideEffect(a.get(), name)) return true;
            return false;
        case NK::Pair: return sideEffect(static_cast<const PairExpr*>(e)->value.get(), name);
        case NK::NqpOp:
            for (auto& x : static_cast<const NqpOp*>(e)->args) if (sideEffect(x.get(), name)) return true;
            return false;
        default: return false;
    }
}

// The slot a variable declared with a core type has, Void for any other type.
KT declaredKind(const std::string& type) {
    return type == "Int" || type == "int" || type == "int64" ? KT::Int : type == "Num" || type == "num" || type == "num64" ? KT::Num
         : type == "Str" ? KT::Str : type == "Bool" ? KT::Bool : type == "Complex" ? KT::Cx : KT::Void;
}

// `f($i, $i++)`, `$i * $i++`: an operand that is a variable is read once those
// after it have run (readsLate, InterpreterCore.cpp). A kernel reads it where
// it stands, so one that a later operand changes is left to the general path.
bool changedLater(const Expr* e, const Expr* later) {
    if (e && e->kind == NK::Pair) e = static_cast<const PairExpr*>(e)->value.get();
    return e && e->kind == NK::VarExpr && sideEffect(later, &static_cast<const VarExpr*>(e)->name);
}
bool changedLater(const std::vector<ExprPtr>& args) {
    for (size_t i = 0; i < args.size(); i++)
        for (size_t j = i + 1; j < args.size(); j++) if (changedLater(args[i].get(), args[j].get())) return true;
    return false;
}

// Does `e` read the variable `name`? (Over the expression kinds a kernel
// compiles, which are the only ones this is asked about.)
bool mentions(const Expr* e, const std::string& name) {
    if (!e) return false;
    switch (e->kind) {
        case NK::VarExpr: return static_cast<const VarExpr*>(e)->name == name;
        case NK::Binary: {
            auto* b = static_cast<const Binary*>(e);
            return mentions(b->lhs.get(), name) || mentions(b->rhs.get(), name);
        }
        case NK::Unary: return mentions(static_cast<const Unary*>(e)->operand.get(), name);
        case NK::ChainExpr:
            for (auto& o : static_cast<const ChainExpr*>(e)->operands) if (mentions(o.get(), name)) return true;
            return false;
        case NK::Ternary: {
            auto* t = static_cast<const Ternary*>(e);
            return mentions(t->cond.get(), name) || mentions(t->then.get(), name) || mentions(t->els.get(), name);
        }
        case NK::Assign: {
            auto* a = static_cast<const Assign*>(e);
            return mentions(a->target.get(), name) || mentions(a->value.get(), name);
        }
        case NK::Call:
            for (auto& a : static_cast<const Call*>(e)->args) if (mentions(a.get(), name)) return true;
            return false;
        case NK::NqpOp:
            for (auto& a : static_cast<const NqpOp*>(e)->args) if (mentions(a.get(), name)) return true;
            return false;
        default: return false;
    }
}

const LSym* Compiler::lookup(const std::string& name) {
    for (size_t i = L->scopes.size(); i-- > L->floor;)
        for (auto& s : L->scopes[i])
            if (s.name == name) return &s;
    return nullptr;
}

// --- objects held as slots (OBJECT-KERNEL-PLAN.md) ----------------------------
//
// `my $p = Point.new(x => A, y => B)` in a loop body, where nothing but method
// calls ever touches $p: the object is never made. Its attributes are slots of
// the frame, `$p.x` reads one, and `$p.m(…)` is m's body compiled in place with
// those slots as `$.x` / `$!x` — when the class is one whose `.new` is the
// plain default construction with nothing after it (plainNewClass's 1, a
// PlainFill with no hooks) and the method's body is one expression over its
// parameters, its attributes and such calls. The class is known from the
// `.new` that made the object, so nothing is guessed and nothing is checked
// per call; what can change between entries (a class, role or subset declared
// since, a lexical of the class's name, a wrapped method) is asked at each
// entry. An object used any other way — stored, passed, returned from the
// loop, interpolated — refuses the kernel, as every object did before.

// A method body the kernel can compile in place, read from the syntax alone:
// what it may mention.
// `self!m(…)`: a private method, kept in its class under the name `!m`. (On any
// other invocant, or with a class named, the call asks for permission.)
bool bangInlinable(const MethodCall* m) {
    return !m->bang || (m->inv && m->inv->kind == NK::SelfTerm && m->method.find("::") == std::string::npos);
}
std::string calledName(const MethodCall* m) { return m->bang ? "!" + m->method : m->method; }

bool inlSafe(const Expr* e) {
    if (!e) return false;
    switch (e->kind) {
        case NK::IntLit: case NK::NumLit: case NK::BoolLit: case NK::StrLit: case NK::SelfTerm: return true;
        case NK::VarExpr: {
            auto* v = static_cast<const VarExpr*>(e);
            return (plainVarRead(v) || ((nativeVarRead(v) || nativeStrVarRead(v)) && v->attrBare.empty())) &&
                   (v->attrBare.empty() ? plainScalarName(v->name) || plainContName(v->name, '@') || plainContName(v->name, '%')
                                        : v->name[0] == '$' ? v->attrTwin.empty() : v->name.size() > 2 && v->name[1] == '!');
        }
        case NK::NameTerm: return true;   // (which: a top-level constant, expr())
        case NK::ChainExpr:
            for (auto& o : static_cast<const ChainExpr*>(e)->operands) if (!inlSafe(o.get())) return false;
            return true;
        case NK::Call: {   // (of what: subCall, or a kernel of its own)
            auto* c = static_cast<const Call*>(e);
            if (c->callee || c->name.empty() || c->dotAmp) return false;
            for (auto& a : c->args)
                if (!a || (a->kind == NK::Pair ? !syntacticNamedPair(a.get()) || !inlSafe(static_cast<const PairExpr*>(a.get())->value.get())
                                               : !inlSafe(a.get())))
                    return false;
            return true;
        }
        case NK::Binary: return inlSafe(static_cast<const Binary*>(e)->lhs.get()) && inlSafe(static_cast<const Binary*>(e)->rhs.get());
        // `"…"`: every double-quoted literal is one, interpolating or not
        case NK::InterpStr:
            for (auto& p : static_cast<const InterpStr*>(e)->parts) if (!inlSafe(p.get())) return false;
            return true;
        case NK::Unary: {
            auto* u = static_cast<const Unary*>(e);
            if (u->op == "++" || u->op == "--") {   // of a variable, `$!x`, or an element
                if (u->operand && u->operand->kind == NK::Index) return inlSafe(u->operand.get());
                auto* ov = u->operand && u->operand->kind == NK::VarExpr ? static_cast<const VarExpr*>(u->operand.get()) : nullptr;
                return ov && (plainVarRead(ov) || (nativeVarRead(ov) && ov->attrBare.empty())) && (ov->attrBare.empty() ? plainScalarName(ov->name)
                                                 : ov->name.size() > 2 && ov->name[0] == '$' && ov->name[1] == '!' && ov->attrTwin.empty());
            }
            return inlSafe(u->operand.get());
        }
        case NK::Ternary: {
            auto* t = static_cast<const Ternary*>(e);
            return inlSafe(t->cond.get()) && inlSafe(t->then.get()) && inlSafe(t->els.get());
        }
        case NK::MethodCall: {
            auto* m = static_cast<const MethodCall*>(e);
            if (m->methodExpr || m->maybe || m->allMode || !bangInlinable(m) || m->mutate || m->hyper || m->meta ||
                !m->methodQual.empty() || !m->inv)
                return false;
            const bool isNew = m->inv->kind == NK::NameTerm;
            if (isNew ? m->method != "new" : !inlSafe(m->inv.get())) return false;
            for (auto& a : m->args) {
                if (!a || (isNew && a->kind != NK::Pair) || (a->kind == NK::Pair && !syntacticNamedPair(a.get()))) return false;
                if (!inlSafe(a->kind == NK::Pair ? static_cast<const PairExpr*>(a.get())->value.get() : a.get())) return false;
            }
            return true;
        }
        case NK::Assign: {   // `my $t = E`, `$t = E`, `$t += E` of the body's own variables
            auto* a = static_cast<const Assign*>(e);
            if (a->userOp || a->containerSigil || !a->target || !inlSafe(a->value.get())) return false;
            if (a->target->kind == NK::MethodCall)   // `self.x = E`, `$o.x = E`: an `is rw` accessor
                return static_cast<const MethodCall*>(a->target.get())->args.empty() && inlSafe(a->target.get());
            if (a->target->kind == NK::Index) return inlSafe(a->target.get());   // `@a[E] = …`: a container's element
            if (a->target->kind != NK::VarExpr) return false;
            auto* tv = static_cast<const VarExpr*>(a->target.get());
            return tv->attrBare.empty() ? plainScalarName(tv->name)   // (…or `$!x = E`)
                                        : tv->name.size() > 2 && tv->name[0] == '$' && tv->name[1] == '!' && tv->attrTwin.empty();
        }
        case NK::NqpOp:
            for (auto& a : static_cast<const NqpOp*>(e)->args) if (!inlSafe(a.get())) return false;
            return true;   // (which ops: nqpOp)
        case NK::Index: {   // `@a[EXPR]`, `%h{EXPR}`, `@!a[EXPR]`, `@g[EXPR][EXPR]`
            auto* ix = static_cast<const Index*>(e);
            return ix->base && (ix->base->kind == NK::VarExpr || ix->base->kind == NK::Index) && inlSafe(ix->base.get()) &&
                   ix->index && inlSafe(ix->index.get());
        }
        default: return false;
    }
}

// The same for a body of statements: expressions, `if` / `elsif` / `else` and
// `return VALUE`.
// (`drop`: how many at the end are not asked about)
bool inlSafeStmts(const std::vector<StmtPtr>& ss, int depth = 0, size_t drop = 0) {
    if (ss.size() <= drop || depth > 8) return false;
    for (size_t at = 0; at + drop < ss.size(); at++) {
        const Stmt* s = ss[at].get();
        if (!s || !s->label.empty()) return false;
        if (s->kind == NK::ExprStmt) { if (!inlSafe(static_cast<const ExprStmt*>(s)->e.get())) return false; }
        else if (s->kind == NK::ReturnStmt) {
            auto* r = static_cast<const ReturnStmt*>(s);
            if (r->isRw || !inlSafe(r->value.get())) return false;
        }
        else if (s->kind == NK::IfStmt) {
            auto* is = static_cast<const IfStmt*>(s);
            for (auto& br : is->branches)
                if (!inlSafe(br.first.get()) || !br.second || !inlSafeStmts(br.second->stmts, depth + 1)) return false;
            if (is->elseBlock && !inlSafeStmts(is->elseBlock->stmts, depth + 1)) return false;
        }
        else return false;
    }
    return true;
}

// `sub f(… --> Nil)`: it answers Nil whatever its body's last value, which the
// parser writes as a last statement of its own (nilTail: how many that is)
bool nilSub(const Callable& c) { return retLiteralText(c.ci().retLiteral) == "Nil" || c.cold().retType == "Nil"; }
size_t nilTail(const Callable& c) { return c.ci().retLiteral ? 1 : 0; }

// Has it a `return`? (Of the statements inlSafeStmts allows)
bool anyReturn(const std::vector<StmtPtr>& ss) {
    for (auto& s : ss) {
        if (s->kind == NK::ReturnStmt) return true;
        if (s->kind != NK::IfStmt) continue;
        auto* is = static_cast<const IfStmt*>(s.get());
        for (auto& br : is->branches) if (anyReturn(br.second->stmts)) return true;
        if (is->elseBlock && anyReturn(is->elseBlock->stmts)) return true;
    }
    return false;
}

// …and what it must be: a plain `method` with `$` parameters and a body of
// one expression or of such statements. Or a `sub` (isSub), whose parameter may
// be `is rw` and whose return type may be Nil; or either as the candidate of a
// multi that pickCand chose.
bool inlShape(const Callable& c, size_t nargs, bool isSub = false, bool cand = false) {
    const auto& i = c.ci();
    if (i.isMethod == isSub || i.subAsMethod || i.isBlock || i.builtin || c.cold().isNative || i.isMultiDispatcher ||
        (i.isMultiCandidate && !cand) || i.isProto || i.isProtoBody || i.isWhateverCode || i.isRegexRoutine || i.isStub ||
        i.isSubmethod || c.cold().deprecated || i.testAssertion || i.isCached || !i.body || i.body->empty() ||
        !i.placeholders.empty() || i.usesArgs || i.implicitArgs ||
        c.cold().hasPrimed || i.retRw || !((c.cold().retType.empty() && !i.retLiteral) || (isSub && nilSub(c))) || !c.cold().wrappers.empty())
        return false;
    const size_t np = i.params ? i.params->size() : 0;
    if (nargs > np || np > (size_t)kMaxParams) return false;
    for (size_t k = 0; k < np; k++) {
        auto& p = (*i.params)[k];
        const bool cont = p.sigil == '@' || p.sigil == '%';
        if ((p.sigil != '$' && !cont) || p.slurpy || p.invocant || p.isCopy || (p.isRw && !isSub) || p.isRaw ||
            p.subSig || (p.litVal && !cand) || (p.whereExpr && !cand) || (p.hadWhere && !p.whereExpr) || p.defConstraint > 1 || p.coerce ||
            p.typeCapture || p.codeSig || !p.captureName.empty() || !p.shapeDims.empty())
            return false;
        // `:$by`: under its own name only
        if (p.named && (cont || !plainScalarName(p.name) || p.aliasBoth || !p.aliasKeys.empty() ||
                        !(p.namedKey.empty() || p.namedKey == p.name.substr(1))))
            return false;
        if (cont && (!p.type.empty() || p.defaultVal || p.isRw || !plainContName(p.name, p.sigil))) return false;
        // (a multi's candidate may leave one unnamed: `f(0)`, `f(Int $ where …)`)
        if (!cont && !plainScalarName(p.name) && !(cand && p.name.size() < 2)) return false;
        if (p.defaultVal && (p.isRw || !inlSafe(p.defaultVal.get()))) return false;
    }
    return inlSafeStmts(*i.body, 0, nilTail(c));
}
// A `where` a kernel can ask: an expression with no effect, whose `*`s `stars`
// counts. A `*` curries an operator of numbers and nothing else here, and none
// is looked for in a block (`inBlock`), where it would make a closure.
bool whereSafe(const Expr* e, bool inBlock, int& stars) {
    if (!e) return false;
    switch (e->kind) {
        case NK::IntLit: case NK::NumLit: case NK::StrLit: case NK::BoolLit: return true;
        case NK::Whatever:
            stars++;
            return !inBlock && !static_cast<const WhateverExpr*>(e)->hyper && !static_cast<const WhateverExpr*>(e)->curryClosed;
        case NK::InterpStr:
            for (auto& p : static_cast<const InterpStr*>(e)->parts) if (!p || p->kind != NK::StrLit) return false;
            return true;
        case NK::VarExpr: return plainVarRead(static_cast<const VarExpr*>(e)) && static_cast<const VarExpr*>(e)->attrBare.empty();
        case NK::Unary: {
            auto* u = static_cast<const Unary*>(e);
            return !u->postfix && (u->op == "-" || (inBlock && (u->op == "!" || u->op == "not"))) && whereSafe(u->operand.get(), inBlock, stars);
        }
        case NK::Binary: {
            auto* b = static_cast<const Binary*>(e);
            static const char* const ops[] = {"+", "-", "*", "div", "%", "mod", "%%", "==", "!=", "<", "<=", ">", ">=",
                                              "eq", "ne", "lt", "le", "gt", "ge"};
            bool ok = inBlock && (b->op == "&&" || b->op == "||" || b->op == "and" || b->op == "or");
            for (const char* o : ops) ok = ok || b->op == o;
            return ok && !b->curryClosed && whereSafe(b->lhs.get(), inBlock, stars) && whereSafe(b->rhs.get(), inBlock, stars);
        }
        default: return false;
    }
}
// (one expression: compiled as a value, with no slot for it)
inline Expr* inlOneExpr(const Callable& c) {
    auto& b = *c.ci().body;
    // (`return E` alone is E: a method's value is decontainerized either way,
    // and a kernel's values hold no container)
    if (b.size() == 1 && b[0]->kind == NK::ReturnStmt) {
        auto* r = static_cast<ReturnStmt*>(b[0].get());
        return r->isRw ? nullptr : r->value.get();
    }
    if (b.size() != 1 || b[0]->kind != NK::ExprStmt) return nullptr;
    Expr* e = static_cast<ExprStmt*>(b[0].get())->e.get();
    if (e->kind == NK::Assign) {   // (a write to an attribute has a value; `my $t = …` alone has none)
        auto* tg = static_cast<Assign*>(e)->target.get();
        if (tg && tg->kind == NK::VarExpr && static_cast<VarExpr*>(tg)->attrBare.empty()) return nullptr;
    }
    return e;
}

// Which parameter each argument is for (`to`), a named one by its name; and
// which parameters are given one. False when an argument has no parameter, or
// a parameter with no default has no argument.
bool mapArgs(const std::vector<Param>& ps, const std::vector<ExprPtr>& args, std::vector<int>& to, std::vector<char>& given) {
    to.assign(args.size(), -1);
    given.assign(ps.size(), 0);
    size_t at = 0;
    for (size_t i = 0; i < args.size(); i++) {
        const Expr* a = args[i].get();
        if (!a) return false;
        size_t k = 0;
        if (a->kind == NK::Pair) {
            if (!syntacticNamedPair(a) || static_cast<const PairExpr*>(a)->keyExpr || !static_cast<const PairExpr*>(a)->value) return false;
            const std::string& key = static_cast<const PairExpr*>(a)->key;
            while (k < ps.size() && !(ps[k].named && ps[k].name.compare(1, std::string::npos, key) == 0)) k++;
        }
        else {
            while (at < ps.size() && ps[at].named) at++;
            k = at++;
        }
        if (k >= ps.size() || given[k]) return false;
        given[k] = 1;
        to[i] = (int)k;
    }
    for (size_t k = 0; k < ps.size(); k++) if (!given[k] && !ps[k].defaultVal) return false;
    return true;
}
// (an argument's value: a named one's is its Pair's)
inline Expr* argValue(const ExprPtr& a) { return a->kind == NK::Pair ? static_cast<PairExpr*>(a.get())->value.get() : a.get(); }

// A parameter's type, when it is one the argument's kernel type already is
bool paramTakes(const std::string& type, KT t) {
    return type.empty() || type == "Any" || type == "Mu" || (type == "Cool" && t != KT::Bool) ||
           (type == "Int" && t == KT::Int) || (type == "Num" && t == KT::Num) || (type == "Str" && t == KT::Str) ||
           (type == "Bool" && t == KT::Bool) || (type == "Complex" && t == KT::Cx) ||
           (nativeIntTypeName(type) && t == KT::Int) || (type == "num" && t == KT::Num) || (type == "str" && t == KT::Str);
}

// …of a multi's candidate, already chosen for these types
bool candTakes(const std::string& type, KT t) {
    return paramTakes(type, t) || type == "Cool" || ((type == "Real" || type == "Numeric") && t != KT::Str && !(t == KT::Cx && type == "Real")) || (type == "Stringy" && t == KT::Str);
}
// A value of a kernel type, for asking a multi which candidate takes one
Value kindSample(KT t) {
    return t == KT::Int ? Value::integer(1) : t == KT::Num ? Value::number(1) : t == KT::Str ? Value::str("a") : Value::boolean(true);
}
// What a multi's own dispatch would choose for arguments of these types
// (multiPickByShape). False where that depends on more than the types and what
// its candidates' `where`s and literals say.
bool pickByKinds(Interpreter& I, Callable& multi, const std::vector<KT>& ats, Interpreter::MultiTests& mt) {
    ValueList as;
    for (KT t : ats) {
        if (t != KT::Int && t != KT::Num && t != KT::Str && t != KT::Bool) return false;
        as.push_back(kindSample(t));
    }
    return I.multiPickByShape(multi, as, mt);
}
std::vector<const Callable*> winners(const Interpreter::MultiTests& mt) {
    std::vector<const Callable*> w;
    for (auto* v : mt.win) w.push_back(v ? v->code() : nullptr);
    return w;
}
// Is it still what a dispatch would choose? (moved: the symbol generation has)
bool pickHolds(Interpreter& I, const PickFact& pf, bool moved) {
    if (pf.mc->cold().candidates.size() != pf.ncand) return false;
    if (!moved) return true;
    Interpreter::MultiTests mt;
    return pickByKinds(I, *pf.mc, pf.ats, mt) && winners(mt) == pf.win;
}

// The class a bare name is in scope `e`, when `NAME.new(…)` there is the plain
// default construction: what the scope binds the name to (a class declares
// its name where it is written), or a class no scope binds. Null for a name
// that is a routine's or a term's.
ClassInfo* kernelClassIn(Interpreter& I, Env* e, const std::string& name, const std::string& subKey,
                         const std::string& termKey) {
    if (!e || e->find(subKey) || e->find(termKey)) return nullptr;
    const Value* b = e->find(name);
    if (b ? b->t != VT::Type : !I.classes_.count(name)) return nullptr;
    return I.plainNewClassOf(b ? *b : Value::typeObj(name));
}

// …and when that construction is the plain fill and nothing else: asked once
// per term, from the loop's scope and, for a term in a method body, the
// method's own, which must agree.
ClassInfo* Compiler::kernelClass(const NameTerm* nt) {
    for (auto& d : L->classes) if (d.first == nt) return d.second;
    if (!nt->ofType.empty() || nt->defConstraint || nt->pkgSelf || nt->symbolicStrict || !L->interp || !L->env ||
        nt->name.find("::") != std::string::npos)
        return nullptr;
    Interpreter& I = *const_cast<Interpreter*>(L->interp);
    if (L->threads || I.anyRevSwitch_ || I.haveCustomHows_.load(std::memory_order_relaxed)) return nullptr;
    const std::string subKey = "&" + nt->name, termKey = "&term:<" + nt->name + ">";
    ClassInfo* ci = kernelClassIn(I, L->env, nt->name, subKey, termKey);
    if (!ci || attrsShadowed(ci)) return nullptr;
    if (!L->bodies.empty() && kernelClassIn(I, L->bodies.back()->closure.get(), nt->name, subKey, termKey) != ci)
        return nullptr;
    const PlainFill* pf = plainFillPlan(*ci);
    if (!pf->ok || !pf->noHooks) return nullptr;
    for (auto& sl : pf->slots) if (sl.key != sl.name) return nullptr;
    L->classes.emplace_back(nt, ci);
    return ci;
}

// What `.NAME(…)` on an instance of `ic` reaches: 1 a method to compile in
// place (mc), 2 a public `$` attribute's accessor, 3 a multi (mc: the
// dispatcher) whose candidate the arguments decide, 0 anything else.
// A private method is that of the class whose method calls it, not the
// object's: `!name` is taken only where every class of the ancestry that has
// one has the same.
bool onePrivate(const ClassInfo* c, const std::string& name, const Callable*& seen) {
    if (!c) return true;
    if (auto it = c->methods.find(name); it != c->methods.end()) {
        const Callable* m = it->second.t == VT::Code ? it->second.code() : nullptr;
        if (!m || (seen && seen != m)) return false;
        seen = m;
    }
    if (!onePrivate(c->parent.get(), name, seen)) return false;
    for (auto& p : c->extraParents) if (!onePrivate(p.get(), name, seen)) return false;
    return true;
}
int objMethodOf(Interpreter& I, ClassInfo* ic, const std::string& name, size_t nargs, Callable*& mc) {
    mc = nullptr;
    if (const Callable* seen = nullptr; name[0] == '!' && !onePrivate(ic, name, seen)) return 0;
    if (Value* um = ic->findMethodForCall(name, I.langRev_ < 2)) {
        Callable* c = um->t == VT::Code ? um->code() : nullptr;
        // a natively compiled method: its body as the interpreter would have
        // it, which the kernel compiles in place and nothing ever calls
        // (rtMethodTwin; the method's own wrappers are asked at each entry)
        if (c && c->ci().compiledMethod) c = c->cold().kernelTwin && c->cold().wrappers.empty() ? c->cold().kernelTwin() : nullptr;
        if (c && c->ci().isMultiDispatcher && c->cold().wrappers.empty()) { mc = c; return 3; }
        if (!c || !inlShape(*c, nargs)) return 0;
        mc = c;
        return 1;
    }
    if (nargs) return 0;
    const ClassAttr* at = I.plainAccessorAttr(ic, name);
    return at && at->sigil == '$' ? 2 : 0;
}
int Compiler::objMethod(ClassInfo* ic, const std::string& name, size_t nargs, Callable*& mc) {
    const int kind = objMethodOf(*const_cast<Interpreter*>(L->interp), ic, name, nargs, mc);
    for (auto* b : L->bodies) if (b == mc) return 0;   // (a method that calls itself)
    bool have = false;
    for (auto& f : L->facts) have = have || (f.ci == ic && f.nargs == nargs && f.name == name);
    if (!have) L->facts.push_back({ic, name, nargs, kind, mc});
    return kind;
}

// What decides a call of `multi` with these argument types, noted as a fact of
// the kernel. False when more than the types, `where`s and literals does.
bool Compiler::pickCand(const Value& multi, const std::vector<KT>& ats, Interpreter::MultiTests& mt) {
    if (!pickByKinds(*const_cast<Interpreter*>(L->interp), *multi.code(), ats, mt) || mt.died) return false;
    L->picks.push_back({multi.code(), multi.code()->cold().candidates.size(), ats, winners(mt)});
    inlined(multi);
    return true;
}

// The kernel type a plain value has, Void for any other value
KT plainKT(const Value& v) {
    return plainIntValue(v) ? KT::Int : plainNumValue(v) ? KT::Num : plainStrValue(v) ? KT::Str
         : plainBoolValue(v) ? KT::Bool : kHasExact && plainRatValue(v) ? KT::Exact : plainCxValue(v) ? KT::Cx : KT::Void;
}

// A class whose instances keep each `$` attribute under its bare name, with
// no built-in parent or representation behind them: the PlainFill's own test
// of the attributes (its hooks do not matter to a read).
const PlainFill* readableClass(ClassInfo* ci) {
    if (!ci || !ci->decl || ci->isRole || ci->awaitingCompose) return nullptr;
    for (ClassInfo* c = ci; c; c = c->parent.get())
        if (!c->repr.empty() || !c->nativeParent.empty()) return nullptr;
    const PlainFill* pf = plainFillPlan(*ci);
    if (!pf->ok) return nullptr;
    for (auto& sl : pf->slots) if (sl.key != sl.name) return nullptr;
    return pf;
}

// A variable of the program that holds an object the loop may read as slots:
// a plain `$name` the kernel has no symbol for, holding an instance of a
// readableClass. Its attributes get slots of the types they hold now; one
// that holds no plain value gets none, and a read of it refuses.
const LOuterObj* Compiler::outerObj(const VarExpr* v) {
    if (!L || L->sub || !L->selfs.empty() || L->threads || !L->env || !L->interp || v->declare || !plainVarRead(v) ||
        !plainScalarName(v->name) || lookup(v->name))
        return nullptr;
    for (auto& o : L->oobjs) if (o.name == v->name) return &o;
    for (auto& o : L->outer) if (o.name == v->name) return nullptr;   // (read as a value already)
    const Interpreter& I = *L->interp;
    if (I.anyRevSwitch_ || I.haveCustomHows_.load(std::memory_order_relaxed) || L->oobjs.size() >= 8) return nullptr;
    Value* raw = L->env->findRaw(v->name, nullptr);
    const Value* cell = raw ? raw->deref() : nullptr;
    if (!cell || cell->t != VT::Object || !cell->obj() || cell->obj()->hasBoxed) return nullptr;
    ObjectData* od = cell->obj();
    ClassInfo* ci = od->cls.get();
    // (a class no plan covers may still be read: `has @!a = 1, 2, 3`)
    std::vector<std::string> names;
    const PlainFill* pf = readableClass(ci);
    if (pf) for (auto& sl : pf->slots) names.push_back(sl.name);
    else if (!readableAttrNames(ci, names)) return nullptr;
    LOuterObj o{v->name, ci, ci->serial, VObj{ci, {}}};
    o.readOnly = !pf;
    if (L->isBoxed(v->name)) o.o.box = L->nobj++;   // (the object itself, taken at entry)
    o.o.owner = kOuterOwner - (int)L->oobjs.size();
    for (auto& name : names) {
        auto it = od->attrs.find(name);
        const KT t = it != od->attrs.end() ? plainKT(it->second) : KT::Void;
        const int slot = t == KT::Void ? -1 : t == KT::Str ? L->nstr++ : twoWords(t) ? exactSlot() : L->nint++;
        o.o.attrs.push_back({name, t, slot});
    }
    L->oobjs.push_back(std::move(o));
    return &L->oobjs.back();
}

// The class of an expression the kernel can hold as slots, or null: asked
// before anything is compiled, and it compiles nothing.
ClassInfo* Compiler::objClass(Expr* e) {
    if (!e || !L || L->sub) return nullptr;
    switch (e->kind) {
        case NK::SelfTerm: return L->selfs.empty() ? nullptr : L->selfs.back()->cls;
        case NK::VarExpr: {
            auto* v = static_cast<VarExpr*>(e);
            const LSym* s = v->declare ? nullptr : lookup(v->name);
            if (s) return s->obj >= 0 ? L->vobjs[s->obj].cls : nullptr;
            const LOuterObj* oo = outerObj(v);
            return oo ? oo->ci : nullptr;
        }
        case NK::MethodCall: {
            auto* m = static_cast<MethodCall*>(e);
            if (m->methodExpr || m->maybe || m->allMode || !bangInlinable(m) || m->mutate || m->hyper || m->meta ||
                !m->methodQual.empty() || !m->inv)
                return nullptr;
            if (m->inv->kind == NK::NameTerm)
                return m->method == "new" ? kernelClass(static_cast<NameTerm*>(m->inv.get())) : nullptr;
            ClassInfo* ic = objClass(m->inv.get());
            Callable* mc = nullptr;
            if (!ic || L->selfs.size() >= 8 || objMethod(ic, calledName(m), m->args.size(), mc) != 1) return nullptr;
            // the class of its body's value, with that invocant, the
            // parameters that are given such objects, and no name of the caller's
            VObj self; self.cls = ic;
            const size_t nv = L->vobjs.size();
            std::vector<LSym> params;
            std::vector<int> to;
            std::vector<char> given;
            static const std::vector<Param> none;
            const std::vector<Param>& ps = mc->ci().params ? *mc->ci().params : none;
            if (!mapArgs(ps, m->args, to, given)) return nullptr;
            for (size_t i = 0; i < m->args.size(); i++)
                if (ClassInfo* ac = objClass(argValue(m->args[i]))) {
                    L->vobjs.push_back(VObj{ac, {}});
                    params.push_back({ps[(size_t)to[i]].name, KT::Void, -1, true, (int)L->vobjs.size() - 1});
                }
            const size_t floor0 = L->floor;
            L->scopes.push_back(std::move(params)); L->floor = L->scopes.size() - 1;
            L->selfs.push_back(&self); L->bodies.push_back(mc); L->rets.push_back(nullptr);
            ClassInfo* r = nullptr;
            int seen = 0;
            if (Expr* one = inlOneExpr(*mc)) r = objClass(one);
            else if (!objClassStmts(*mc->ci().body, true, r, seen)) r = nullptr;
            L->rets.pop_back(); L->bodies.pop_back(); L->selfs.pop_back();
            L->floor = floor0; L->scopes.pop_back();
            L->vobjs.resize(nv);
            return r;
        }
        case NK::Ternary: {
            auto* tn = static_cast<Ternary*>(e);
            ClassInfo* a = objClass(tn->then.get());
            return a && objClass(tn->els.get()) == a ? a : nullptr;
        }
        default: return nullptr;
    }
}

// The class a body of statements answers, read without compiling: every
// `return` and the last statement must answer an object of one class (cls),
// or none of them an object (cls null). `my $x = OBJECT` on the way is a name
// for the statements after it. False when they disagree.
bool Compiler::objClassStmts(const std::vector<StmtPtr>& ss, bool tail, ClassInfo*& cls, int& seen) {
    auto point = [&](Expr* e) {
        if (!e || e->kind != NK::SelfTerm) inlAllSelf = false;
        ClassInfo* r = objClass(e);
        if (seen++ && r != cls) return false;
        cls = r;
        return true;
    };
    for (size_t i = 0; i < ss.size(); i++) {
        Stmt* s = ss[i].get();
        const bool last = tail && i + 1 == ss.size();
        if (s->kind == NK::ReturnStmt) { if (!point(static_cast<ReturnStmt*>(s)->value.get())) return false; }
        else if (s->kind == NK::IfStmt) {
            auto* is = static_cast<IfStmt*>(s);
            auto block = [&](Block* b) {
                L->scopes.emplace_back();
                const bool ok = objClassStmts(b->stmts, last, cls, seen);
                L->scopes.pop_back();
                return ok;
            };
            for (auto& br : is->branches) if (!block(br.second.get())) return false;
            if (is->elseBlock && !block(is->elseBlock.get())) return false;
        }
        else if (s->kind == NK::ExprStmt) {
            Expr* e = static_cast<ExprStmt*>(s)->e.get();
            auto* a = e->kind == NK::Assign ? static_cast<Assign*>(e) : nullptr;
            auto* tv = a && a->target && a->target->kind == NK::VarExpr ? static_cast<VarExpr*>(a->target.get()) : nullptr;
            if (tv && tv->declare) {
                if (ClassInfo* ac = objClass(a->value.get())) {
                    L->vobjs.push_back(VObj{ac, {}});
                    L->scopes.back().push_back({tv->name, KT::Void, -1, false, (int)L->vobjs.size() - 1});
                }
            }
            else if (last && !a && !point(e)) return false;
        }
    }
    return true;
}

// Slot groups: `to = from` attribute by attribute (false when their types
// differ), whether a group is one a name already holds, and a group of fresh
// slots of another's types.
bool Compiler::objCopy(IKernel& k, const VObj& from, const VObj& to, std::vector<KNode*>& seq) {
    if (from.cls != to.cls || from.attrs.size() != to.attrs.size()) return false;
    for (size_t i = 0; i < to.attrs.size(); i++) if (from.attrs[i].t != to.attrs[i].t) return false;
    for (size_t i = 0; i < to.attrs.size(); i++) {
        const VAttr &f = from.attrs[i], &d = to.attrs[i];
        if (f.t == KT::Void || f.slot == d.slot) continue;
        KNode* n = k.node(f.t == KT::Str ? KOp::SSet : twoWords(f.t) ? KOp::XSet : KOp::Set);
        n->slot = d.slot; n->a = slotRead(k, f.t, f.slot);
        seq.push_back(n);
    }
    return true;
}
bool Compiler::objShared(const VObj& o) {
    auto same = [&](const VObj& x) {
        for (size_t i = 0; i < o.attrs.size() && i < x.attrs.size(); i++)
            if (o.attrs[i].t != KT::Void && x.attrs[i].t == o.attrs[i].t && x.attrs[i].slot == o.attrs[i].slot) return true;
        return false;
    };
    for (auto& x : L->vobjs) if (same(x)) return true;
    for (auto& x : L->oobjs) if (same(x.o)) return true;
    for (auto* x : L->selfs) if (same(*x)) return true;
    return false;
}
void Compiler::objFresh(const VObj& like, VObj& out) {
    out = like;
    out.box = -1;
    out.owner = -1;
    out.srcs.clear();
    for (auto& a : out.attrs)
        if (a.t != KT::Void) a.slot = a.t == KT::Str ? L->nstr++ : twoWords(a.t) ? exactSlot() : L->nint++;
}
KNode* Compiler::objSeq(IKernel& k, std::vector<KNode*>& seq) {
    if (seq.size() > 255) return refuse("an object with too many attributes");
    if (seq.empty()) { KNode* n = k.node(KOp::Lit); n->lit = 0; return n; }
    if (seq.size() == 1) return seq[0];
    KNode* n = k.node(KOp::Seq);
    n->kids = k.list(seq.size()); n->nargs = (uint8_t)seq.size();
    for (size_t i = 0; i < seq.size(); i++) n->kids[i] = seq[i];
    return n;
}

// A write to attribute `attr` of `o`: allowed for an object one name holds
// (or none), that has a slot of a type for the attribute and does not leave
// the loop. Null (refused) otherwise.
const VAttr* Compiler::markWritten(const VObj& o, const std::string& attr) {
    const VAttr* at = nullptr;
    size_t ai = 0;
    for (size_t i = 0; i < o.attrs.size(); i++) if (o.attrs[i].name == attr) { at = &o.attrs[i]; ai = i; }
    if (!at || at->t == KT::Void) { refuse("a write to attribute " + attr + ", never given a value"); return nullptr; }
    if (o.box >= 0) { refuse("a write to an object that leaves the loop"); return nullptr; }
    if (o.owner == kMixedOwner) { refuse("a write to an object that may be one of two"); return nullptr; }
    if (o.owner != -1) {
        if (ownerIn(L->oaliased, o.owner)) { refuse("an object written through one name and held by another"); return nullptr; }
        if (!ownerIn(L->owritten, o.owner)) L->owritten.push_back(o.owner);
    }
    if (o.owner <= kOuterOwner) {   // an object of the program: its own attribute, when the loop ends
        LOuterObj& oo = L->oobjs[kOuterOwner - o.owner];
        if (oo.readOnly) { refuse("a write to an object of a class no plan covers"); return nullptr; }
        if (oo.dirty >= 0) { refuse("a write to an object of the program the loop also replaces"); return nullptr; }
        if (at->t != KT::Int && at->t != KT::Num && at->t != KT::Bool) {
            refuse("a write to a Str, Rat or Complex attribute of an object of the program");
            return nullptr;
        }
        oo.wr.resize(oo.o.attrs.size());
        oo.wr[ai] = 1;
    }
    L->objWrites = true;
    if (L->subsObjCall) { refuse("a subscript that calls a method, in a loop that writes attributes"); return nullptr; }
    return at;
}

// `ATTR OP= VALUE` on an object held as slots (`$!x = …` in a body compiled
// in place, `$p.x = …` through an `is rw` accessor): a store to the slot,
// when the value is of the slot's type. `pre` are the statements that fill
// the object's slots, if any.
KNode* Compiler::attrStore(IKernel& k, const Callable* c, const VObj& obj, KNode* pre, const std::string& attr, Assign* a, KT& t) {
    const VAttr* at = markWritten(obj, attr);
    if (!at) return nullptr;
    const KT tt = at->t;
    const int slot = at->slot;
    KT vt;
    KNode* v = expr(k, c, a->value.get(), false, vt);
    if (!v) return nullptr;
    const std::string& op = a->op;
    if (vt == KT::Bool && op != "=" && tt != KT::Bool && tt != KT::Str) vt = KT::Int;
    KOp kop;
    if (op == "=") {
        if (vt != tt && !(tt == KT::Exact && vt == KT::Int)) return refuse("a write that would change an attribute's type");
        if (tt == KT::Exact) v = asExact(k, v, vt);
        kop = tt == KT::Str ? KOp::SSet : twoWords(tt) ? KOp::XSet : KOp::Set;
    }
    else if ((op == "+=" || op == "-=" || op == "*=") && tt == KT::Int && vt == KT::Int) {
        kop = op[0] == '+' ? KOp::AddTo : op[0] == '-' ? KOp::SubTo : KOp::MulTo;
        noteOp(a->written().substr(0, a->written().size() - 1));
    }
    else if ((op == "+=" || op == "-=" || op == "*=" || op == "/=") && tt == KT::Num && (vt == KT::Num || vt == KT::Int)) {
        kop = op[0] == '+' ? KOp::NAddTo : op[0] == '-' ? KOp::NSubTo : op[0] == '*' ? KOp::NMulTo : KOp::NDivTo;
        v = asNum(k, v, vt);
        noteOp(a->written().substr(0, a->written().size() - 1));
    }
    else return refuse("assignment operator " + op + " on an attribute of this type");
    KNode* n = k.node(kop); n->slot = slot; n->a = v;
    t = tt == KT::Str ? KT::Void : tt;
    if (!pre || pre->op == KOp::Lit) return n;
    if (tt == KT::Str || tt == KT::Exact) return refuse("a Str or Rat attribute written through an expression");
    std::vector<KNode*> seq{pre, n};
    return objSeq(k, seq);
}

// Whether an expression calls a method of an object held as slots
bool Compiler::objCallIn(const Expr* e) {
    if (!e) return false;
    switch (e->kind) {
        case NK::Unary: return objCallIn(static_cast<const Unary*>(e)->operand.get());
        case NK::Binary: return objCallIn(static_cast<const Binary*>(e)->lhs.get()) || objCallIn(static_cast<const Binary*>(e)->rhs.get());
        case NK::ChainExpr:
            for (auto& o : static_cast<const ChainExpr*>(e)->operands) if (objCallIn(o.get())) return true;
            return false;
        case NK::Ternary: {
            auto* t = static_cast<const Ternary*>(e);
            return objCallIn(t->cond.get()) || objCallIn(t->then.get()) || objCallIn(t->els.get());
        }
        case NK::Index: return objCallIn(static_cast<const Index*>(e)->index.get());
        case NK::MethodCall: {
            auto* m = static_cast<const MethodCall*>(e);
            if (m->inv && objClass(m->inv.get())) return true;
            for (auto& a : m->args) if (objCallIn(a.get())) return true;
            return objCallIn(m->inv.get());
        }
        case NK::Call:
            for (auto& a : static_cast<const Call*>(e)->args) if (objCallIn(a.get())) return true;
            return false;
        case NK::NqpOp:
            for (auto& a : static_cast<const NqpOp*>(e)->args) if (objCallIn(a.get())) return true;
            return false;
        default: return false;
    }
}

// The object itself for an expression's slot group `o`, in an object slot
// (`dst`, or one of its own): the one its name holds, or — for a fresh one —
// made here from the slots. -1 (refused) for anything else; a name with no
// object slot yet gets one in a second compile.
int Compiler::objBox(IKernel& k, Expr* e, const VObj& o, int dst, std::vector<KNode*>& seq) {
    if (o.box >= 0) {
        if (dst < 0 || dst == o.box) return o.box;
        KNode* n = k.node(KOp::OCopy); n->slot = dst; n->lit = o.box;
        seq.push_back(n);
        return dst;
    }
    if (!o.fresh) {
        if (e->kind == NK::VarExpr && L->selfs.empty()) needBox(static_cast<VarExpr*>(e)->name);
        else refuse("an object that leaves the loop and may be one a name holds");
        return -1;
    }
    Interpreter& I = *const_cast<Interpreter*>(L->interp);
    auto cit = I.classes_.find(o.cls->name);
    if (g_attrLayoutCheck || cit == I.classes_.end() || cit->second.get() != o.cls || L->nobj >= 64) {
        refuse("an object that leaves the loop, of a class not found by its name");
        return -1;
    }
    for (auto& a : o.attrs)
        if (a.t == KT::Str) { refuse("an object with a Str that leaves the loop"); return -1; }
    L->makes.emplace_back(new MakePlan{cit->second, *plainFillPlan(*o.cls), o.attrs});
    if (dst < 0) dst = L->nobj++;
    KNode* n = k.node(KOp::OMake); n->slot = dst; n->mk = L->makes.back().get();
    seq.push_back(n);
    return dst;
}

// A value a body of statements answers (a `return`, or its last statement):
// into the body's slot, or its object's slots.
KNode* Compiler::inlRet(IKernel& k, Expr* e, bool ret) {
    InlRet& r = *L->rets.back();
    std::vector<KNode*> seq;
    if (r.cls) {
        if (objClass(e) != r.cls) return refuse("a method compiled in place that answers an object here and not there");
        VObj o;
        KNode* n = objExpr(k, nullptr, e, o);
        if (!n) return nullptr;
        if (r.direct) { r.obj = o; r.have = true; }
        else {
            if (n->op != KOp::Lit) seq.push_back(n);
            if (!r.have) { objFresh(o, r.obj); r.have = true; }
            r.obj.fresh = r.obj.fresh && o.fresh;
            mergeOwner(r.obj, o);
        }
        if (!objCopy(k, o, r.obj, seq)) return refuse("a method compiled in place that answers objects of two shapes");
    }
    else {
        KT t;
        KNode* v = expr(k, nullptr, e, false, t);
        if (!v) return nullptr;
        if (t != KT::Int && t != KT::Num && t != KT::Bool && t != KT::Str)
            return refuse("a method of statements whose value is not an Int, a Num, a Str or a Bool");
        // (a Str end into a string slot, read back by SInl)
        if (!r.have) { r.t = t; r.slot = t == KT::Str ? L->nstr++ : L->nint++; r.have = true; }
        else if (r.t != t) return refuse("a method compiled in place that answers values of two types");
        KNode* n = k.node(t == KT::Str ? KOp::SSet : KOp::Set); n->slot = r.slot; n->a = v;
        seq.push_back(n);
    }
    if (ret) {
        KNode* z = k.node(KOp::Lit); z->lit = 0;
        KNode* n = k.node(KOp::Ret); n->a = z;
        seq.push_back(n);
    }
    return objSeq(k, seq);
}

// A body of statements compiled in place: ltail's shape, each end storing
// the value (inlRet) instead of answering it.
KNode* Compiler::inlTail(IKernel& k, const std::vector<StmtPtr>& ss) {
    if (ss.empty() || ss.size() > 255) return refuse("a body of this size");
    std::vector<KNode*> seq;
    for (size_t i = 0; i + 1 < ss.size(); i++) {
        KNode* n = lstmt(k, ss[i].get());
        if (!n) return nullptr;
        seq.push_back(n);
    }
    Stmt* last = ss.back().get();
    KNode* ln = nullptr;
    auto valued = [](Expr* e) {
        if (e->kind != NK::Assign) return true;
        auto* tg = static_cast<Assign*>(e)->target.get();
        return tg && !(tg->kind == NK::VarExpr && static_cast<VarExpr*>(tg)->attrBare.empty());
    };
    if (last->kind == NK::ExprStmt && valued(static_cast<ExprStmt*>(last)->e.get()))
        ln = inlRet(k, static_cast<ExprStmt*>(last)->e.get(), false);
    else if (last->kind == NK::ReturnStmt) ln = lstmt(k, last);
    else if (last->kind == NK::IfStmt) ln = lif(k, static_cast<IfStmt*>(last), true);
    else return refuse("a method whose last statement gives no value");
    if (!ln) return nullptr;
    seq.push_back(ln);
    return objSeq(k, seq);
}

// `CLASS.new(name => EXPR, …)`: each EXPR into a slot of its own.
KNode* Compiler::objNew(IKernel& k, const Callable* c, MethodCall* m, VObj& out) {
    auto* nt = static_cast<NameTerm*>(m->inv.get());
    ClassInfo* ci = kernelClass(nt);
    if (!ci) return refuse("the class " + nt->name + " (not one made by the plain default .new)");
    const PlainFill* pf = plainFillPlan(*ci);
    if (changedLater(m->args)) return refuse("an argument a later one changes");
    out.cls = ci;
    out.fresh = true;
    out.attrs.clear();
    for (auto& sl : pf->slots) out.attrs.push_back({sl.name, KT::Void, -1});
    std::vector<KNode*> seq;
    for (auto& a : m->args) {
        if (!syntacticNamedPair(a.get())) return refuse(".new with an argument that is not a named one");
        auto* pe = static_cast<PairExpr*>(a.get());
        size_t i = 0;
        while (i < pf->slots.size() && pf->slots[i].name != pe->key) i++;
        if (pe->keyExpr || !pe->value || i == pf->slots.size() || !pf->slots[i].takesArg || out.attrs[i].slot >= 0)
            return refuse(".new with a named argument no attribute takes, or one given twice");
        KT vt;
        KNode* v = expr(k, c, pe->value.get(), false, vt);
        if (!v) return nullptr;
        if (vt == KT::Void) return refuse(".new with an argument that has no value");
        // (a typed attribute: the argument is of that very type, so the check `.new` makes passes)
        if (const char kd = pf->slots[i].kind; kd && vt != (kd == 'I' ? KT::Int : kd == 'N' ? KT::Num : kd == 'S' ? KT::Str : KT::Bool))
            return refuse(".new with an argument a typed attribute would check");
        out.attrs[i].t = vt;
        seq.push_back(keep(k, v, vt, out.attrs[i].slot));
    }
    for (size_t i = 0; i < pf->slots.size(); i++) {   // a literal default (PlainFill's literalDefault)
        const Value& d = pf->slots[i].dflt;
        if (out.attrs[i].slot >= 0 || !(plainIntValue(d) || plainNumValue(d))) continue;
        KNode* l = k.node(KOp::Lit);
        l->lit = d.t == VT::Int ? (int64_t)d.i : dbits(d.n);
        out.attrs[i].t = d.t == VT::Int ? KT::Int : KT::Num;
        seq.push_back(keep(k, l, out.attrs[i].t, out.attrs[i].slot));
    }
    if (seq.size() > 255) return refuse(".new with too many arguments");
    if (seq.empty()) { KNode* n = k.node(KOp::Lit); n->lit = 0; return n; }
    KNode* n = k.node(KOp::Seq);
    n->kids = k.list(seq.size()); n->nargs = (uint8_t)seq.size();
    for (size_t i = 0; i < seq.size(); i++) n->kids[i] = seq[i];
    return n;
}

// An expression objClass answered for: the statements that fill its slots
// (the value of the node itself is nothing), and which slots those are.
KNode* Compiler::objExpr(IKernel& k, const Callable* c, Expr* e, VObj& out) {
    if (e->kind == NK::MethodCall) {
        auto* m = static_cast<MethodCall*>(e);
        if (m->inv->kind == NK::NameTerm) return objNew(k, c, m, out);
        VObj self;
        KNode* sn = objExpr(k, c, m->inv.get(), self);
        KT t;
        return sn ? objCall(k, c, self, sn, calledName(m), &m->args, &out, t) : nullptr;
    }
    if (e->kind == NK::Ternary) {   // one class either way (objClass): each side's slots into one group
        auto* tn = static_cast<Ternary*>(e);
        KT ct;
        KNode* cn = cexpr(k, c, tn->cond.get(), ct);
        if (!cn) return nullptr;
        if (ct == KT::Str || ct == KT::Void) return refuse("a Str as a condition");
        VObj a, b;
        std::vector<KNode*> sa, sb;
        KNode* an = objExpr(k, c, tn->then.get(), a);
        KNode* bn = an ? objExpr(k, c, tn->els.get(), b) : nullptr;
        if (!bn) return nullptr;
        if (an->op != KOp::Lit) sa.push_back(an);
        if (bn->op != KOp::Lit) sb.push_back(bn);
        objFresh(a, out);
        out.fresh = a.fresh && b.fresh;
        mergeOwner(out, a); mergeOwner(out, b);
        if (!objCopy(k, a, out, sa) || !objCopy(k, b, out, sb)) return refuse("?? !! of objects of two shapes");
        KNode* n = k.node(KOp::If); n->a = cn;
        if (!(n->b = objSeq(k, sa)) || !(n->c = objSeq(k, sb))) return nullptr;
        return n;
    }
    if (e->kind == NK::SelfTerm && !L->selfs.empty()) out = *L->selfs.back();
    else if (const LSym* s = e->kind == NK::VarExpr ? lookup(static_cast<VarExpr*>(e)->name) : nullptr; s && s->obj >= 0)
        out = L->vobjs[s->obj];
    else if (const LOuterObj* oo = e->kind == NK::VarExpr ? outerObj(static_cast<VarExpr*>(e)) : nullptr) out = oo->o;
    else return refuse("an object expression of this kind");
    out.fresh = false;   // (a name's)
    KNode* n = k.node(KOp::Lit); n->lit = 0;   // (nothing to run: the slots are filled already)
    return n;
}

// The body of `mc` in place, over its parameters' slots: the node that answers
// its value, or with `objOut` the object it answers. A parameter not `given`
// an argument takes its default, worked out in `seq`, after the arguments.
KNode* Compiler::inlBody(IKernel& k, Callable* mc, const VObj& self, std::vector<LSym> params, const std::vector<char>& given,
                         VObj* objOut, KT& t, bool sink, std::vector<KNode*>& seq0) {
    KNode* val = nullptr;
    // (bodies in bodies in bodies multiply)
    if (k.nodes.size() > 20000) return refuse("a body too large to compile in place");
    struct Reads {
        LoopCx& x; std::vector<int> now, before;
        ~Reads() { x.readNow = std::move(now); x.readBefore = std::move(before); }
    } reads{*L, L->readNow, L->readBefore};
    if (!(sink && (L->sunk.empty() || L->sunk.back()))) L->readBefore.insert(L->readBefore.end(), L->readNow.begin(), L->readNow.end());
    L->readNow.clear();
    homed(mc);
    // the body sees its parameters and its invocant, and no name of the caller's
    const size_t floor0 = L->floor;
    L->scopes.emplace_back(); L->floor = L->scopes.size() - 1;
    L->selfs.push_back(&self); L->bodies.push_back(mc);
    L->sunk.push_back(sink && (L->sunk.empty() || L->sunk.back()));
    bool dfl = true;
    for (size_t i = 0; dfl && i < params.size(); i++) {
        if (!given[i]) {   // (it sees the parameters before it)
            const Param& p = (*mc->ci().params)[i];
            KT dt;
            KNode* dn = expr(k, nullptr, p.defaultVal.get(), false, dt);
            if (!dn) dfl = false;
            else if (dt == KT::Void || !paramTakes(p.type, dt)) { refuse("a default parameter " + p.name + " would check"); dfl = false; }
            else {
                int slot;
                seq0.push_back(keep(k, dn, dt, slot));
                params[i] = {p.name, dt, slot, true};
            }
        }
        if (dfl) L->scopes.back().push_back(std::move(params[i]));
    }
    if (!dfl) L->rets.push_back(nullptr);
    else if (nilSub(*mc) || (sink && !objOut && !anyReturn(*mc->ci().body))) {   // statements alone, and no value
        const bool sm = L->inModifier;
        const int sl = L->loops, sg = L->givens;
        L->inModifier = false; L->loops = L->givens = 0;
        L->rets.push_back(nullptr);
        std::vector<KNode*> seq;
        bool ok = true;
        for (size_t i = 0; ok && i + nilTail(*mc) < mc->ci().body->size(); i++) {
            KNode* n = lstmt(k, (*mc->ci().body)[i].get());
            if ((ok = n != nullptr)) seq.push_back(n);
        }
        L->inModifier = sm; L->loops = sl; L->givens = sg;
        if (ok) val = objSeq(k, seq);
        t = KT::Void;
    }
    else if (Expr* body = inlOneExpr(*mc)) {
        L->rets.push_back(nullptr);
        val = objOut ? objExpr(k, nullptr, body, *objOut) : expr(k, nullptr, body, false, t);
    }
    else {
        // statements: run to their end or to a `return` (Inl takes the
        // mark off), the value then read from where they left it
        InlRet r;
        int seen = 0;
        const bool sm = L->inModifier;
        const int sl = L->loops, sg = L->givens;
        L->inModifier = false; L->loops = L->givens = 0;
        L->rets.push_back(&r);
        const size_t nv = L->vobjs.size(), ns = L->scopes.size();
        const size_t np = L->scopes.back().size();
        inlAllSelf = true;
        const bool known = objClassStmts(*mc->ci().body, true, r.cls, seen);
        r.direct = known && r.cls && inlAllSelf;
        L->vobjs.resize(nv); L->scopes.resize(ns);
        L->scopes.back().resize(np);
        KNode* bn = known && (r.cls != nullptr) == (objOut != nullptr) ? inlTail(k, *mc->ci().body) : nullptr;
        L->inModifier = sm; L->loops = sl; L->givens = sg;
        if (bn && r.have) {
            val = k.node(!objOut && r.t == KT::Str ? KOp::SInl : KOp::Inl); val->a = bn; val->slot = objOut ? -1 : r.slot;
            if (objOut) *objOut = r.obj;
            else t = r.t;
        }
        else refuse("a method compiled in place whose ends disagree");
    }
    L->rets.pop_back(); L->bodies.pop_back(); L->selfs.pop_back(); L->sunk.pop_back();
    L->floor = floor0; L->scopes.pop_back();
    if (L->lateWrite) return refuse("a call that stores into a container its statement has read");
    return val;
}

// One argument of a call compiled in place: its value into a slot of its own
// (`seq`), a variable's own slot, the slots of an object the loop holds, or
// the container an `@a` or `%h` names.
bool Compiler::bindArg(IKernel& k, const Callable* c, const Param* p, Expr* ae, bool sink, bool anyRw,
                       std::vector<KNode*>& seq, LSym& out) {
    auto no = [&](const std::string& why) { refuse(why); return false; };
    const std::string pname = p ? p->name : std::string();
    if (ae->kind == NK::VarExpr && !static_cast<VarExpr*>(ae)->name.empty() &&
        (static_cast<VarExpr*>(ae)->name[0] == '@' || static_cast<VarExpr*>(ae)->name[0] == '%')) {
        auto* v = static_cast<VarExpr*>(ae);
        if (!p || p->sigil != v->name[0] || !plainVarRead(v) || !v->attrBare.empty() || !plainContName(v->name, v->name[0]))
            return no("container " + v->name + " as an argument of this kind");
        const LSym* s = lookup(v->name);
        if (s && s->src.empty()) return no("container " + v->name + " as an argument of this kind");
        out = {pname, KT::Void, -1, true, -1, s ? s->src : v->name, s ? s->srcScope : bodyEnv()};
        return true;
    }
    if (p && p->sigil != '$') return no("an argument of this kind to parameter " + pname);
    if (ClassInfo* ac = objClass(ae)) {   // an object the loop holds as slots: the parameter names them
        if (!p || p->isRw || !(p->type.empty() || p->type == "Any" || p->type == "Mu" || p->type == ac->name))
            return no("an argument parameter " + pname + " would check");
        VObj av;
        KNode* an = objExpr(k, c, ae, av);
        if (!an) return false;
        if (an->op != KOp::Lit) seq.push_back(an);
        L->vobjs.push_back(std::move(av));
        out = {pname, KT::Void, -1, true, (int)L->vobjs.size() - 1};
        return true;
    }
    KT at;
    KNode* an = expr(k, c, ae, false, at);
    if (!an) return false;
    if (at == KT::Void) return no("an argument with no value");
    if (p && !paramTakes(p->type, at)) return no("an argument parameter " + pname + " would check");
    const bool var = ae->kind == NK::VarExpr && static_cast<VarExpr*>(ae)->attrBare.empty() &&
                     (an->op == KOp::Param || an->op == KOp::SVar || an->op == KOp::XVar);
    int slot;
    if (p && p->isRw) {
        // the variable itself. Only for a call nobody takes the value of:
        // an expression around it would see the change in an order of its own
        auto* v = static_cast<VarExpr*>(ae);
        const bool nat = var && (v->nativeIntRead || v->nativeNumRead || v->nativeStrRead);
        const bool natp = nativeIntTypeName(p->type) || p->type == "num";
        if (!sink || !var || nat != natp || (at != KT::Int && at != KT::Num)) return no("an `is rw` argument of this kind");
        if (const LSym* s = lookup(v->name)) { if (s->ro) return no("a loop variable given to an `is rw` parameter"); }
        else if (!markOuterWritten(v->name)) return false;
        slot = an->slot;
    }
    // a variable is read where it is, unless an `is rw` parameter may be it too
    else if (var && (!anyRw || at == KT::Str)) slot = an->slot;
    else seq.push_back(keep(k, an, at, slot));
    out = {pname, at, slot, !(p && p->isRw)};
    return true;
}

// What a parameter's literal or `where` says of its argument, read from the
// argument's slot: a condition. The names it reads are the candidate's own
// (the scope multiBodies or compileMulti has set up).
KNode* Compiler::paramTest(IKernel& k, const Param& p, const LSym& arg) {
    KNode* av = slotRead(k, arg.t, arg.slot);
    if (p.litVal) {   // (literalParamAccepts)
        if (p.whereExpr) return refuse("a literal parameter with a `where`");
        KNode* n = nullptr;
        if (p.litVal->kind == NK::IntLit && arg.t == KT::Int && static_cast<IntLit*>(p.litVal.get())->big.empty()) {
            n = k.node(KOp::Eq); n->b = k.node(KOp::Lit); n->b->lit = static_cast<IntLit*>(p.litVal.get())->v;
        }
        else if (p.litVal->kind == NK::StrLit && arg.t == KT::Str && !static_cast<StrLit*>(p.litVal.get())->wordQuote) {
            n = k.node(KOp::SEq); n->b = k.slit(static_cast<StrLit*>(p.litVal.get())->v);
        }
        else return refuse("a literal parameter of this kind");
        n->a = av;
        return n;
    }
    Expr* e = p.whereExpr.get();
    int stars = 0;
    KT t = KT::Void;
    KNode* n = nullptr;
    if (e->kind == NK::BlockExpr) {   // `where { $_ > 0 }`: its one expression, `$_` being the argument
        auto* b = static_cast<BlockExpr*>(e);
        if (b->isSub || b->isMethodTerm || b->isSubmethodTerm || !b->termName.empty() || !b->retType.empty() || b->retRw ||
            !b->userTraits.empty() || !b->phaser.empty() || !b->params.empty() || b->isPointy || b->body.size() != 1 ||
            b->body[0]->kind != NK::ExprStmt)
            return refuse("a `where` block of this shape");
        e = static_cast<ExprStmt*>(b->body[0].get())->e.get();
        if (!whereSafe(e, true, stars) || stars) return refuse("a `where` of this kind");
        L->scopes.back().push_back({"$_", arg.t, arg.slot, true});
        n = cexpr(k, nullptr, e, t);
        L->scopes.back().pop_back();
    }
    else {
        if (!whereSafe(e, false, stars) || stars > 1) return refuse("a `where` of this kind");
        const int w = L->whatever;
        const KT wt = L->whateverT;
        L->whatever = stars ? arg.slot : -1; L->whateverT = arg.t;
        n = cexpr(k, nullptr, e, t);
        L->whatever = w; L->whateverT = wt;
        // (with no `*` it is matched against, and only a Bool answers for itself)
        if (n && !stars && t != KT::Bool) return refuse("a `where` that is matched against");
    }
    if (n && (t == KT::Str || t == KT::Void)) return refuse("a `where` that is a Str");
    return n;
}

// `leaf(bits)` under the outcomes of `tests`, asked in order and only while the
// answer still depends on them. A leaf is asked for once for each pattern of
// all of them; two equal ones need no test.
template <class Leaf>
KNode* Compiler::testTree(IKernel& k, const std::vector<KNode*>& tests, size_t nwin, KT t, Leaf&& leaf, size_t i, uint32_t bits) {
    KNode* const one = leaf(bits);
    bool same = true;
    for (uint32_t rest = 0; same && (bits | rest << i) < nwin; rest++) same = leaf(bits | rest << i) == one;
    if (same) return one;
    KNode* yes = testTree(k, tests, nwin, t, leaf, i + 1, bits | 1u << i);
    KNode* no = testTree(k, tests, nwin, t, leaf, i + 1, bits);
    if (yes == no) return yes;
    KNode* n = k.node(t == KT::Str ? KOp::SCond : t == KT::Void ? KOp::If : KOp::Cond);
    n->a = tests[i]; n->b = yes; n->c = no;
    return n;
}

// A multi's call in place: the body of each candidate that can win, under the
// tests that say which does. `args`: a slot for each argument, unnamed.
KNode* Compiler::multiBodies(IKernel& k, const Interpreter::MultiTests& mt, const VObj& self, const std::vector<LSym>& args,
                             bool isSub, KT& t, bool sink) {
    for (auto* w : mt.win) for (auto* b : L->bodies) if (w && b == w->code()) return refuse("a multi that calls itself");
    // each positional parameter of a candidate with the argument it takes
    auto named = [&](const Callable& cc, std::vector<LSym>& ps, std::vector<char>& given) {
        ps.clear(); given.clear();
        size_t at = 0;
        for (auto& p : *cc.ci().params) {
            if (p.named || at >= args.size()) { ps.push_back({}); given.push_back(0); if (!p.defaultVal) return false; continue; }
            if (p.sigil != '$' || p.isRw || (!p.litVal && !candTakes(p.type, args[at].t))) return false;
            ps.push_back(args[at++]);
            ps.back().name = p.name;
            given.push_back(1);
        }
        return at == args.size();
    };
    std::vector<LSym> ps;
    std::vector<char> given;
    std::vector<KNode*> tests;
    for (auto& tt : mt.tests) {
        Callable* cc = tt.cand->code();
        if (!named(*cc, ps, given)) return refuse("a multi's candidate with an argument a parameter would check");
        const size_t floor0 = L->floor;
        L->scopes.emplace_back(); L->floor = L->scopes.size() - 1;
        for (size_t i = 0; i < ps.size() && i <= tt.arg; i++) if (given[i]) L->scopes.back().push_back(ps[i]);
        L->selfs.push_back(&self); L->bodies.push_back(cc); L->sunk.push_back(0); L->rets.push_back(nullptr);
        homed(cc);
        KNode* n = paramTest(k, *tt.p, args[tt.arg]);
        L->rets.pop_back(); L->sunk.pop_back(); L->bodies.pop_back(); L->selfs.pop_back();
        L->floor = floor0; L->scopes.pop_back();
        if (!n) return nullptr;
        inlined(*tt.cand);
        tests.push_back(n);
    }
    std::vector<std::pair<const Value*, KNode*>> bodies;
    bool have = false;
    t = KT::Void;
    for (auto* w : mt.win) {
        bool seen = false;
        for (auto& b : bodies) seen = seen || b.first == w;
        if (seen) continue;
        if (!w) { bodies.push_back({w, nullptr}); continue; }
        Callable* cc = w->code();
        if (!inlShape(*cc, args.size(), isSub, true)) return refuse("a multi's candidate that is no body to compile in place: " + cc->ci().name);
        if (!named(*cc, ps, given)) return refuse("a multi's candidate with an argument a parameter would check");
        std::vector<KNode*> seq;
        KT bt = KT::Void;
        KNode* n = inlBody(k, cc, self, ps, given, nullptr, bt, sink, seq);
        n = seqVal(k, seq, n, bt);
        if (!n) return nullptr;
        if (have && bt != t) return refuse("a multi whose candidates answer values of two types");
        have = true;
        t = bt;
        inlined(*w);
        bodies.push_back({w, n});
    }
    for (auto& b : bodies) if (!b.first) b.second = k.node(t == KT::Str ? KOp::SBail : KOp::Bail);
    return testTree(k, tests, mt.win.size(), t, [&](uint32_t bits) {
        for (auto& b : bodies) if (b.first == mt.win[bits]) return b.second;
        return (KNode*)nullptr;
    });
}

// `.NAME(ARGS)` on an object held as slots, `selfNode` having filled them:
// an accessor is the slot, a method its body in place — its value, or, with
// `objOut`, the object it answers.
KNode* Compiler::objCall(IKernel& k, const Callable* c, const VObj& self, KNode* selfNode, const std::string& name,
                         const std::vector<ExprPtr>* args, VObj* objOut, KT& t, bool sink) {
    const size_t na = args ? args->size() : 0;
    if (args && changedLater(*args)) return refuse("an argument a later one changes");
    Callable* mc = nullptr;
    const int kind = L->selfs.size() >= 8 || !self.cls ? 0 : objMethod(self.cls, name, na, mc);
    if (!kind) return refuse("method ." + name + " of an object the loop makes (not an accessor, nor a body to compile in place)");
    std::vector<KNode*> seq;
    if (selfNode && !(selfNode->op == KOp::Lit)) seq.push_back(selfNode);
    KNode* val = nullptr;
    if (kind == 2) {
        const VAttr* at = nullptr;
        for (auto& a : self.attrs) if (a.name == name) at = &a;
        if (objOut || !at || at->t == KT::Void) return refuse("attribute " + name + " of an object the loop makes, never given a value");
        val = slotRead(k, at->t, at->slot);
        t = at->t;
    }
    else {
        std::vector<LSym> params;
        std::vector<char> given;
        if (kind == 3) {   // a multi: the arguments first, whose types say which candidate it is
            std::vector<KT> ats;
            for (size_t i = 0; i < na; i++) {
                Expr* ae = (*args)[i].get();
                if (!ae || ae->kind == NK::Pair || objClass(ae)) return refuse("an argument of this kind to a multi method");
                params.emplace_back();
                if (!bindArg(k, c, nullptr, ae, false, false, seq, params.back())) return nullptr;
                ats.push_back(params.back().t);
            }
            const Value* um = self.cls->findMethodForCall(name);
            Interpreter::MultiTests mt;
            if (objOut || !um || !pickCand(*um, ats, mt)) return refuse("a multi method whose candidate the types do not decide: " + name);
            val = multiBodies(k, mt, self, params, false, t, sink);
            if (!val) return nullptr;
        }
        else {
            static const std::vector<Param> none;
            static const std::vector<ExprPtr> noArgs;
            const std::vector<Param>& ps = mc->ci().params ? *mc->ci().params : none;
            const std::vector<ExprPtr>& as = args ? *args : noArgs;
            std::vector<int> to;
            if (!mapArgs(ps, as, to, given)) return refuse("a call of method ." + name + " with arguments its signature does not simply take");
            params.resize(ps.size());
            for (size_t i = 0; i < na; i++)
                if (!bindArg(k, c, &ps[(size_t)to[i]], argValue(as[i]), false, false, seq, params[(size_t)to[i]])) return nullptr;
            val = inlBody(k, mc, self, std::move(params), given, objOut, t, sink, seq);
            if (!val) return nullptr;
            if (Value* um = self.cls->findMethodForCall(name)) inlined(*um);
        }
        if (!objOut && t == KT::Void && !sink) return refuse("a method compiled in place that answers no value");
    }
    if (objOut) t = KT::Void;
    return seqVal(k, seq, val, t);
}

// `$!x` / `$.x` in a method body compiled in place: the invocant's slot, or
// (`$.x` is `self.x`) whatever a method of that name answers.
KNode* Compiler::attrVar(IKernel& k, const Callable* c, VarExpr* v, KT& t) {
    const VObj& self = *L->selfs.back();
    if (!self.cls) return refuse("an attribute in a sub");
    if (v->name[1] == '.') return objCall(k, c, self, nullptr, v->attrBare, nullptr, nullptr, t);
    for (auto& a : self.attrs)
        if (a.name == v->attrBare && a.t != KT::Void) { t = a.t; return slotRead(k, a.t, a.slot); }
    return refuse("attribute " + v->name + " of an object the loop makes, never given a value");
}

// The program's `@a` / `%h` as an index into L->conts, found from the loop's
// scope: a plain container (plainContainer) whose first element says what
// the loop will find in it, a plain Int or a plain Str. -1 when it cannot be
// used, with `why` saying so.
// What makes two names one container: `my @b := @a` is a second cell over the
// same elements.
const void* contBody(const Value& v) {
    return v.t == VT::Hash ? (const void*)v.hash() : v.pk_ == PK::Packed ? (const void*)v.packed() : (const void*)v.arr();
}
// The name may be a parameter's, which was given the container of another name
// (LSym::src), or a body's own, found from its routine's scope. `grid`: read as
// a grid (gridCont), which a container also read as a list is not.
int Compiler::cont(std::string name, bool hash, std::string& why, bool grid) {
    Env* scope = bodyEnv();
    if (const LSym* s = lookup(name)) {
        if (s->src.empty()) { why = "container " + name; return -1; }
        scope = s->srcScope;
        name = s->src;
    }
    auto known = [&](size_t i) {
        if (L->conts[i].grid == grid) return (int)i;
        why = "container " + name + " read both as a grid and as a list";
        return -1;
    };
    for (size_t i = 0; i < L->conts.size(); i++)
        if (L->conts[i].oobj < 0 && L->conts[i].scope == scope && L->conts[i].name == name) return known(i);
    for (auto& a : L->aliases) if (a.cont && a.scope == scope && a.name == name) return known(a.at);
    if (!plainContName(name, hash ? '%' : '@')) { why = "container " + name; return -1; }
    // (another thread may hold the same Array: see tryLoopKernel)
    if (L->threads) { why = "container " + name + " while other threads are live"; return -1; }
    Value* raw = (scope ? scope : L->env)->findRaw(name);
    if (!raw) { why = "container " + name + " is not in scope"; return -1; }
    Value* const cell = raw->deref();
    // one container under the loop's name for it and a body's is one here too
    for (size_t i = 0; i < L->conts.size(); i++) {
        if (L->conts[i].oobj >= 0 || (!scope && !L->conts[i].scope)) continue;
        const Value* r2 = (L->conts[i].scope ? L->conts[i].scope : L->env)->findRaw(L->conts[i].name);
        if (!r2 || r2->deref()->t != cell->t || contBody(*r2->deref()) != contBody(*cell)) continue;
        L->aliases.push_back({scope, name, i, true});
        return known(i);
    }
    const int ci = grid ? gridOf(name, *cell, why) : contOf(name, *cell, hash, why);
    if (ci >= 0) L->conts[ci].scope = scope;
    return ci;
}
// `@!a` / `%!h` in a method body compiled in place: that of an object of the
// program (one the loop makes has no container to be read in place).
int Compiler::attrCont(const VarExpr* v, bool hash, std::string& why) {
    const VObj* self = L->selfs.empty() ? nullptr : L->selfs.back();
    if (!self || !self->cls || v->attrBare.empty() || v->name.size() < 3 || v->name[1] != '!' || self->owner > kOuterOwner) {
        why = "a container in a method compiled in place";
        return -1;
    }
    return objCont(L->oobjs[kOuterOwner - self->owner].name, v->attrBare, hash, why);
}
// …and the `@!attr` of `name`, an object of the program: the same container,
// only read, found again at each entry through the object
int Compiler::objCont(const std::string& name, const std::string& attr, bool hash, std::string& why) {
    int oi = -1;
    for (size_t i = 0; i < L->oobjs.size(); i++) if (L->oobjs[i].name == name) oi = (int)i;
    const std::string label = std::string(hash ? "%!" : "@!") + attr + " of " + name;
    for (size_t i = 0; i < L->conts.size(); i++) if (L->conts[i].name == label) return (int)i;
    const Value* raw = oi >= 0 ? L->env->findRaw(name) : nullptr;
    ObjectData* od = raw && raw->deref()->t == VT::Object ? raw->deref()->obj() : nullptr;
    if (!od) { why = "container " + label; return -1; }
    auto it = od->attrs.find(attr);
    if (it == od->attrs.end() || it->second.deref() != &it->second) { why = "container " + label; return -1; }
    const int ci = contOf(label, it->second, hash, why);
    if (ci >= 0) { L->conts[ci].oobj = oi; L->conts[ci].attr = attr; }
    return ci;
}
int Compiler::contOf(const std::string& name, Value& cv, bool hash, std::string& why) {
    cv.packedSettle();   // (an Array that packed itself and unpacked since is a plain one again)
    if (!hash && plainPackedWords(cv, true)) {   // its words, Nums
        L->conts.push_back({name, false, KT::Num, false, !cv.packed()->selfPacked});
        return (int)L->conts.size() - 1;
    }
    if (!hash && plainPackedWords(cv, false)) {   // Int words: an Int container
        L->conts.push_back({name, false, KT::Int, false});
        return (int)L->conts.size() - 1;
    }
    if (!plainContainer(cv, hash)) { why = "container " + name + " of a kind a plain store would not honour"; return -1; }
    const Value* first = nullptr;
    if (hash) { for (auto& kv : *cv.hash()) { first = &kv.second; break; } }
    else if (!cv.arr()->empty()) first = &(*cv.arr())[0];
    KT elem = KT::Void;
    bool objs = false;
    if (first) {
        if (plainIntValue(*first)) elem = KT::Int;
        else if (plainStrValue(*first)) elem = KT::Str;
        else if (plainNumValue(*first)) elem = KT::Num;
        else if (plainBoolValue(*first)) elem = KT::Bool;
        else if (plainCxValue(*first)) elem = KT::Cx;
        else if (!hash && first->t == VT::Object) objs = true;   // (pushed onto; an element read refuses)
        else { why = "container " + name + " holds neither a plain Int, Num or Bool nor a plain Str"; return -1; }
    }
    L->conts.push_back({name, hash, elem, false});
    L->conts.back().objs = objs;
    return (int)L->conts.size() - 1;
}

// The program's `@g` read as a grid, `@g[i][j]`: a plain Array whose first
// element is a row — a plain Array, or one that is Int or Num words — whose
// first element is a plain Int, Num or Bool. Every read checks its own row and
// element again (GGet), as CGet checks an element, so a ragged or mixed grid
// only bails where it is. A container is a grid or a list in one loop, not
// both.
int Compiler::gridOf(const std::string& name, Value& cv, std::string& why) {
    cv.packedSettle();
    if (cv.shape() && shapedNums(cv)) {
        L->conts.push_back({name, false, KT::Num, false, true});
        L->conts.back().grid = L->conts.back().shaped = true;
        return (int)L->conts.size() - 1;
    }
    if (cv.pk_ == PK::Packed || !plainContainer(cv, false)) {
        why = "container " + name + " of a kind a plain store would not honour";
        return -1;
    }
    const Value* row = cv.arr()->empty() ? nullptr : (*cv.arr())[0].deref();
    if (!row || row->t != VT::Array) { why = "container " + name + " holds neither a plain Int nor a plain Str yet"; return -1; }
    const bool words = plainPackedWords(*row, false), nwords = !words && plainPackedWords(*row, true);
    const Value* first = !words && !nwords && plainContainer(*row, false, true) && !row->arr()->empty() ? &(*row->arr())[0] : nullptr;
    const bool bools = first && plainBoolValue(*first), nums = nwords || (first && plainNumValue(*first));
    if (!words && !bools && !nums && !(first && plainIntValue(*first))) {
        why = "container " + name + " holds neither a plain Int nor a plain Str (rows of Ints, Nums or Bools)";
        return -1;
    }
    L->conts.push_back({name, false, bools ? KT::Bool : nums ? KT::Num : KT::Int, false});
    L->conts.back().grid = true;
    return (int)L->conts.size() - 1;
}

// `@g[ROW][COL]`, both Ints with no side effect: an Int read through a row.
KNode* Compiler::gridRef(IKernel& k, const Callable* c, Index* ix, KT& t) {
    if (!L || L->sub) return refuse("a container in a sub");
    auto* in = static_cast<Index*>(ix->base.get());
    if (ix->isHash || ix->multiDim || ix->zen || ix->semicolonSub || !ix->adverb.empty() || !ix->index ||
        in->isHash || in->multiDim || in->zen || in->semicolonSub || !in->adverb.empty() || !in->index || !in->base ||
        in->base->kind != NK::VarExpr)
        return refuse("a subscript of this form");
    auto* bv = static_cast<VarExpr*>(in->base.get());
    if (bv->declare || bv->name.empty() || bv->name[0] != '@' || !bv->attrBare.empty()) return refuse("a subscript of something not an @ variable");
    std::string why;
    const int ci = cont(bv->name, false, why, true);
    if (ci < 0) return refuse(why);
    if (sideEffect(in->index.get()) || sideEffect(ix->index.get())) return refuse("a subscript with a side effect");
    if (objCallIn(in->index.get()) || objCallIn(ix->index.get())) return refuse("a grid subscript that calls a method");
    KT rt, ct;
    KNode* ri = expr(k, c, in->index.get(), false, rt);
    if (!ri) return nullptr;
    KNode* cj = expr(k, c, ix->index.get(), false, ct);
    if (!cj) return nullptr;
    if (rt != KT::Int || ct != KT::Int) return refuse("a grid subscript that is not an Int");
    if (L->conts[ci].shaped) return refuse("a row of a shaped array");
    t = L->conts[ci].elem;
    KNode* n = k.node(t == KT::Bool ? KOp::GBGet : t == KT::Num ? KOp::GNGet : KOp::GGet);
    n->lit = ci; n->a = ri; n->b = cj;
    L->gridReads.push_back(n);
    return n;
}

// `@m[ROW; COL]` of a `my num @m[R;C]`, both Ints with no side effect
KNode* Compiler::shapedRef(IKernel& k, const Callable* c, Index* ix, KOp op) {
    if (!L || L->sub) return refuse("a container in a sub");
    if (ix->isHash || !ix->multiDim || ix->zen || ix->semicolonSub || !ix->adverb.empty() || !ix->index || !ix->base ||
        ix->base->kind != NK::VarExpr || ix->index->kind != NK::ListExpr)
        return refuse("a subscript of this form");
    auto* bv = static_cast<VarExpr*>(ix->base.get());
    const auto& dims = static_cast<ListExpr*>(ix->index.get())->items;
    if (bv->declare || bv->name.empty() || bv->name[0] != '@' || !bv->attrBare.empty() || dims.size() != 2) return refuse("a subscript of this form");
    std::string why;
    const int ci = cont(bv->name, false, why, true);
    if (ci < 0) return refuse(why);
    if (!L->conts[ci].shaped) return refuse("a subscript with a semicolon of an array that is no `my num @m[R;C]`");
    KNode* n = k.node(op); n->lit = ci;
    for (int d = 0; d < 2; d++) {
        if (sideEffect(dims[d].get())) return refuse("a subscript with a side effect");
        if (objCallIn(dims[d].get())) return refuse("a grid subscript that calls a method");
        KT kt;
        KNode* x = expr(k, c, dims[d].get(), false, kt);
        if (!x) return nullptr;
        if (kt != KT::Int) return refuse("a grid subscript that is not an Int");
        (d ? n->b : n->a) = x;
    }
    if (op == KOp::MGet) readCont(ci);
    return n;
}

// `@a[EXPR]` / `%h{EXPR}` as a container node of kind `op`: the subscript an
// Int (or, for a hash, a Str), with no side effect of its own, so that the
// order the generic path evaluates a store's two sides in cannot matter.
KNode* Compiler::contRef(IKernel& k, const Callable* c, Index* ix, KOp op, KT& elem) {
    if (!L || L->sub) return refuse("a container in a sub");
    if (ix->multiDim || ix->zen || ix->semicolonSub || !ix->adverb.empty() || !ix->index || !ix->base ||
        ix->base->kind != NK::VarExpr)
        return refuse("a subscript of this form");
    auto* bv = static_cast<VarExpr*>(ix->base.get());
    const bool hash = ix->isHash;
    if (bv->declare || bv->name.empty() || bv->name[0] != (hash ? '%' : '@'))
        return refuse("a subscript of something not an @ or % variable");
    std::string why;
    const int ci = bv->attrBare.empty() ? cont(bv->name, hash, why) : attrCont(bv, hash, why);
    if (ci < 0) return refuse(why);
    if (sideEffect(ix->index.get())) return refuse("a subscript with a side effect");
    if (objCallIn(ix->index.get())) {
        L->subsObjCall = true;
        if (L->objWrites) return refuse("a subscript that calls a method, in a loop that writes attributes");
    }
    KT kt;
    KNode* key = expr(k, c, ix->index.get(), false, kt);
    if (!key) return nullptr;
    uint8_t fl = hash ? kCHash : 0;
    if (kt == KT::Str && hash) fl |= kCStrKey;
    else if (kt != KT::Int) return refuse("a subscript neither an Int nor a hash's Str");
    KNode* n = k.node(op); n->lit = ci; n->a = key; n->nargs = fl;
    elem = L->conts[ci].elem;
    if (op != KOp::CSet) readCont(ci);
    return n;
}

KNode* Compiler::expr(IKernel& k, const Callable* c, Expr* e, bool cond, KT& t) {
    if (!e) return nullptr;
    switch (e->kind) {
        case NK::Whatever: {   // a WhateverCode's argument, in a chain stage (lchain)
            if (!L || L->whatever < 0) return refuse("a Whatever");
            t = L->whateverT;
            return slotRead(k, t, L->whatever);
        }
        case NK::IntLit: {
            auto* l = static_cast<IntLit*>(e);
            if (!l->big.empty()) return refuse("an integer literal beyond 64 bits");
            KNode* n = k.node(KOp::Lit); n->lit = l->v; t = KT::Int;
            return n;
        }
        case NK::NameTerm: {
            // A top-level `constant` holding a machine Int or a Bool is that literal.
            // Only where the term resolves from the global scope itself — a
            // top-level sub's body, a loop of the mainline — and to the
            // program's own top-level constant: that one runs once, so every
            // closure sharing this kernel reads the same value, and a constant
            // is never assigned. From any scope between, a declaration that
            // has not run yet at the first call (an outer routine's `my \N`
            // below the call) would leave the global's value baked into the
            // kernel for every later one. Its slot must hold the value itself,
            // not a container another name shares.
            auto* nt = static_cast<NameTerm*>(e);
            if (nt->name == "rand" && L && !L->sub && nt->ofType.empty() && !nt->defConstraint) {
                Env* const from = L->bodies.empty() ? L->env : bodyEnv();
                Env* owner = nullptr;
                if (!from || from->findRaw("rand", &owner) || from->findRaw("&rand", &owner)) return refuse("a `rand` of the program's own");
                t = KT::Num;
                L->draws++;
                return k.node(KOp::NRand);
            }
            // `pi`, `e`, `tau` and `i`, unless the program has one of its own
            if (L && !L->sub && nt->ofType.empty() && !nt->defConstraint && !ownName(nt->name)) {
                Value cv;
                if (nt->name.size() <= 4 && nt->name != "now" && nameTermConstant(nt->name, cv, false)) {
                    if (cv.t == VT::Num) { KNode* n = k.node(KOp::Lit); n->lit = dbits(cv.n); t = KT::Num; return n; }
                    if (plainCxValue(cv)) { KNode* n = k.node(KOp::XLit); n->lit = dbits(cv.n); n->den = dbits(cv.im()); t = KT::Cx; return n; }
                }
            }
            if (!constants) {   // a verdict for now, not for the body (resolveFailed; the loop's retry)
                resolveFailed = true;
                return refuse("the term " + nt->name + " while other threads are live");
            }
            if (!nt->ofType.empty() || nt->defConstraint || !constants->count(nt->name))
                return refuse("the term " + nt->name);
            const Callable* home = c ? c : !L ? nullptr : L->bodies.empty() ? L->sub : L->bodies.back();
            Env* scope = home ? (home->closure ? home->closure.get() : global) : L ? L->env : nullptr;
            Env* owner = nullptr;
            const Value* p = scope ? scope->findRaw(nt->name, &owner) : nullptr;
            if (!p || scope != global || owner != global || p->deref() != p ||
                !(plainIntValue(*p) || plainBoolValue(*p)))
                return refuse("the term " + nt->name + " (not a top-level Int or Bool constant)");
            KNode* n = k.node(KOp::Lit);
            if (plainBoolValue(*p)) { n->lit = p->b ? 1 : 0; t = KT::Bool; }
            else { n->lit = p->i; t = KT::Int; }
            return n;
        }
        case NK::NumLit: {
            // `0.5e0`; `0.5` is a Rat
            auto* l = static_cast<NumLit*>(e);
            if (!L || L->sub) return refuse("a Num in a sub");
            if (l->imaginary) {   // `2i`
                if (l->isRat && l->ratDen <= 0) return refuse("a Complex literal of this size");
                KNode* n = k.node(KOp::XLit); n->lit = dbits(0.0);
                Value lv = L->interp ? const_cast<Interpreter*>(L->interp)->eval(l) : Value();
                if (!plainCxValue(lv)) return refuse("a Complex literal");
                n->lit = dbits(lv.n); n->den = dbits(lv.im());
                t = KT::Cx;
                return n;
            }
            if (l->isRat) {
                // `0.5`: reduced here as the generic path reduces it
                if (!kHasExact) return refuse("a Rat without 128-bit integers");
                if (!l->bigNum.empty() || !l->bigDen.empty() || l->ratDen <= 0) return refuse("a Rat literal of this size");
                long long g = std::gcd(l->ratNum < 0 ? -l->ratNum : l->ratNum, l->ratDen);
                if (g <= 0) g = 1;
                KNode* n = k.node(KOp::XLit); n->lit = l->ratNum / g; n->slot = (int32_t)0;
                n->den = l->ratDen / g;
                t = KT::Exact;
                return n;
            }
            KNode* n = k.node(KOp::Lit); n->lit = dbits(l->v); t = KT::Num;
            return n;
        }
        case NK::BoolLit: {
            // a truth value, or a loop kernel's Bool value (a sub kernel's
            // values are Ints)
            if (!cond && (!L || L->sub)) return refuse("a Bool outside a condition");
            KNode* n = k.node(KOp::Lit); n->lit = static_cast<BoolLit*>(e)->v ? 1 : 0; t = KT::Bool;
            return n;
        }
        case NK::StrLit: {
            if (!L || L->sub) return refuse("a string in a sub");
            KNode* n = k.slit(static_cast<StrLit*>(e)->v); t = KT::Str;
            return n;
        }
        case NK::InterpStr: {
            // "…" with nothing interpolated: its parts are literal text, each
            // already NFC, and pure ASCII joins without renormalizing
            if (!L || L->sub) return refuse("a string in a sub");
            std::string s;
            auto* is = static_cast<InterpStr*>(e);
            bool literal = true;
            for (auto& p : is->parts) literal = literal && p && p->kind == NK::StrLit;
            if (!literal) {
                // "…$x…": the parts' texts joined, renormalized as `~` does
                // (normalizing a join in steps is normalizing it once)
                KNode* acc = nullptr;
                for (auto& p : is->parts) {
                    if (!p) return refuse("an interpolated string");
                    // expr() sets pt, so it must run before asStr() reads it: as
                    // two arguments of one call their order is unspecified, and
                    // GCC 15 -O3 read pt first (an Int part went in unconverted
                    // and SIGSEGV'd, issue #175)
                    KT pt;
                    KNode* pv = expr(k, c, p.get(), false, pt);
                    KNode* pn = asStr(k, pv, pt);
                    if (!pn) return refuse("an interpolated part that is neither an Int nor a Str");
                    if (!acc) { acc = pn; continue; }
                    KNode* cat = k.node(KOp::SCat); cat->a = acc; cat->b = pn; cat->slot = L->nstr++;
                    acc = cat;
                }
                if (!acc) return refuse("an empty interpolation");
                t = KT::Str;
                return acc;
            }
            for (auto& p : is->parts) s += static_cast<StrLit*>(p.get())->v;
            if (is->parts.size() > 1)
                for (unsigned char ch : s) if (ch >= 0x80) return refuse("a non-ASCII string in parts");
            KNode* n = k.slit(std::move(s)); t = KT::Str;
            return n;
        }
        case NK::VarExpr: {
            auto* v = static_cast<VarExpr*>(e);
            // an `int` parameter's reads are marked native: to a sub kernel,
            // which holds every value as an int64, it is a parameter like any other
            const bool natParam = !L && v->nativeIntRead && !v->declare && !v->viaPseudoPkg && !v->pkgSymbol &&
                                  !v->processScoped && !v->nativeNumRead && !v->nativeStrRead && !v->synthTopic &&
                                  nativeIntParam(*c, v->name);
            // …and to a loop kernel a native variable of the program is one of
            // its numbers, at full width (nativeInt64Value)
            const bool natVar = L && (nativeVarRead(v) || (!L->sub && nativeStrVarRead(v)));
            if (L && !L->selfs.empty() && !v->attrBare.empty() && v->name[0] == '$' && v->attrTwin.empty() && plainVarRead(v))
                return attrVar(k, c, v, t);
            // (a `.method`'s own `$_` is the loop's or a given's topic, when the kernel holds that)
            const bool topicCall = L && !L->sub && v->synthTopic && lookup(v->name);
            if (!natParam && !natVar && !plainVarRead(v, topicCall))
                return refuse("variable " + v->name + " (a declaration or a special form)");
            if (!L) {
                const int i = paramIndex(*c, v->name);
                if (i < 0) return nullptr;
                KNode* n = k.node(KOp::Param); n->slot = i; t = KT::Int;
                return n;
            }
            const LSym* s = lookup(v->name);
            KT st;
            int slot;
            if (s && s->obj >= 0) return refuse("an object the loop makes, used as a value: " + v->name);
            if (s && !s->src.empty()) return refuse("container " + v->name + " used as a value");
            if (s) { st = s->t; slot = s->slot; }
            else {
                if (L->sub) return refuse("variable " + v->name + " from outside the sub");
                // a variable of the program, found from the loop's scope or a
                // body's own: copied into the frame at entry
                Env* const bs = bodyEnv();
                const LOuter* o = outerNamed(bs, v->name);
                if (!o) {
                    if (!bs) for (auto& x : L->oobjs) if (x.name == v->name) return refuse("an object of the program, used as a value: " + v->name);
                    if (!plainScalarName(v->name)) return refuse("variable " + v->name);
                    Env* owner = nullptr;
                    Value* raw = (bs ? bs : L->env)->findRaw(v->name, &owner);
                    if (!raw) return refuse("variable " + v->name + " is not in scope");
                    // (one variable under the loop's name for it and a body's has one slot)
                    for (size_t i = 0; !o && i < L->outer.size(); i++) {
                        if (!bs && !L->outer[i].scope) continue;
                        const Value* r2 = (L->outer[i].scope ? L->outer[i].scope : L->env)->findRaw(L->outer[i].name);
                        if (!r2 || r2->deref() != raw->deref()) continue;
                        L->aliases.push_back({bs, v->name, i, false});
                        o = &L->outer[i];
                    }
                    if (!o) {
                    // while other threads are live, one that can reach the
                    // variable may be storing into it: looked at under its stripe
                    const Value* cvp = raw->deref();
                    Value cvCopy;
                    if (L->threads && !L->interp->cellPrivate(owner, cvp)) {
                        auto sl = Interpreter::lockStripe(cvp);
                        cvCopy = *cvp;
                        cvp = &cvCopy;
                    }
                    const Value& cv = *cvp;
                    KT vt;
                    bool nat = false;
                    if (natVar) {
                        // (never promoted: a native int holds no Rat)
                        if (v->nativeIntRead && nativeInt64Value(cv) && !L->promoted(v->name)) { vt = KT::Int; slot = L->nint++; }
                        else if (v->nativeNumRead && nativeNum64Value(cv)) { vt = KT::Num; slot = L->nint++; }
                        else if (v->nativeStrRead && plainStrValue(cv)) { vt = KT::Str; slot = L->nstr++; }
                        else return refuse("variable " + v->name + " is not a full-width native int or num, nor a str");
                        nat = true;
                    }
                    else if (plainIntValue(cv) && L->promoted(v->name)) { vt = KT::Exact; slot = exactSlot(); }
                    else if (plainIntValue(cv)) { vt = KT::Int; slot = L->nint++; }
                    else if (plainRatValue(cv) && kHasExact) { vt = KT::Exact; slot = exactSlot(); }
                    else if (plainNumValue(cv)) { vt = KT::Num; slot = L->nint++; }
                    else if (plainStrValue(cv)) { vt = KT::Str; slot = L->nstr++; }
                    else if (plainBoolValue(cv)) { vt = KT::Bool; slot = L->nint++; }   // 0 or 1
                    else if (plainCxValue(cv)) { vt = KT::Cx; slot = exactSlot(); }
                    else return refuse("variable " + v->name + " holds neither a plain Int, Rat, Num, Complex, Str nor Bool");
                    L->outer.push_back({v->name, vt, slot, false, nat, bs});
                    o = &L->outer.back();
                    }
                }
                st = o->t; slot = o->slot;
            }
            KNode* n = k.node(st == KT::Str ? KOp::SVar : twoWords(st) ? KOp::XVar : KOp::Param);
            n->slot = slot; t = st;
            return n;
        }
        case NK::Index: {
            // an element read: the element is checked on every read, and
            // anything but the kind the loop was compiled for bails
            if (!L) return nullptr;
            if (auto* gx = static_cast<Index*>(e); gx->base && gx->base->kind == NK::Index) return gridRef(k, c, gx, t);
                else if (gx->multiDim) { t = KT::Num; return shapedRef(k, c, gx, KOp::MGet); }
            KT et;
            KNode* n = contRef(k, c, static_cast<Index*>(e), KOp::CGet, et);
            if (!n) return nullptr;
            if (et == KT::Void)
                return refuse("container " + L->conts[n->lit].name + " holds neither a plain Int nor a plain Str yet");
            if (et == KT::Str) { n->op = KOp::SCGet; n->slot = L->nstr++; }
            if (et == KT::Bool) n->op = KOp::CBGet;
            if (et == KT::Num) n->op = KOp::CNGet;
            if (et == KT::Cx) n->op = KOp::CXGet;
            t = et;
            return n;
        }
        case NK::Unary: {
            auto* u = static_cast<Unary*>(e);
            if (!u->operand) return nullptr;
            KT ot;
            if ((u->op == "++" || u->op == "--") && L && u->operand->kind == NK::Index) {
                // an element stepped in place; a hole or a missing key counts
                // from 0, as the generic path's does
                KT et;
                KNode* n = contRef(k, c, static_cast<Index*>(u->operand.get()), KOp::CPreInc, et);
                if (!n) return nullptr;
                LCont& ct = L->conts[n->lit];
                if (et == KT::Str || et == KT::Bool || et == KT::Cx) return refuse("++/-- on a Str, a Bool or a Complex element");
                const bool num = et == KT::Num;
                if (!num) ct.elem = KT::Int;
                wroteCont(ct);
                n->op = u->postfix ? (u->op == "++" ? (num ? KOp::CNPostInc : KOp::CPostInc) : num ? KOp::CNPostDec : KOp::CPostDec)
                                   : (u->op == "++" ? (num ? KOp::CNPreInc : KOp::CPreInc) : num ? KOp::CNPreDec : KOp::CPreDec);
                if (num) n->nargs |= kCNotNum;
                if (!u->postfix) prefix = true;
                L->usesInc = true;
                t = ct.elem;
                return n;
            }
            if (u->op == "++" || u->op == "--") {
                if (!L) return nullptr;
                if (u->operand->kind != NK::VarExpr) return refuse("++/-- on something not a variable");
                if (auto* ov = static_cast<VarExpr*>(u->operand.get()); !ov->attrBare.empty() && !L->selfs.empty()) {
                    if (ov->name.size() < 3 || ov->name[1] != '!' || !markWritten(*L->selfs.back(), ov->attrBare))
                        return refuse("++/-- on " + ov->name);
                }
                KNode* tn = expr(k, c, u->operand.get(), false, ot);
                if (!tn) return nullptr;
                if (ot != KT::Int && ot != KT::Num && ot != KT::Exact) return refuse("++/-- on a Str or a Bool");
                const std::string& nm = static_cast<VarExpr*>(u->operand.get())->name;
                if (const LSym* s = lookup(nm)) { if (s->ro) return refuse("++/-- on a loop variable"); }
                else if (static_cast<VarExpr*>(u->operand.get())->attrBare.empty() && !markOuterWritten(nm)) return nullptr;
                if (!u->postfix) prefix = true;
                L->usesInc = true;
                const bool num = ot == KT::Num, ex = ot == KT::Exact;
                KNode* n = k.node(u->postfix ? (u->op == "++" ? (ex ? KOp::XPostInc : num ? KOp::NPostInc : KOp::PostInc)
                                                              : (ex ? KOp::XPostDec : num ? KOp::NPostDec : KOp::PostDec))
                                             : (u->op == "++" ? (ex ? KOp::XPreInc : num ? KOp::NPreInc : KOp::PreInc)
                                                              : (ex ? KOp::XPreDec : num ? KOp::NPreDec : KOp::PreDec)));
                n->slot = tn->slot; t = ot;
                return n;
            }
            if (u->postfix && u->op == "i" && L && !L->sub) {   // `$x\i`
                KNode* a = expr(k, c, u->operand.get(), false, ot);
                if (!a) return nullptr;
                if (ot != KT::Cx && !realOperand(a, ot)) return refuse("postfix i on this type");
                KNode* n;
                if (ot == KT::Cx) { n = k.node(KOp::CxTimesI); n->a = a; }
                else { n = k.node(KOp::CxMake); n->b = asNum(k, a, ot); n->a = k.node(KOp::Lit); n->a->lit = dbits(0.0); }
                noteOp("i"); prefix = true;
                t = KT::Cx;
                return n;
            }
            if (u->postfix) return nullptr;
            if (u->op == "-") {
                KNode* a = expr(k, c, u->operand.get(), false, ot);
                if (a && ot == KT::Cx) { prefix = true; KNode* n = k.node(KOp::CxNeg); n->a = a; t = ot; return n; }
                if (!a || (ot != KT::Int && ot != KT::Num && ot != KT::Exact)) return nullptr;
                prefix = true;
                KNode* n = k.node(ot == KT::Num ? KOp::NNeg : ot == KT::Exact ? KOp::XNeg : KOp::Neg); n->a = a; t = ot;
                return n;
            }
            if ((u->op == "!" || u->op == "not") && (cond || (L && !L->sub))) {
                KNode* a = cexpr(k, c, u->operand.get(), ot);
                if (!a || ot == KT::Str || ot == KT::Void) return nullptr;
                prefix = true;
                KNode* n = k.node(KOp::Not); n->a = a; t = KT::Bool;
                return n;
            }
            return refuse("prefix " + u->op);
        }
        case NK::Binary: {
            auto* b = static_cast<Binary*>(e);
            return binop(k, c, b->op, b->written(), b->lhs.get(), b->rhs.get(), cond, t);
        }
        case NK::ChainExpr: return chain(k, c, static_cast<ChainExpr*>(e), t);
        case NK::Ternary: {
            auto* tn = static_cast<Ternary*>(e);
            KT ct, at, bt;
            KNode* cn = cexpr(k, c, tn->cond.get(), ct);
            if (cn && (ct == KT::Str || ct == KT::Void)) return refuse("a Str as a condition");
            KNode* an = cn ? expr(k, c, tn->then.get(), cond, at) : nullptr;
            KNode* bn = an ? expr(k, c, tn->els.get(), cond, bt) : nullptr;
            if (!bn || at != bt || at == KT::Void) return refuse("?? !! of these types");
            KNode* n = k.node(at == KT::Str ? KOp::SCond : KOp::Cond); n->a = cn; n->b = an; n->c = bn; t = at;
            return n;
        }
        case NK::Assign: {
            if (!L) return nullptr;
            auto* a = static_cast<Assign*>(e);
            if (!a->userOp && !a->containerSigil && a->target && a->target->kind == NK::Index) {
                if (static_cast<Index*>(a->target.get())->multiDim) {   // `@m[i;j] = NUM` and `op=`
                    const KOp op = a->op == "=" ? KOp::MSet : a->op == "+=" ? KOp::MAddTo : a->op == "-=" ? KOp::MSubTo
                                 : a->op == "*=" ? KOp::MMulTo : a->op == "/=" ? KOp::MDivTo : KOp::MGet;
                    if (op == KOp::MGet) return refuse("element assignment " + a->op + " on a shaped array");
                    const unsigned d0 = L->draws;
                    KNode* n = shapedRef(k, c, static_cast<Index*>(a->target.get()), op);
                    if (!n) return nullptr;
                    const unsigned d1 = L->draws, stores = L->conts[(size_t)n->lit].stores;
                    KT vt;
                    KNode* v = expr(k, c, a->value.get(), false, vt);
                    if (!v) return nullptr;
                    if (stores != L->conts[(size_t)n->lit].stores) return refuse("an element store whose value stores into the same container");
                    if (d1 != d0 && L->draws != d1) return refuse("a `rand` in both a subscript and what is stored there");
                    if (vt != KT::Num && (op == KOp::MSet || !(vt == KT::Int || ratLitBesideNum(v, vt, KT::Num)))) return refuse("a store into a shaped array of this type");
                    if (op != KOp::MSet) noteOp(a->written().substr(0, a->written().size() - 1));   // `×=` notes `×`
                    wroteCont(L->conts[(size_t)n->lit]);
                    n->c = asNum(k, v, vt);
                    t = KT::Num;
                    return n;
                }
                // an element store, in place (logged first: see contSlot)
                KT et, vt;
                const unsigned d0 = L->draws;
                KNode* n = contRef(k, c, static_cast<Index*>(a->target.get()), KOp::CSet, et);
                const unsigned d1 = L->draws;
                const unsigned stores = n ? L->conts[(size_t)n->lit].stores : 0;
                if (!n) return nullptr;
                const int ci = (int)n->lit;
                KNode* v = expr(k, c, a->value.get(), false, vt);
                if (!v) return nullptr;
                // (the walk works out the subscript, the element and the value in an order of its own)
                if (stores != L->conts[ci].stores) return refuse("an element store whose value stores into the same container");
                LCont& ct = L->conts[ci];
                KOp op;
                if (a->op == "=") {
                    if (vt == KT::Void || vt == KT::Exact) return refuse("an element store of this type");
                    if (ct.objs || (ct.elem != KT::Void && ct.elem != vt)) return refuse("a store that would change a container's element type");
                    ct.elem = vt;
                    op = vt == KT::Str ? KOp::SCSet : vt == KT::Num ? KOp::CNSet : vt == KT::Bool ? KOp::CBSet : vt == KT::Cx ? KOp::CXSet : KOp::CSet;
                }
                else if (ct.elem == KT::Bool) return refuse("element assignment " + a->op + " on a Bool");
                else if ((a->op == "+=" || a->op == "-=" || a->op == "*=" || a->op == "/=") && !ct.objs &&
                         ((ct.elem == KT::Cx && (vt == KT::Cx || realOperand(v, vt))) || (ct.elem == KT::Void && vt == KT::Cx))) {
                    ct.elem = KT::Cx;
                    op = a->op[0] == '+' ? KOp::CXAddTo : a->op[0] == '-' ? KOp::CXSubTo
                       : a->op[0] == '*' ? KOp::CXMulTo : KOp::CXDivTo;
                    if (vt != KT::Cx) n->nargs |= vt == KT::Num ? kCReal : kCReal | kCNotNum;
                    if (vt != KT::Cx) v = asNum(k, v, vt);
                    noteOp(a->written().substr(0, a->written().size() - 1));
                }
                else if (ct.elem == KT::Cx) return refuse("element assignment " + a->op + " on a Complex");
                // a Num takes a Num, or an Int or a Rat literal read as one; an
                // element nothing has said the type of is a Num by a Num alone
                else if ((a->op == "+=" || a->op == "-=" || a->op == "*=" || a->op == "/=") && !ct.objs &&
                         ((ct.elem == KT::Num && (vt == KT::Num || vt == KT::Int || ratLitBesideNum(v, vt, KT::Num))) ||
                          (ct.elem == KT::Void && vt == KT::Num))) {
                    ct.elem = KT::Num;
                    op = a->op[0] == '+' ? KOp::CNAddTo : a->op[0] == '-' ? KOp::CNSubTo
                       : a->op[0] == '*' ? KOp::CNMulTo : KOp::CNDivTo;
                    if (vt != KT::Num) n->nargs |= kCNotNum;
                    v = asNum(k, v, vt);
                    noteOp(a->written().substr(0, a->written().size() - 1));   // `×=` notes `×`
                }
                else if ((a->op == "+=" || a->op == "-=" || a->op == "*=") && vt == KT::Int && ct.elem != KT::Str && ct.elem != KT::Num) {
                    ct.elem = KT::Int;
                    op = a->op[0] == '+' ? KOp::CAddTo : a->op[0] == '-' ? KOp::CSubTo : KOp::CMulTo;
                    noteOp(a->written().substr(0, a->written().size() - 1));   // `×=` notes `×`
                }
                else if (a->op == "~=" && (vt == KT::Str || vt == KT::Int) && ct.elem != KT::Int && ct.elem != KT::Num) {
                    ct.elem = KT::Str;
                    v = asStr(k, v, vt);
                    op = KOp::CSApp;
                    noteOp("~");
                }
                else return refuse("element assignment " + a->op + " on these types");
                wroteCont(ct);
                n->op = op; n->b = v;
                t = ct.elem == KT::Str ? KT::Void : ct.elem;
                if (d1 != d0 && L->draws != d1) {   // `@a[6.rand.Int] = rand`: the subscript draws first, so it is worked out first
                    // (the walk stores `@a[6.rand.Int + 1] = rand` value first)
                    const NK sk = static_cast<Index*>(a->target.get())->index->kind;
                    if (a->op == "=" && sk != NK::MethodCall && sk != NK::Call) return refuse("a `rand` in both a subscript and what is stored there");
                    const KT kt = n->nargs & kCStrKey ? KT::Str : KT::Int;
                    int slot;
                    std::vector<KNode*> seq{keep(k, n->a, kt, slot)};
                    n->a = slotRead(k, kt, slot);
                    return seqVal(k, seq, n, t);
                }
                return n;
            }
            if (!a->userOp && !a->containerSigil && a->target && a->target->kind == NK::MethodCall && !L->sub) {
                // `$p.x = E`: an `is rw` accessor of an object held as slots
                auto* tm = static_cast<MethodCall*>(a->target.get());
                if (tm->methodExpr || tm->maybe || tm->allMode || tm->bang || tm->mutate || tm->hyper || tm->meta ||
                    !tm->methodQual.empty() || !tm->inv || !tm->args.empty() || !objClass(tm->inv.get()))
                    return refuse("an assignment of this form");
                VObj obj;
                KNode* pre = objExpr(k, c, tm->inv.get(), obj);
                if (!pre) return nullptr;
                Callable* mc = nullptr;
                const ClassAttr* at = objMethod(obj.cls, tm->method, 0, mc) == 2
                    ? const_cast<Interpreter*>(L->interp)->plainAccessorAttr(obj.cls, tm->method) : nullptr;
                if (!at || !at->rw) return refuse("an assignment to ." + tm->method + ", not an `is rw` accessor");
                return attrStore(k, c, obj, pre, tm->method, a, t);
            }
            if (a->userOp || a->containerSigil || !a->target || a->target->kind != NK::VarExpr)
                return refuse("an assignment of this form");
            auto* tv = static_cast<VarExpr*>(a->target.get());
            if (!tv->attrBare.empty() && !L->selfs.empty()) {   // `$!x = E` in a body compiled in place
                if (tv->declare || tv->name.size() < 3 || tv->name[0] != '$' || tv->name[1] != '!' || !tv->attrTwin.empty())
                    return refuse("an assignment to " + tv->name);
                return attrStore(k, c, *L->selfs.back(), nullptr, tv->attrBare, a, t);
            }
            KT vt;
            if (tv->declare) {
                // `my $x = EXPR`: a slot of the kernel's own, of EXPR's type.
                // Anything beyond a bare `my $x` changes what an assignment
                // means (a type check, a coercion, a container trait, `our` /
                // `state` storage).
                // A core type its value has already is no more than that:
                // `my Num $x`, `my Int $n`, and the full-width `num` and `int`.
                const std::string& dty = tv->d().declType;
                const KT want = dty.empty() ? KT::Void : declaredKind(dty);
                if (a->op != "=" || L->inModifier || tv->d().declScope != "my" || (!dty.empty() && want == KT::Void) ||
                    !tv->d().declCoerce.empty() || tv->d().declDefault || tv->d().declDynamic || tv->d().declExport ||
                    !tv->d().containerIs.empty() || tv->d().declShape || tv->d().declTypeExpr || tv->d().declSmiley ||
                    tv->d().declWhereExpr || tv->d().declHasWhere || !tv->d().declStubType.empty() || tv->pkgSymbol ||
                    tv->viaPseudoPkg || !(plainScalarName(tv->name) || anonScalarSlot(tv->name)) || mentions(a->value.get(), tv->name))
                    return refuse("a declaration with a type, a trait or its own name");
                if (objClass(a->value.get())) {   // an object the loop makes: its attributes, as slots
                    VObj o;
                    KNode* n = objExpr(k, c, a->value.get(), o);
                    if (!n) return nullptr;
                    for (auto& s : L->scopes.back()) if (s.name == tv->name) return refuse("a redeclaration");
                    const bool wasNamed = o.named();   // (then two names hold it: neither is written through)
                    if (!nameIt(o)) return nullptr;
                    const bool boxIt = L->selfs.empty() && L->isBoxed(tv->name);   // (it leaves the loop somewhere: made here)
                    if (boxIt || objShared(o)) {
                        std::vector<KNode*> seq;
                        if (n->op != KOp::Lit) seq.push_back(n);
                        int bx = -1;
                        if (boxIt && (bx = objBox(k, a->value.get(), o, L->nobj++, seq)) < 0) return nullptr;
                        if (objShared(o)) {   // another name's slots: this one may be assigned, so it gets its own
                            VObj own;
                            objFresh(o, own);
                            objCopy(k, o, own, seq);
                            o = std::move(own);
                        }
                        o.box = bx;
                        if (!(n = objSeq(k, seq))) return nullptr;
                    }
                    else o.box = -1;
                    o.owner = (int)L->vobjs.size();
                    o.srcs.clear();
                    if (wasNamed && !markAliased(o.owner)) return nullptr;
                    L->vobjs.push_back(std::move(o));
                    L->scopes.back().push_back({tv->name, KT::Void, -1, false, (int)L->vobjs.size() - 1});
                    t = KT::Void;
                    return n;
                }
                KNode* v = expr(k, c, a->value.get(), false, vt);
                if (!v) return nullptr;
                if (vt == KT::Void) return refuse("a declaration of an expression with no value");
                if (want != KT::Void && (vt != want || L->promoted(tv->name))) return refuse("a value not of its variable's declared type");
                for (auto& s : L->scopes.back()) if (s.name == tv->name) return refuse("a redeclaration");
                if (vt == KT::Int && L->promoted(tv->name)) { v = asExact(k, v, vt); vt = KT::Exact; }
                const int slot = vt == KT::Str ? L->nstr++ : twoWords(vt) ? exactSlot() : L->nint++;
                L->scopes.back().push_back({tv->name, vt, slot, false});
                KNode* n = k.node(vt == KT::Str ? KOp::SSet : twoWords(vt) ? KOp::XSet : KOp::Set);
                n->slot = slot; n->a = v;
                t = vt == KT::Str ? KT::Void : vt;
                return n;
            }
            if (const LSym* os = lookup(tv->name); os && os->obj >= 0 && plainVarRead(tv)) {
                // `$p = OBJECT` for a `my` held as slots: the new attributes,
                // worked out first, into its slots — when it is an object of
                // the same class with attributes of the same types
                if (a->op != "=" || os->ro) return refuse("an assignment to an object of this form");
                const int oi = os->obj;
                if (objClass(a->value.get()) != L->vobjs[oi].cls) return refuse("an assignment that would change an object's class");
                VObj o;
                KNode* n = objExpr(k, c, a->value.get(), o);
                if (!n) return nullptr;
                std::vector<KNode*> seq;
                if (n->op != KOp::Lit) seq.push_back(n);
                if (!objCopy(k, o, L->vobjs[oi], seq)) return refuse("an assignment that would change an attribute's type");
                if (o.named() && (!nameIt(o) || !markAliased(L->vobjs[oi].owner))) return nullptr;
                if (L->vobjs[oi].box >= 0 && objBox(k, a->value.get(), o, L->vobjs[oi].box, seq) < 0) return nullptr;
                t = KT::Void;
                return objSeq(k, seq);
            }
            else if (ClassInfo* vc = !os && a->op == "=" && L->selfs.empty() ? objClass(a->value.get()) : nullptr) {
                // `$p = OBJECT` for a variable of the program that holds an
                // object of that class: its slots take the new attributes,
                // and the object itself is made when the loop ends (the
                // write-back in tryLoopKernel). OBJECT must be a fresh one.
                const LOuterObj* oo = outerObj(tv);
                if (!oo || oo->readOnly || oo->ci != vc) return refuse("an object assigned to a variable of the program that holds none of its class");
                VObj o;
                KNode* n = objExpr(k, c, a->value.get(), o);
                if (!n) return nullptr;
                LOuterObj* wo = nullptr;
                for (auto& x : L->oobjs) if (x.name == tv->name) wo = &x;
                for (char w : wo->wr) if (w) return refuse("a write to an object of the program the loop also replaces");
                if (o.named() && (!nameIt(o) || !markAliased(wo->o.owner))) return nullptr;
                std::vector<KNode*> seq;
                if (n->op != KOp::Lit) seq.push_back(n);
                if (wo->o.box < 0) {
                    // (only ever given fresh objects: one is made when the loop ends)
                    if (!o.fresh) {
                        if (o.box >= 0) return needBox(tv->name);
                        (void)objBox(k, a->value.get(), o, -1, seq);   // (asks for the name's object slot, or refuses)
                        return nullptr;
                    }
                    for (auto& at : o.attrs) if (at.t == KT::Str) return refuse("an object with a Str, assigned to a variable of the program");
                }
                if (!objCopy(k, o, wo->o, seq)) return refuse("an assignment that would change an attribute's type");
                if (wo->o.box >= 0 && objBox(k, a->value.get(), o, wo->o.box, seq) < 0) return nullptr;
                if (wo->dirty < 0) wo->dirty = L->nint++;
                KNode* one = k.node(KOp::Lit); one->lit = 1;
                KNode* d = k.node(KOp::Set); d->slot = wo->dirty; d->a = one;
                seq.push_back(d);
                t = KT::Void;
                return objSeq(k, seq);
            }
            KT tt;
            KNode* tn = expr(k, c, tv, false, tt);
            if (!tn) return nullptr;
            KNode* v = expr(k, c, a->value.get(), false, vt);
            if (!v) return nullptr;
            // `$n += $i %% 3`: the Bool is the Int it numifies to, as for `+`
            if (vt == KT::Bool && a->op != "=" && a->op != "~=" && tt != KT::Str && tt != KT::Bool) vt = KT::Int;
            KOp kop;
            // an Int variable that is given a Rat (`$t += 0.5`) is an exact
            // slot: compiled again with it promoted
            if (tt == KT::Int && vt == KT::Exact &&
                (a->op == "=" || a->op == "+=" || a->op == "-=" || a->op == "*=" || a->op == "/=")) {
                if (const LSym* s = lookup(tv->name); s && s->ro) return refuse("an assignment to a loop variable");
                if (!L->promoted(tv->name)) L->promote.push_back(tv->name);
                L->again = true;
                return refuse("an Int variable given a Rat (compiled again)");
            }
            if (tt == KT::Int && vt == KT::Int && a->op == "/=") {
                // the promotion makes an exact slot, which needs 128-bit
                // integers: without them (MSVC, 32-bit targets) the loop ran
                // exact ops that were compiled out, and crashed
                if (!kHasExact) return refuse("a Rat without 128-bit integers");
                if (const LSym* s = lookup(tv->name); s && s->ro) return refuse("an assignment to a loop variable");
                if (!L->promoted(tv->name)) L->promote.push_back(tv->name);
                L->again = true;
                return refuse("an Int variable divided (compiled again)");
            }
            if (a->op == "=") {
                if (vt != tt && !(tt == KT::Exact && vt == KT::Int)) return refuse("an assignment that would change a variable's type");
                if (tt == KT::Exact) v = asExact(k, v, vt);
                kop = tt == KT::Str ? KOp::SSet : twoWords(tt) ? KOp::XSet : KOp::Set;
                // `$s = $s ~ X` is `$s ~= X`: the same text (an NFC string
                // stays NFC with ASCII appended, and anything else is
                // renormalized either way), without copying all of $s first
                if (kop == KOp::SSet && v->op == KOp::SCat && v->a->op == KOp::SVar && v->a->slot == tn->slot) {
                    v = v->b;
                    kop = KOp::SApp;
                }
                // `$s = X ~ $s` and `$s = $s.substr(…)` need the old text kept
                // while the new one is made from it: a std::string slot copies
                // all of it every step, and the boxed path does not (a shared
                // buffer's views, APPEND-PLAN.md)
                else if (kop == KOp::SSet && v->op == KOp::SCat && v->b->op == KOp::SVar && v->b->slot == tn->slot)
                    return refuse("a string prepended to itself (runs boxed, in a shared buffer)");
                else if (kop == KOp::SSet && v->op == KOp::Substr && v->a && v->a->op == KOp::SVar &&
                         v->a->slot == tn->slot)
                    return refuse("a string cut down to its own substr (runs boxed, as a view)");
            }
            else if (a->op == "~=" && tt == KT::Str && (vt == KT::Str || vt == KT::Int || vt == KT::Bool)) {
                v = asStr(k, v, vt);
                kop = KOp::SApp; noteOp("~");
            }
            else if ((a->op == "+=" || a->op == "-=" || a->op == "*=") && tt == KT::Int && vt == KT::Int) {
                kop = a->op[0] == '+' ? KOp::AddTo : a->op[0] == '-' ? KOp::SubTo : KOp::MulTo;
                noteOp(a->written().substr(0, a->written().size() - 1));   // `×=` notes `×`
            }
            // `$hi div= $base` is `$hi = $hi div $base`: the Div and Mod nodes
            // the binary ops make, stored back (a zero divisor bails as there)
            else if ((a->op == "div=" || a->op == "%=" || a->op == "mod=") && tt == KT::Int && vt == KT::Int) {
                KNode* d = k.node(a->op[0] == 'd' ? KOp::Div : KOp::Mod); d->a = tn; d->b = v;
                v = d; kop = KOp::Set;
                noteOp(a->written().substr(0, a->written().size() - 1));
            }
            // a Num variable takes a Num or an Int (converted); an Int
            // variable never takes a Num (it would change type)
            else if ((a->op == "+=" || a->op == "-=" || a->op == "*=" || a->op == "/=") && tt == KT::Exact &&
                     (vt == KT::Exact || vt == KT::Int)) {
                kop = a->op[0] == '+' ? KOp::XAddTo : a->op[0] == '-' ? KOp::XSubTo
                    : a->op[0] == '*' ? KOp::XMulTo : KOp::XDivTo;
                v = asExact(k, v, vt);
                noteOp(a->written().substr(0, a->written().size() - 1));   // `×=` notes `×`
            }
            else if ((a->op == "+=" || a->op == "-=" || a->op == "*=" || a->op == "/=") && tt == KT::Num &&
                     (vt == KT::Num || vt == KT::Int || ratLitBesideNum(v, vt, tt))) {
                kop = a->op[0] == '+' ? KOp::NAddTo : a->op[0] == '-' ? KOp::NSubTo
                    : a->op[0] == '*' ? KOp::NMulTo : KOp::NDivTo;
                v = asNum(k, v, vt);
                noteOp(a->written().substr(0, a->written().size() - 1));   // `×=` notes `×`
            }
            else if ((a->op == "+=" || a->op == "-=" || a->op == "*=" || a->op == "/=") && tt == KT::Cx &&
                     (vt == KT::Cx || realOperand(v, vt))) {
                const bool real = vt != KT::Cx;
                kop = a->op[0] == '+' ? (real ? KOp::CxAddRTo : KOp::CxAddTo) : a->op[0] == '-' ? (real ? KOp::CxSubRTo : KOp::CxSubTo)
                    : a->op[0] == '*' ? (real ? KOp::CxMulRTo : KOp::CxMulTo) : real ? KOp::CxDivRTo : KOp::CxDivTo;
                if (real) v = asNum(k, v, vt);
                noteOp(a->written().substr(0, a->written().size() - 1));
            }
            else return refuse("assignment operator " + a->op + " on these types");
            if (const LSym* s = lookup(tv->name)) { if (s->ro) return refuse("an assignment to a loop variable"); }
            else if (!markOuterWritten(tv->name)) return nullptr;
            KNode* n = k.node(kop); n->slot = tn->slot; n->a = v;
            t = tt == KT::Str ? KT::Void : tt;
            return n;
        }
        case NK::MethodCall: {
            // A few pure methods of an Int, a Num or a Str, each answered as
            // the generic path's own code answers it, and bailing where that
            // would fail or where its answer needs more than ASCII. Entered
            // only while no `augment` has touched a built-in type, which is
            // how a program could give Str its own.
            auto* m = static_cast<MethodCall*>(e);
            const bool sink = std::exchange(sinkCall, false);
            if (!L || L->sub || m->methodExpr || m->maybe || m->allMode || !bangInlinable(m) || m->mutate || m->hyper ||
                m->meta || !m->methodQual.empty() || !m->inv)
                return refuse("a method call");
            if (changedLater(m->args)) return refuse("an argument a later one changes");
            const std::string mn = calledName(m);
            const size_t na = m->args.size();
            if (objClass(m)) return refuse("an object the loop makes, used as a value");
            if (objClass(m->inv.get())) {   // a method of an object held as slots
                VObj self;
                KNode* sn = objExpr(k, c, m->inv.get(), self);
                return sn ? objCall(k, c, self, sn, mn, &m->args, nullptr, t, sink) : nullptr;
            }
            if (m->inv->kind == NK::VarExpr) {
                // `@a.elems`, `%h.elems`, `@a.push(EXPR)`, `@a.pop` on a container in place
                auto* iv = static_cast<VarExpr*>(m->inv.get());
                if (!iv->declare && !iv->name.empty() && (iv->name[0] == '@' || iv->name[0] == '%')) {
                    const bool hash = iv->name[0] == '%';
                    std::string why;
                    const int ci = iv->attrBare.empty() ? cont(iv->name, hash, why) : attrCont(iv, hash, why);
                    if (ci < 0) return refuse(why);
                    L->usesMethods = true;
                    if (mn == "elems" && !na) {
                        KNode* n = k.node(KOp::CElems); n->lit = ci; n->nargs = hash ? kCHash : 0;
                        t = KT::Int;
                        return n;
                    }
                    if (mn == "push" && !hash && na == 1 && m->args[0] && m->args[0]->kind != NK::Pair &&
                        !(m->args[0]->kind == NK::Unary && static_cast<Unary*>(m->args[0].get())->op == "|")) {
                        if (objClass(m->args[0].get())) {   // the object itself, made here or where its name was
                            if (!L->selfs.empty()) return refuse("a container in a method compiled in place");
                            VObj o;
                            KNode* on = objExpr(k, c, m->args[0].get(), o);
                            if (!on) return nullptr;
                            std::vector<KNode*> seq;
                            if (on->op != KOp::Lit) seq.push_back(on);
                            const int bx = objBox(k, m->args[0].get(), o, -1, seq);
                            if (bx < 0) return nullptr;
                            LCont& oc = L->conts[ci];
                            if (oc.elem != KT::Void) return refuse(".push of an object onto a container of Ints or Strs");
                            oc.objs = oc.written = oc.pushed = true;
                            KNode* pn = k.node(KOp::OPush); pn->lit = ci; pn->slot = bx;
                            seq.push_back(pn);
                            t = KT::Void;
                            return objSeq(k, seq);
                        }
                        KT vt;
                        KNode* v = expr(k, c, m->args[0].get(), false, vt);
                        if (!v) return nullptr;
                        LCont& ct = L->conts[ci];
                        if (ct.objs) return refuse(".push of an Int or a Str onto a container of objects");
                        if (ct.native) return refuse(".push onto a native array");
                        if (vt == KT::Void || vt == KT::Exact) return refuse(".push of this type");
                        if (ct.elem != KT::Void && ct.elem != vt) return refuse("a push that would change a container's element type");
                        ct.elem = vt; wroteCont(ct); ct.pushed = true;
                        KNode* n = k.node(vt == KT::Str ? KOp::SCPush : vt == KT::Num ? KOp::CNPush : vt == KT::Bool ? KOp::CBPush : vt == KT::Cx ? KOp::CXPush : KOp::CPush);
                        n->lit = ci; n->a = v;
                        t = KT::Void;
                        return n;
                    }
                    if (mn == "pop" && !hash && !na) {
                        LCont& ct = L->conts[ci];
                        if (ct.elem == KT::Void && !ct.objs) return refuse("container " + ct.name + " holds neither a plain Int nor a plain Str yet");
                        if (ct.native || ct.elem == KT::Void || ct.objs) return refuse(".pop of a container of this kind");
                        wroteCont(ct); ct.pushed = ct.alone = true;   // (it takes the Array as a list, as a push does)
                        t = ct.elem;
                        KNode* n = k.node(t == KT::Str ? KOp::SCPop : t == KT::Num ? KOp::CNPop : t == KT::Bool ? KOp::CBPop : t == KT::Cx ? KOp::CXPop : KOp::CPop);
                        n->lit = ci;
                        if (t == KT::Str) n->slot = L->nstr++;
                        return n;
                    }
                    return refuse("method ." + mn + " of a container");
                }
            }
            if (mn == "new" && na == 2 && m->inv->kind == NK::NameTerm && static_cast<NameTerm*>(m->inv.get())->name == "Complex" &&
                static_cast<NameTerm*>(m->inv.get())->ofType.empty() && !static_cast<NameTerm*>(m->inv.get())->defConstraint) {
                if (!L->interp || L->interp->coreNameTaken("Complex") || ownName("Complex")) return refuse("a Complex of the program's own");
                KNode* p[2];
                for (int i = 0; i < 2; i++) {
                    Expr* ae = m->args[(size_t)i].get();
                    if (!ae || ae->kind == NK::Pair) return refuse("Complex.new with a named argument");
                    KT at;
                    p[i] = expr(k, c, ae, false, at);
                    if (!p[i]) return nullptr;
                    p[i] = realPart(k, p[i], at);
                    if (!p[i]) return refuse("Complex.new of this type");
                }
                KNode* n = k.node(KOp::CxMake); n->a = p[0]; n->b = p[1];
                L->usesMethods = true;
                t = KT::Cx;
                return n;
            }
            KT it;
            KNode* inv = expr(k, c, m->inv.get(), false, it);
            if (!inv) return nullptr;
            KNode* n = nullptr;
            if (KNode* f = na ? nullptr : mathOf(k, mn, inv, it, t)) n = f;
            else if (!na && it == KT::Cx && (mn == "re" || mn == "im" || mn == "conj")) {
                n = k.node(mn == "re" ? KOp::CxRe : mn == "im" ? KOp::CxIm : KOp::CxConj); n->a = inv;
                t = mn == "conj" ? KT::Cx : KT::Num;
            }
            else if (mn == "chars" && !na) {
                // the grapheme count (an Int's digits are ASCII)
                if (it == KT::Num || twoWords(it) || !(inv = asStr(k, inv, it)))
                    return refuse(".chars of something neither an Int nor a Str");
                n = k.node(KOp::Chars); n->a = inv; t = KT::Int;
            }
            else if (mn == "sign" && !na && it == KT::Int) { n = k.node(KOp::Sign); n->a = inv; t = KT::Int; }
            else if (mn == "is-prime" && !na && it == KT::Int) { n = k.node(KOp::IsPrime); n->a = inv; t = KT::Bool; }
            else if (mn == "Str" && !na && (it == KT::Int || it == KT::Num || it == KT::Str || twoWords(it) ||
                                             it == KT::Bool)) {
                n = asStr(k, inv, it); t = KT::Str;
            }
            else if (mn == "Num" && !na && (it == KT::Int || it == KT::Num)) {
                n = asNum(k, inv, it); t = KT::Num;
            }
            else if (mn == "Int" && !na && it == KT::Int) { n = inv; t = KT::Int; }
            else if (!na && it == KT::Num && mn == "Int") { n = k.node(KOp::NWhole); n->a = inv; n->lit = 't'; t = KT::Int; }
            else if (mn == "rand" && !na && (it == KT::Num || it == KT::Int)) {
                n = k.node(KOp::NRand); n->a = asNum(k, inv, it); t = KT::Num;
                L->draws++;
            }
            else if ((mn == "numerator" || mn == "denominator") && !na && (it == KT::Exact || it == KT::Int)) {
                n = k.node(mn == "numerator" ? KOp::XNumer : KOp::XDenom); n->a = asExact(k, inv, it); t = KT::Int;
            }
            else if (mn == "ord" && !na && it == KT::Str) { n = k.node(KOp::Ord); n->a = inv; t = KT::Int; }
            else if ((mn == "uc" || mn == "lc") && !na && it == KT::Str) {
                n = k.node(mn == "uc" ? KOp::Uc : KOp::Lc); n->a = inv; n->slot = L->nstr++; t = KT::Str;
            }
            else if (mn == "substr" && (na == 1 || na == 2) && it == KT::Str) {
                // `.substr(FROM)` / `.substr(FROM, CHARS)` with Int arguments
                KNode* ab[2] = {nullptr, nullptr};
                for (size_t i = 0; i < na; i++) {
                    Expr* ae = m->args[i].get();
                    if (!ae || ae->kind == NK::Pair) return refuse(".substr with a named argument");
                    KT at;
                    if (!(ab[i] = expr(k, c, ae, false, at))) return nullptr;
                    if (at != KT::Int) return refuse(".substr with a non-Int argument");
                }
                n = k.node(KOp::Substr); n->a = inv; n->b = ab[0]; n->c = ab[1]; n->slot = L->nstr++;
                t = KT::Str;
            }
            else return refuse("method ." + mn + " of this kind");
            L->usesMethods = true;
            return n;
        }
        case NK::Call: {
            auto* call = static_cast<Call*>(e);
            if (call->callee || call->name.empty() || call->dotAmp) return refuse("a call of this form");
            // (`$n gcd 12` where the program has its own multi `infix:<gcd>`: subCall)
            if (callSpecialName(call) && !(L && !L->sub && call->args.size() == 2 && call->name.compare(0, 7, "infix:<") == 0))
                return refuse("a call of this form");
            if (call->args.size() > (size_t)kMaxParams) return refuse("a call with many arguments");
            if (changedLater(call->args)) return refuse("an argument a later one changes");
            // resolved where the generic path resolves it: a routine's own
            // scope outward, or a loop's from where it runs
            const Callable* home = c ? c : !L ? nullptr : L->bodies.empty() ? L->sub : L->bodies.back();
            Env* scope = home ? (home->closure ? home->closure.get() : global) : L ? L->env : nullptr;
            if (!scope) return refuse("a call with nowhere to resolve it");
            const std::string key = "&" + call->name;
            Value* f = scope->find(key);
            if (!f && L && !L->sub && call->args.size() == 1 && call->args[0] && call->args[0]->kind != NK::Pair) {   // `sqrt($x)`: the built-in
                static constexpr const char* kMath[] = {"abs", "sqrt", "sin", "cos", "tan", "exp", "log", "cis", "floor", "ceiling",
                                                        "round", "truncate", "asin", "acos", "atan", "sinh", "cosh", "tanh"};
                if (std::any_of(std::begin(kMath), std::end(kMath), [&](const char* m) { return call->name == m; })) {
                    if (!L->interp || L->interp->builtinWrapped(call->name)) return refuse("a wrapped built-in: " + call->name);
                    KT at;
                    KNode* a = expr(k, c, call->args[0].get(), false, at);
                    if (!a) return nullptr;
                    if (KNode* n = mathOf(k, call->name, a, at, t)) { L->usesMethods = true; L->builtins.push_back(call->name); return n; }
                }
            }
            if (!f || f->t != VT::Code || !f->code()) { resolveFailed = true; return refuse("a call to " + call->name); }
            Callable& callee = *f->code();
            const bool sink = std::exchange(sinkCall, false);
            const bool inLoop = L && !L->sub;
            const bool multi = callee.ci().isMultiDispatcher;
            // In place first for a multi (its candidates are small, and take any
            // types): one that calls itself is a kernel of its own, or none.
            if (inLoop && multi) {
                const Held held(*L);
                const std::string why = L->why;
                if (KNode* n = subCall(k, c, call, *f, sink, t)) return n;
                if (callSpecialName(call) || L->again) return nullptr;
                held.back(*L);
                L->why = why;
            }
            if (callSpecialName(call)) return refuse("a call of this form");
            bool ints = multi || (int)call->args.size() == (callee.ci().params ? (int)callee.ci().params->size() : -1);
            for (auto& a : call->args) ints = ints && a && a->kind != NK::Pair;
            IKernel* ck = nullptr;
            if (ints) {
                LoopCx* saved = L;   // the callee is compiled on its own
                L = nullptr;
                ints = compileSub(callee, ck) && ck->nparams == (int)call->args.size();
                L = saved;
            }
            KNode** kids = k.list(call->args.size() ? call->args.size() : 1);
            if (ints) {
                std::optional<Held> held;
                if (L) held.emplace(*L);
                for (size_t i = 0; ints && i < call->args.size(); i++) {
                    KT at;
                    kids[i] = expr(k, c, call->args[i].get(), false, at);
                    ints = kids[i] && at == KT::Int;
                }
                if (!ints && (!inLoop || multi || L->again)) return nullptr;
                if (!ints) { held->back(*L); L->why.clear(); }
            }
            if (!ints) {   // (…or with arguments that are no Ints)
                if (inLoop && !multi && inlShape(callee, call->args.size(), true)) return subCall(k, c, call, *f, sink, t);
                resolveFailed = true;
                return refuse("a call to " + call->name + ", which is no kernel");
            }
            if (inLoop) calledAs(k, key, &callee);
            else {
                k.scope = scope;
                bool known = false;
                for (auto& kc : k.calls) known = known || kc.first == key;
                if (!known) k.calls.push_back({key, &callee});
            }
            KNode* n = k.node(KOp::Call);
            n->callee = ck; n->kids = kids; n->nargs = (uint8_t)call->args.size();
            bool seen = false;
            for (auto* x : k.callees) if (x == ck) seen = true;
            if (!seen) {
                k.callees.push_back(ck);
                k.calleeOwners.push_back(&callee);
                if (ck != &k) k.keepAlive.push_back(*f);
            }
            t = KT::Int;
            return n;
        }
        case NK::NqpOp: return nqpOp(k, c, static_cast<NqpOp*>(e), t);
        default:
            return refuse("an expression of this kind");
    }
}

// The nqp:: ops a kernel has: those over full-width ints and a str whose
// answer is one node's here (an int past 64 bits bails, where the op wraps).
KNode* Compiler::nqpOp(IKernel& k, const Callable* c, NqpOp* q, KT& t) {
    using O = NqpOpc;
    if (!L || L->sub) return refuse("an nqp:: op in a sub");
    if (q->args.size() != (q->op == O::Chars ? 1u : 2u)) return refuse("an nqp:: op of this form");
    Expr* a0 = q->args[0].get();
    Expr* a1 = q->args.size() > 1 ? q->args[1].get() : nullptr;
    if (q->op == O::While || q->op == O::Until) {
        KT ct, bt;
        KNode* cn = cexpr(k, c, a0, ct);
        if (!cn) return nullptr;
        if (ct == KT::Str || ct == KT::Void) return refuse("a Str as a condition");
        if (q->op == O::Until) { KNode* nn = k.node(KOp::Not); nn->a = cn; cn = nn; }
        KNode* body = expr(k, c, a1, false, bt);
        if (!body) return nullptr;
        if (bt == KT::Str) return refuse("a string in sink context");
        KNode* n = k.node(KOp::While); n->a = cn; n->c = body;
        t = KT::Void;
        return n;
    }
    if (a1 && changedLater(a0, a1)) return refuse("an operand a later one changes");
    KT t0, t1 = KT::Int;
    KNode* x = expr(k, c, a0, false, t0);
    KNode* y = x && a1 ? expr(k, c, a1, false, t1) : nullptr;
    if (!x || (a1 && !y)) return nullptr;
    t = KT::Int;
    if (q->op == O::Chars || q->op == O::Ordat) {
        if (t0 != KT::Str || t1 != KT::Int) return refuse("an nqp:: string op on something else");
        KNode* n = k.node(KOp::OrdAt); n->a = x; n->b = y;
        return n;
    }
    KOp kop;
    switch (q->op) {
        case O::IseqI: kop = KOp::Eq; break;
        case O::IsneI: kop = KOp::Ne; break;
        case O::IsltI: kop = KOp::Lt; break;
        case O::IsleI: kop = KOp::Le; break;
        case O::IsgtI: kop = KOp::Gt; break;
        case O::IsgeI: kop = KOp::Ge; break;
        case O::AddI: kop = KOp::Add; break;
        case O::SubI: kop = KOp::Sub; break;
        case O::MulI: kop = KOp::Mul; break;
        default: return refuse("an nqp:: op of this kind");
    }
    if (t0 != KT::Int || t1 != KT::Int) return refuse("an nqp:: int op on something else");
    KNode* n = k.node(kop); n->a = x; n->b = y;
    return n;
}

// `f(ARGS)` for a sub that is no integer kernel of its own: its body compiled
// in place, as a method's is, over its parameters alone (inlSafe). A multi is
// the candidate the arguments' types decide, or, for an operator none of whose
// candidates takes them (`multi infix:<gcd>(Rat, Rat)` and two Ints), the
// built-in one. `&f` is found again at each entry (k.calls).
KNode* Compiler::subCall(IKernel& k, const Callable* c, Call* call, const Value& f, bool sink, KT& t) {
    const Interpreter* I = L->interp;
    if (!I || L->threads || I->anyRevSwitch_ || L->selfs.size() >= 8) return refuse("a call to " + call->name + ", which is no kernel");
    Callable* mc = f.code();
    const bool multi = mc->ci().isMultiDispatcher;
    for (auto* b : L->bodies) if (b == mc) return refuse("a sub that calls itself: " + call->name);
    const size_t na = call->args.size();
    const std::string key = "&" + call->name;
    auto called = [&] { calledAs(k, key, f.code()); inlined(f); };
    const std::string& nm = call->name;
    std::vector<KNode*> seq;
    static const VObj nobody{};   // (a sub has no invocant: no class, no attributes)
    KNode* val = nullptr;
    if (multi) {
        for (auto& a : call->args) if (!a || a->kind == NK::Pair || objClass(a.get())) return refuse("an argument of this kind to " + nm);
        Interpreter::MultiTests mt;
        if (na == 2 && nm.size() > 8 && nm.compare(0, 7, "infix:<") == 0 && nm.back() == '>') {
            // (`infix:<×>`'s built-in is `*`: uniOpWritten)
            const std::string op = uniOpFold(nm.substr(7, nm.size() - 8));
            KT ats[2] = {KT::Void, KT::Void};
            KNode* n = binop(k, c, op, op, call->args[0].get(), call->args[1].get(), false, t, ats);
            if (!n) return nullptr;
            if (!pickCand(f, {ats[0], ats[1]}, mt)) return refuse("a multi whose candidate the types do not decide: " + nm);
            for (auto* w : mt.win) if (w) return refuse("a user's operator: " + nm);
            called();
            return n;
        }
        std::vector<LSym> params(na);
        std::vector<KT> ats;
        for (size_t i = 0; i < na; i++) {
            if (!bindArg(k, c, nullptr, call->args[i].get(), false, false, seq, params[i])) return nullptr;
            ats.push_back(params[i].t);
        }
        if (!pickCand(f, ats, mt)) return refuse("a multi whose candidate the types do not decide: " + nm);
        val = multiBodies(k, mt, nobody, params, true, t, sink);
    }
    else {
        static const std::vector<Param> none;
        const std::vector<Param>& ps = mc->ci().params ? *mc->ci().params : none;
        std::vector<int> to;
        std::vector<char> given;
        if (!mapArgs(ps, call->args, to, given)) return refuse("a call to " + nm + " with arguments its signature does not simply take");
        bool anyRw = false;
        for (auto& p : ps) anyRw = anyRw || p.isRw;
        std::vector<LSym> params(ps.size());
        for (size_t i = 0; i < na; i++)
            if (!bindArg(k, c, &ps[(size_t)to[i]], argValue(call->args[i]), sink, anyRw, seq, params[(size_t)to[i]])) return nullptr;
        val = inlBody(k, mc, nobody, std::move(params), given, nullptr, t, sink, seq);
    }
    if (!val) return nullptr;
    called();
    if (t == KT::Void && !sink) return refuse("a call to " + nm + ", which answers no value");
    return seqVal(k, seq, val, t);
}

// `L op R`: arithmetic, a comparison, a string operator, or — in a
// condition — `&&` / `||`. `written` is the name the operator was written
// with, what a user's redefinition of it is looked up by.
KNode* Compiler::binop(IKernel& k, const Callable* c, const std::string& op, const std::string& written,
                       Expr* lhs, Expr* rhs, bool cond, KT& t, KT* argTypes) {
    // (argTypes: the call of a user's multi of this operator, which answers for
    // itself what the program's declaring it means: the operands' types go there)
    KOp kop;
    bool logical = false, compare = false, strop = false;
    if (!opEq(op, "&&") && !opEq(op, "||") && !opEq(op, "and") && !opEq(op, "or") && !opEq(op, "//") &&
        changedLater(lhs, rhs))
        return refuse("an operand a later one changes");
    if (op == "+") kop = KOp::Add;
    else if (op == "-") kop = KOp::Sub;
    else if (op == "*") kop = KOp::Mul;
    else if (op == "/" && L && !L->sub) kop = KOp::NDiv;   // a Num's (two Ints make a Rat)
    else if (op == "**") kop = KOp::Pow;
    else if (op == "min") kop = KOp::Min;
    else if (op == "max") kop = KOp::Max;
    else if (op == "gcd") kop = KOp::Gcd;
    else if (op == "lcm") kop = KOp::Lcm;
    else if (op == "div") kop = KOp::Div;
    // `mod` is `%` over Ints (floored, the divisor's sign) — Rakudo-checked
    // with negatives and past int64; a zero divisor bails either way, and
    // the generic path then throws for `mod` where `%` fails softly.
    // It was missing, so time-parts' loop never became a kernel.
    else if (op == "%" || op == "mod") kop = KOp::Mod;
    else if (op == "%%") { kop = KOp::DivBy; compare = true; }
    // the bitwise ops take two Ints only: the Rat and Num arms below refuse them
    else if (op == "+&") kop = KOp::BAnd;
    else if (op == "+|") kop = KOp::BOr;
    else if (op == "+^") kop = KOp::BXor;
    else if (op == "+<") kop = KOp::Shl;
    else if (op == "+>") kop = KOp::Shr;
    else if (op == "<") { kop = KOp::Lt; compare = true; }
    else if (op == "<=") { kop = KOp::Le; compare = true; }
    else if (op == ">") { kop = KOp::Gt; compare = true; }
    else if (op == ">=") { kop = KOp::Ge; compare = true; }
    else if (op == "==") { kop = KOp::Eq; compare = true; }
    else if (op == "!=") { kop = KOp::Ne; compare = true; }
    else if ((op == "&&" || op == "and") && cond) { kop = KOp::And; logical = true; }
    else if ((op == "||" || op == "or") && cond) { kop = KOp::Or; logical = true; }
    else if (L && op == "~") { kop = KOp::SCat; strop = true; }
    else if (L && op == "eq") { kop = KOp::SEq; compare = strop = true; }
    else if (L && op == "ne") { kop = KOp::SNe; compare = strop = true; }
    else if (L && op == "lt") { kop = KOp::SLt; compare = strop = true; }
    else if (L && op == "le") { kop = KOp::SLe; compare = strop = true; }
    else if (L && op == "gt") { kop = KOp::SGt; compare = strop = true; }
    else if (L && op == "ge") { kop = KOp::SGe; compare = strop = true; }
    else return refuse("operator " + op);
    KT lt, rt;
    KNode* l = logical ? cexpr(k, c, lhs, lt) : expr(k, c, lhs, false, lt);
    KNode* r = l ? (logical ? cexpr(k, c, rhs, rt) : expr(k, c, rhs, false, rt)) : nullptr;
    if (!r) return nullptr;
    if (argTypes) { argTypes[0] = lt; argTypes[1] = rt; }
    bool num = false;
    // a Bool is the Int it numifies to for arithmetic and the numeric
    // comparisons, as on the generic path; `min`/`max` hand an operand
    // back whole, so a Bool there stays the generic path's
    if (!strop && !logical && (lt == KT::Bool || rt == KT::Bool)) {
        if (kop == KOp::Min || kop == KOp::Max) return refuse("min/max of a Bool");
        if (lt == KT::Bool) lt = KT::Int;
        if (rt == KT::Bool) rt = KT::Int;
    }
    if (strop) {
        // two Strs; an Int or Num operand takes its text, as the generic path's does
        l = asStr(k, l, lt); r = asStr(k, r, rt);
        if (!l || !r) return refuse("string operator " + op + " on a non-Str");
    }
    // a condition's && / || take an Int (true when it is not zero) or a Bool
    else if (logical) {
        if (lt == KT::Str || rt == KT::Str || lt == KT::Void || rt == KT::Void)
            return refuse("a Str as a condition");
    }
    else if ((lt == KT::Cx || rt == KT::Cx) && L && !L->sub) {
        KNode* n = cxBinop(k, kop, op, l, lt, r, rt, t);
        if (n && !argTypes) noteOp(written);
        return n;
    }
    // arithmetic and comparison take Ints, or Nums: an Int meeting a
    // Num is converted, as the generic path converts it
    else if (lt == KT::Int && rt == KT::Int && kop != KOp::NDiv) {}
    // exact: an Int or a Rat on either side (two Ints under `/` make a
    // Rat), computed exactly; a Num meeting a Rat literal is the Num lane's below
    else if ((lt == KT::Exact || lt == KT::Int) && (rt == KT::Exact || rt == KT::Int) && L && !L->sub &&
             kHasExact) {
        switch (kop) {
            case KOp::Add: kop = KOp::XAdd; break;
            case KOp::Sub: kop = KOp::XSub; break;
            case KOp::Mul: kop = KOp::XMul; break;
            case KOp::NDiv: kop = KOp::XDiv; break;
            case KOp::Lt: kop = KOp::XLt; break;
            case KOp::Le: kop = KOp::XLe; break;
            case KOp::Gt: kop = KOp::XGt; break;
            case KOp::Ge: kop = KOp::XGe; break;
            case KOp::Eq: kop = KOp::XEq; break;
            case KOp::Ne: kop = KOp::XNe; break;
            default: return refuse("operator " + op + " on a Rat");
        }
        l = asExact(k, l, lt); r = asExact(k, r, rt);
        if (!argTypes) noteOp(written);
        KNode* n = k.node(kop); n->a = l; n->b = r;
        t = compare ? KT::Bool : KT::Exact;
        return n;
    }
    // two Ints under `/` make a Rat; without 128-bit integers there is
    // no exact lane, and the Num lane below would answer a Num
    else if (!kHasExact && lt == KT::Int && rt == KT::Int && kop == KOp::NDiv)
        return refuse("a Rat without 128-bit integers");
    else if ((lt == KT::Num || lt == KT::Int || ratLitBesideNum(l, lt, rt)) &&
             (rt == KT::Num || rt == KT::Int || ratLitBesideNum(r, rt, lt)) && L && !L->sub) {
        switch (kop) {
            case KOp::Add: kop = KOp::NAdd; break;
            case KOp::Sub: kop = KOp::NSub; break;
            case KOp::Mul: kop = KOp::NMul; break;
            case KOp::NDiv: break;
            case KOp::Pow: kop = KOp::NPow; break;
            case KOp::Lt: kop = KOp::NLt; break;
            case KOp::Le: kop = KOp::NLe; break;
            case KOp::Gt: kop = KOp::NGt; break;
            case KOp::Ge: kop = KOp::NGe; break;
            case KOp::Eq: kop = KOp::NEq; break;
            case KOp::Ne: kop = KOp::NNe; break;
            default: return refuse("operator " + op + " on a Num");
        }
        l = asNum(k, l, lt); r = asNum(k, r, rt);
        num = true;
    }
    else return refuse("operator " + op + " on a non-Int");
    if (!argTypes) noteOp(written);
    KNode* n = k.node(kop); n->a = l; n->b = r;
    if (kop == KOp::SCat) { n->slot = L->nstr++; t = KT::Str; }   // the result's temporary
    else t = (compare || logical) ? KT::Bool : num ? KT::Num : KT::Int;
    return n;
}

// …with a Complex on one side or both
KNode* Compiler::cxBinop(IKernel& k, KOp kop, const std::string& op, KNode* l, KT lt, KNode* r, KT rt, KT& t) {
    if ((lt != KT::Cx && !realOperand(l, lt)) || (rt != KT::Cx && !realOperand(r, rt))) return refuse("operator " + op + " on a Complex and this type");
    const bool real = rt != KT::Cx, realLeft = lt != KT::Cx;
    KNode* n = nullptr;
    t = KT::Cx;
    switch (kop) {
        case KOp::Add: case KOp::Mul:
            n = k.node(kop == KOp::Add ? (real || realLeft ? KOp::CxAddR : KOp::CxAdd) : real || realLeft ? KOp::CxMulR : KOp::CxMul);
            if (realLeft) { std::swap(l, r); std::swap(lt, rt); }   // (both have run before either is used, so their order shows only in `slot`)
            n->slot = realLeft;
            break;
        case KOp::Sub: n = k.node(real ? KOp::CxSubR : realLeft ? KOp::CxRSub : KOp::CxSub); break;
        case KOp::NDiv: n = k.node(real ? KOp::CxDivR : KOp::CxDiv); if (realLeft) { l = asCx(k, l, lt); lt = KT::Cx; } break;
        case KOp::Pow:
            if (realLeft) return refuse("a Real to a Complex power");
            n = k.node(real ? KOp::CxPowR : KOp::CxPow);
            break;
        case KOp::Eq: case KOp::Ne:
            n = k.node(kop == KOp::Eq ? KOp::CxEq : KOp::CxNe);
            l = asCx(k, l, lt); r = asCx(k, r, rt); lt = rt = KT::Cx;
            t = KT::Bool;
            break;
        default: return refuse("operator " + op + " on a Complex");
    }
    n->a = lt == KT::Cx ? l : asNum(k, l, lt);
    n->b = rt == KT::Cx ? r : asNum(k, r, rt);
    return n;
}

// Whether the program has a name of its own for a built-in term, sub or type
bool Compiler::ownName(const std::string& name) const {
    const Env* const bs = L->bodies.empty() ? nullptr : L->bodies.back()->closure.get();
    Env* const from = const_cast<Env*>(bs ? bs : L->env);
    Env* owner = nullptr;
    if (!from) return true;
    for (auto& sc : L->scopes) for (auto& sy : sc) if (sy.name == name) return true;
    return from->findRaw(name, &owner) || from->findRaw("&" + name, &owner);
}

// The function `name` of one number, as a method or as the built-in sub; null
// (with nothing refused) when the kernel has none for this type.
KNode* Compiler::mathOf(IKernel& k, const std::string& mn, KNode* a, KT at, KT& t) {
    static const struct { const char* name; double (*fn)(double); } kReal[] = {
        {"sin", [](double x) { return std::sin(x); }}, {"cos", [](double x) { return std::cos(x); }},
        {"tan", [](double x) { return std::tan(x); }}, {"exp", [](double x) { return std::exp(x); }},
        {"atan", [](double x) { return std::atan(x); }}, {"sinh", [](double x) { return std::sinh(x); }},
        {"cosh", [](double x) { return std::cosh(x); }}, {"tanh", [](double x) { return std::tanh(x); }},
        {"log", [](double x) { return std::log(x); }}, {"asin", [](double x) { return std::asin(x); }},
        {"acos", [](double x) { return std::acos(x); }}};
    auto one = [&](KOp op, KNode* x, KT rt) { KNode* n = k.node(op); n->a = x; t = rt; return n; };
    if (at == KT::Cx) {
        if (mn == "abs") return one(KOp::CxAbs, a, KT::Num);
        if (Cx (*f)(Cx) = cxFuncOf(mn.c_str())) { KNode* n = one(KOp::CxFn, a, KT::Cx); n->cf = f; return n; }
        return nullptr;
    }
    const bool whole = mn == "floor" || mn == "ceiling" || mn == "round" || mn == "truncate";
    if (at == KT::Int) {
        if (mn == "abs") return one(KOp::Abs, a, KT::Int);
        if (whole) { t = KT::Int; return a; }
    }
    if (at != KT::Num && at != KT::Int) return nullptr;
    if (at == KT::Num && mn == "abs") return one(KOp::NAbs, a, KT::Num);
    if (at == KT::Num && whole) {
        KNode* n = one(KOp::NWhole, a, KT::Int);
        n->lit = mn == "floor" ? 'f' : mn == "ceiling" ? 'c' : mn == "round" ? 'r' : 't';
        return n;
    }
    // (an Int's square root is a Num, as Int.sqrt answers)
    if (mn == "sqrt") return one(KOp::NSqrt, asNum(k, a, at), KT::Num);
    if (mn == "cis") return one(KOp::CxCis, asNum(k, a, at), KT::Cx);
    for (auto& f : kReal)
        if (mn == f.name) { KNode* n = one(KOp::NFn, asNum(k, a, at), KT::Num); n->nf = f.fn; n->slot = mn == "log"; return n; }
    return nullptr;
}

// An operand a chain may read twice: reading it again changes nothing and
// answers the same — a literal, a variable, an element, or arithmetic of these.
static bool rereadable(const Expr* e) {
    if (!e) return false;
    switch (e->kind) {
        case NK::IntLit: case NK::NumLit: case NK::StrLit: case NK::BoolLit: return true;
        case NK::VarExpr: return !static_cast<const VarExpr*>(e)->declare;
        case NK::Index: {
            auto* x = static_cast<const Index*>(e);
            return rereadable(x->base.get()) && rereadable(x->index.get());
        }
        case NK::Unary: {
            auto* u = static_cast<const Unary*>(e);
            return u->op != "++" && u->op != "--" && rereadable(u->operand.get());
        }
        case NK::Binary: {
            auto* b = static_cast<const Binary*>(e);
            return rereadable(b->lhs.get()) && rereadable(b->rhs.get());
        }
        default: return false;
    }
}

// `A op B op C …`: `A op B && B op C && …`, False at the first link that
// fails without evaluating what follows it. The generic path evaluates each
// operand once; here an inner operand is evaluated by both its links, so it
// must be one that reading again cannot tell apart (rereadable).
KNode* Compiler::chain(IKernel& k, const Callable* c, ChainExpr* ch, KT& t) {
    const size_t nops = ch->ops.size();
    if (nops == 0 || ch->operands.size() != nops + 1) return refuse("a chain of this form");
    for (size_t i = 1; i < nops; i++)
        if (!rereadable(ch->operands[i].get())) return refuse("a chain whose inner operand is not a plain read");
    KNode* acc = nullptr;
    for (size_t i = 0; i < nops; i++) {
        KT lt;
        KNode* link = binop(k, c, ch->ops[i], ch->ops[i], ch->operands[i].get(), ch->operands[i + 1].get(), false, lt);
        if (!link) return nullptr;
        if (lt != KT::Bool) return refuse("a chain of operator " + ch->ops[i]);
        if (acc) { KNode* a = k.node(KOp::And); a->a = acc; a->b = link; link = a; }
        acc = link;
    }
    t = KT::Bool;
    return acc;
}

// A statement list. `tail`: its value is the routine's (the last statement
// produces it); otherwise every value is discarded.
KNode* Compiler::stmts(IKernel& k, const Callable& c, const std::vector<StmtPtr>& ss, bool tail) {
    if (ss.empty()) return nullptr;
    KNode** kids = k.list(ss.size());
    for (size_t i = 0; i < ss.size(); i++) {
        kids[i] = stmt(k, c, ss[i].get(), tail && i + 1 == ss.size());
        if (!kids[i]) return nullptr;
    }
    if (ss.size() == 1) return kids[0];
    KNode* n = k.node(KOp::Seq); n->kids = kids; n->nargs = (uint8_t)std::min<size_t>(ss.size(), 255);
    return ss.size() > 255 ? nullptr : n;
}

KNode* Compiler::stmt(IKernel& k, const Callable& c, Stmt* s, bool tail) {
    if (!s || !s->label.empty()) return nullptr;
    KT t;
    switch (s->kind) {
        case NK::ExprStmt: {
            // a non-tail expression statement is pure, so it would compute a
            // value nobody reads; leave such a body to the generic path
            if (!tail) return nullptr;
            KNode* n = expr(k, &c, static_cast<ExprStmt*>(s)->e.get(), false, t);
            return n && t == KT::Int ? n : nullptr;
        }
        case NK::ReturnStmt: {
            auto* r = static_cast<ReturnStmt*>(s);
            if (r->isRw || !r->value) return nullptr;
            KNode* v = expr(k, &c, r->value.get(), false, t);
            if (!v || t != KT::Int) return nullptr;
            KNode* n = k.node(KOp::Ret); n->a = v;
            return n;
        }
        case NK::IfStmt: {
            auto* is = static_cast<IfStmt*>(s);
            if (!is->thenVar.empty() || !is->elseVar.empty() || !is->elseParams.empty() ||
                is->branches.empty())
                return nullptr;
            for (auto& bv : is->branchVars) if (!bv.empty()) return nullptr;
            for (auto& bp : is->branchParams) if (!bp.empty()) return nullptr;
            // in value position every path must produce a value
            if (tail && !is->elseBlock) return nullptr;
            if (is->isUnless && is->branches.size() > 1) return nullptr;
            if (is->elseBlock && !is->elseBlock->label.empty()) return nullptr;
            for (auto& br : is->branches) if (!br.second || !br.second->label.empty()) return nullptr;
            std::vector<KNode*> conds; std::vector<int> truth; bool elseLive = true;
            if (!ifConds(k, &c, is, conds, truth, elseLive)) return nullptr;
            KNode* elseN = nullptr;
            if (is->elseBlock && elseLive && !(elseN = stmts(k, c, is->elseBlock->stmts, tail))) return nullptr;
            // build the elsif chain from the back
            for (size_t bi = conds.size(); bi-- > 0;) {
                const int v = truth[bi];
                if (v == 0) continue;
                KNode* body = stmts(k, c, is->branches[bi].second->stmts, tail);
                if (!body) return nullptr;
                if (v == 1) { elseN = body; continue; }
                KNode* n = k.node(KOp::If); n->a = conds[bi]; n->b = body; n->c = elseN;
                elseN = n;
            }
            if (!elseN) { elseN = k.node(KOp::Lit); elseN->lit = 0; }   // (only out of value position: see above)
            return elseN;
        }
        default:
            return nullptr;
    }
}

// --- loop kernels: statements ------------------------------------------------

// A block's statements, in a scope of their own when `ownScope` (a statement
// modifier's body declares into the enclosing one, and is refused a `my`).
KNode* Compiler::lbody(IKernel& k, Block* b, bool ownScope) {
    if (!b) return refuse("a loop with no body");
    if (!b->phaser.empty() || b->isCatch || !b->label.empty()) return refuse("a phaser, CATCH or label");
    if (ownScope) L->scopes.emplace_back();
    KNode* n = lstmts(k, b->stmts);
    if (ownScope) L->scopes.pop_back();
    return n;
}

KNode* Compiler::lstmts(IKernel& k, const std::vector<StmtPtr>& ss) {
    if (ss.empty()) { KNode* n = k.node(KOp::Lit); n->lit = 0; return n; }
    struct Now { const std::vector<StmtPtr>*& p; const std::vector<StmtPtr>* s; ~Now() { p = s; } } now{L->stmtsNow, L->stmtsNow};
    L->stmtsNow = &ss;
    if (ss.size() > 255) return refuse("a body of more than 255 statements");
    KNode** kids = k.list(ss.size());
    for (size_t i = 0; i < ss.size(); i++) {
        kids[i] = lstmt(k, ss[i].get());
        if (!kids[i]) return nullptr;
    }
    if (ss.size() == 1) return kids[0];
    KNode* n = k.node(KOp::Seq); n->kids = kids; n->nargs = (uint8_t)ss.size();
    return n;
}

// SPEED-PLAN S3a: stage `i` of a chain and every one after it, the element in
// slot `cur`. A `.map` sets a slot of its own to its block's value, an Int; a
// `.grep` is the test the rest runs under; past the last stage, the consumer
// statement (ChainPlan::consumer) takes the element as `$__chain_v`. A stage's
// expression is its own, compiled with its argument bound to `cur`: by its
// name in a scope of its own, or as the slot a `*` reads.
KNode* Compiler::lchain(IKernel& k, const ChainPlan& p, size_t i, int cur) {
    if (i == p.stages.size()) {
        L->scopes.push_back({{"$__chain_v", KT::Int, cur, true}});
        KNode* n = lstmt(k, p.consumer->stmts[0].get());
        L->scopes.pop_back();
        return n;
    }
    const ChainStage& st = p.stages[i];
    L->scopes.push_back({{st.param, KT::Int, cur, true}});
    const int was = L->whatever;
    L->whatever = st.param.empty() ? cur : -1;
    KT t = KT::Void;
    KNode* e = st.grep ? cexpr(k, nullptr, st.expr, t) : expr(k, nullptr, st.expr, false, t);
    L->whatever = was;
    L->scopes.pop_back();
    if (!e) return nullptr;
    if (st.grep) {
        if (t != KT::Bool && t != KT::Int) return refuse("a `.grep` test that is not a number or a Bool");
        KNode* rest = lchain(k, p, i + 1, cur);
        if (!rest) return nullptr;
        KNode* n = k.node(KOp::If); n->a = e; n->b = rest;
        return n;
    }
    if (t != KT::Int) return refuse("a `.map` whose value is not an Int");
    const int ns = L->nint++;
    KNode* set = k.node(KOp::Set); set->slot = ns; set->a = e;
    KNode* rest = lchain(k, p, i + 1, ns);
    if (!rest) return nullptr;
    KNode* n = k.node(KOp::Seq); n->kids = k.list(2); n->kids[0] = set; n->kids[1] = rest; n->nargs = 2;
    return n;
}

// An integer Range a nested `for` walks: `A .. B` (either end open) or `^N`.
// (An endpoint that is a Whatever, a Str or a Date makes some other kind of
// list; the kernel's endpoints are Ints by their types.)
// Its ends are integers whatever they hold, so the loop is the counted walk
// the generic path makes over such a Range.
KNode* Compiler::lrange(IKernel& k, Expr* e, KNode*& hi) {
    if (!e) return nullptr;
    KT lt, ht;
    if (e->kind == NK::Unary) {
        auto* u = static_cast<Unary*>(e);
        if (u->op != "^" || u->postfix) return refuse("a nested `for` over this list");
        KNode* n = expr(k, nullptr, u->operand.get(), false, ht);
        if (!n || ht != KT::Int) return refuse("a nested `for` over a non-Int range");
        KNode* one = k.node(KOp::Lit); one->lit = 1;
        hi = k.node(KOp::Sub); hi->a = n; hi->b = one;
        KNode* lo = k.node(KOp::Lit); lo->lit = 0;
        return lo;
    }
    if (e->kind != NK::Range) return refuse("a nested `for` over this list");
    auto* r = static_cast<RangeExpr*>(e);
    const bool exLo = r->exFrom, exHi = r->exTo;
    KNode* lo = expr(k, nullptr, r->from.get(), false, lt);
    hi = lo ? expr(k, nullptr, r->to.get(), false, ht) : nullptr;
    if (!hi || lt != KT::Int || ht != KT::Int) return refuse("a nested `for` over a non-Int range");
    if (exLo) { KNode* one = k.node(KOp::Lit); one->lit = 1; KNode* n = k.node(KOp::Add); n->a = lo; n->b = one; lo = n; }
    if (exHi) { KNode* one = k.node(KOp::Lit); one->lit = 1; KNode* n = k.node(KOp::Sub); n->a = hi; n->b = one; hi = n; }
    return lo;
}

KNode* Compiler::lstmt(IKernel& k, Stmt* s) {
    if (!s) return refuse("an empty statement");
    struct Reads { std::vector<int>& r; std::vector<int> was; ~Reads() { r = std::move(was); } } reads{L->readNow, std::exchange(L->readNow, {})};
    if (!s->label.empty()) return refuse("a label");
    KT t;
    switch (s->kind) {
        case NK::EmptyStmt: { KNode* n = k.node(KOp::Lit); n->lit = 0; return n; }
        case NK::ExprStmt: {
            Expr* se = static_cast<ExprStmt*>(s)->e.get();
            // `$p.add(1);` answering an object nobody takes — unless its class
            // has a `sink`, which a statement's value is given
            if (ClassInfo* sc = se && se->kind == NK::MethodCall && !L->sub ? objClass(se) : nullptr) {
                Callable* mc = nullptr;
                if (objMethod(sc, "sink", 0, mc) || sc->findMethodForCall("sink"))
                    return refuse("an object in sink context, of a class with a `sink`");
                VObj drop;
                return objExpr(k, nullptr, se, drop);
            }
            sinkCall = se && (se->kind == NK::Call || se->kind == NK::MethodCall);
            KNode* n = expr(k, nullptr, se, false, t);
            sinkCall = false;
            if (n && t == KT::Str) return refuse("a string in sink context");
            return n;
        }
        case NK::Block: return lbody(k, static_cast<Block*>(s), true);
        case NK::IfStmt: return lif(k, static_cast<IfStmt*>(s), false);
        case NK::ForStmt: {
            auto* fs = static_cast<ForStmt*>(s);
            // (`-> int $j` holds its Int as `-> $j` does: countedForParam)
            const Param* cp = countedForParam(fs);
            if (fs->asExpr || fs->destructure || fs->rwVars || (!fs->params.empty() && !cp) || fs->emptyPointy ||
                fs->hyper || fs->vars.size() > 1)
                return refuse("a nested `for` of this shape");
            for (auto tr : fs->varTraits) if (tr) return refuse("a nested `for` with an `is rw` / `is raw` variable");
            KNode* hi = nullptr;
            KNode* lo = lrange(k, fs->list.get(), hi);
            if (!lo) return nullptr;
            const std::string var = cp ? cp->name : fs->vars.empty() ? "$_" : fs->vars[0];
            const int slot = L->nint++;
            L->scopes.push_back({{var, KT::Int, slot, true}});
            L->loops++;
            const bool sv = L->inModifier;
            const int sg = L->givens;
            L->inModifier = sv || fs->modifier;   // `STMT for …` declares into the enclosing scope
            L->givens = 0;                        // (a `when` in here would end the loop's pass)
            KNode* body = lbody(k, fs->body.get(), false);
            L->inModifier = sv;
            L->givens = sg;
            L->loops--;
            L->scopes.pop_back();
            if (!body) return nullptr;
            KNode* n = k.node(KOp::For); n->slot = slot; n->a = lo; n->b = hi; n->c = body;
            return n;
        }
        case NK::GivenStmt: {
            // `given X { … }` with a plain topic: `$_` is X, read-only (a
            // value, not a container), for the block
            auto* g = static_cast<GivenStmt*>(s);
            if (!g->var.empty() || !g->params.empty() || !g->elseParams.empty() || g->modifier ||
                g->defGuard != 0 || g->hasElse || g->elseBody)
                return refuse("a `given` of this shape");
            KT tt;
            KNode* tn = expr(k, nullptr, g->topic.get(), false, tt);
            if (!tn) return nullptr;
            if (tt != KT::Int && tt != KT::Str) return refuse("a `given` of a Bool");
            const int slot = tt == KT::Str ? L->nstr++ : L->nint++;
            L->scopes.push_back({{"$_", tt, slot, true}});
            L->givens++;
            const std::vector<StmtPtr>* sgb = L->givenBody;
            L->givenBody = &g->body->stmts;
            KNode* body = lbody(k, g->body.get(), false);
            L->givenBody = sgb;
            L->givens--;
            L->scopes.pop_back();
            if (!body) return nullptr;
            KNode* n = k.node(tt == KT::Str ? KOp::SGiven : KOp::Given);
            n->slot = slot; n->a = tn; n->c = body;
            return n;
        }
        case NK::WhenStmt: {
            // `$_ ~~ X` over a plain topic: an Int matches by `==`, a Str by
            // `eq`, and a Bool (`when $_ > 5`) is the answer itself
            auto* w = static_cast<WhenStmt*>(s);
            if (L->givens == 0) return refuse("a `when` outside a `given`");
            if (L->stmtsNow != L->givenBody) return refuse("a `when` in a block inside a `given`");
            KNode* cn;
            if (w->isDefault || !w->cond) { cn = k.node(KOp::Lit); cn->lit = 1; }
            else {
                const LSym* topic = lookup("$_");
                KT ct;
                KNode* x = expr(k, nullptr, w->cond.get(), true, ct);
                if (!x) return nullptr;
                if (ct == KT::Bool) cn = x;
                else if (topic && ct == topic->t && (ct == KT::Int || ct == KT::Str)) {
                    KNode* tv = k.node(ct == KT::Str ? KOp::SVar : KOp::Param);
                    tv->slot = topic->slot;
                    cn = k.node(ct == KT::Str ? KOp::SEq : KOp::Eq);
                    cn->a = tv; cn->b = x;
                }
                else return refuse("a `when` that would smartmatch across types");
            }
            KNode* body = lbody(k, w->body.get(), true);
            if (!body) return nullptr;
            KNode* n = k.node(KOp::When); n->a = cn; n->c = body;
            return n;
        }
        case NK::WhileStmt: {
            auto* w = static_cast<WhileStmt*>(s);
            if (w->asExpr || !w->var.empty() || !w->params.empty() || !w->label.empty())
                return refuse("a `while` of this shape");
            KT ct;
            KNode* cn = cexpr(k, nullptr, w->cond.get(), ct);
            if (!cn) return nullptr;
            if (ct == KT::Str || ct == KT::Void) return refuse("a Str as a condition");
            if (w->isUntil) { KNode* nn = k.node(KOp::Not); nn->a = cn; cn = nn; }
            L->loops++;
            const int sg = L->givens;
            L->givens = 0;
            // `STMT while COND` declares into the enclosing scope: no `my` there
            const bool sm = L->inModifier;
            L->inModifier = sm || w->modifier;
            KNode* body = lbody(k, w->body.get(), !w->modifier);
            L->inModifier = sm;
            L->givens = sg;
            L->loops--;
            if (!body) return nullptr;
            KNode* n = k.node(KOp::While); n->a = cn; n->c = body;
            return n;
        }
        case NK::RepeatStmt: {
            auto* r = static_cast<RepeatStmt*>(s);
            if (!r->var.empty() || !r->label.empty() || !r->cond) return refuse("a `repeat` of this shape");
            KT ct;
            KNode* cn = cexpr(k, nullptr, r->cond.get(), ct);
            if (!cn) return nullptr;
            if (ct == KT::Str || ct == KT::Void) return refuse("a Str as a condition");
            if (r->isUntil) { KNode* nn = k.node(KOp::Not); nn->a = cn; cn = nn; }
            L->loops++;
            const int sg = L->givens;
            L->givens = 0;
            KNode* body = lbody(k, r->body.get(), true);
            L->givens = sg;
            L->loops--;
            if (!body) return nullptr;
            KNode* n = k.node(KOp::Repeat); n->a = cn; n->c = body;
            return n;
        }
        case NK::ReturnStmt: {
            auto* r = static_cast<ReturnStmt*>(s);
            if (!L->sub && !L->rets.empty() && L->rets.back() && r->value && !r->isRw) return inlRet(k, r->value.get(), true);
            // A loop's own `return`: the kernel ends there, as at a `last` of
            // every loop it is in, its variables are written back, and the
            // statement itself then runs the ordinary way (tryLoopKernel) — so
            // its value may be anything, but may name nothing the kernel keeps
            // to itself (a loop variable, a `my` of the body, a topic).
            if (!L->sub && L->rets.empty()) {
                if (r->isRw) return refuse("a `return` of this form");
                if (L->givens || lookup("$_")) return refuse("a `return` under a topic of the loop's own");
                std::set<std::string> names;
                collectMentionedE(r->value.get(), names);
                for (auto& nm : names) if (lookup(nm)) return refuse("a `return` naming a variable of the loop's own");
                if (L->exitSlot < 0) L->exitSlot = L->nint++;
                L->exits.push_back(s);
                KNode* which = k.node(KOp::Lit); which->lit = (int64_t)L->exits.size();
                KNode* note = k.node(KOp::Set); note->slot = L->exitSlot; note->a = which;
                KNode* n = k.node(KOp::Ret); n->a = note;
                return n;
            }
            if (!L->sub) return refuse("a `return`");
            if (r->isRw || !r->value) return refuse("a `return` of this form");
            KNode* v = expr(k, nullptr, r->value.get(), false, t);
            if (!v || t != KT::Int) return refuse("a `return` of a non-Int");
            KNode* n = k.node(KOp::Ret); n->a = v;
            return n;
        }
        case NK::LastStmt:
            if (!static_cast<LastStmt*>(s)->target.empty()) return refuse("a labelled `last`");
            return k.node(KOp::Last);
        case NK::NextStmt:
            if (!static_cast<NextStmt*>(s)->target.empty()) return refuse("a labelled `next`");
            return k.node(KOp::Next);
        default:
            return refuse("a statement of this kind");
    }
}

// An `if` / `elsif` / `else` / `unless`; in `tail` position (a sub's last
// statement) every branch must end in a value, so there must be an `else`.
KNode* Compiler::lif(IKernel& k, IfStmt* is, bool tail) {
    if (!is->thenVar.empty() || !is->elseVar.empty() || !is->elseParams.empty() || is->branches.empty())
        return refuse("an `if` with a binder");
    for (auto& bv : is->branchVars) if (!bv.empty()) return refuse("an `elsif` with a binder");
    for (auto& bp : is->branchParams) if (!bp.empty()) return refuse("an `if` with a binder");
    if (is->isUnless && is->branches.size() > 1) return refuse("`unless` with `elsif`");
    if (tail && (!is->elseBlock || is->modifier)) return refuse("an `if` with no `else` as a sub's value");
    auto branch = [&](Block* b) -> KNode* {
        if (!tail) return lbody(k, b, !is->modifier);
        if (!b || !b->phaser.empty() || b->isCatch || !b->label.empty()) return refuse("a phaser, CATCH or label");
        L->scopes.emplace_back();
        KNode* n = !L->rets.empty() && L->rets.back() ? inlTail(k, b->stmts) : ltail(k, b->stmts);
        L->scopes.pop_back();
        return n;
    };
    const bool sv = L->inModifier;
    L->inModifier = sv || is->modifier;
    std::vector<KNode*> conds; std::vector<int> truth; bool elseLive = true;
    if (!ifConds(k, nullptr, is, conds, truth, elseLive)) return nullptr;
    KNode* elseN = nullptr;
    if (is->elseBlock && elseLive && !(elseN = branch(is->elseBlock.get()))) return nullptr;
    for (size_t bi = conds.size(); bi-- > 0;) {
        if (truth[bi] == 0) continue;
        KNode* body = branch(is->branches[bi].second.get());
        if (!body) return nullptr;
        if (truth[bi] == 1) { elseN = body; continue; }
        KNode* n = k.node(KOp::If); n->a = conds[bi]; n->b = body; n->c = elseN;
        elseN = n;
    }
    L->inModifier = sv;
    if (!elseN) { elseN = k.node(KOp::Lit); elseN->lit = 0; }   // every branch dead (never in value position)
    return elseN;
}

// A sub body compiled as statements: every statement but the last as a
// loop body's are, and the last one gives the routine's value — an Int
// expression, a `return`, or an `if` whose every branch ends in one.
KNode* Compiler::ltail(IKernel& k, const std::vector<StmtPtr>& ss) {
    if (ss.empty()) return refuse("an empty body");
    if (ss.size() > 255) return refuse("a body of more than 255 statements");
    KNode** kids = k.list(ss.size());
    for (size_t i = 0; i + 1 < ss.size(); i++)
        if (!(kids[i] = lstmt(k, ss[i].get()))) return nullptr;
    Stmt* last = ss.back().get();
    KNode* ln = nullptr;
    if (!last || !last->label.empty()) return refuse("a label");
    if (last->kind == NK::ExprStmt) {
        KT t;
        ln = expr(k, nullptr, static_cast<ExprStmt*>(last)->e.get(), false, t);
        if (ln && t != KT::Int) return refuse("a sub whose value is not an Int");
    }
    else if (last->kind == NK::ReturnStmt) ln = lstmt(k, last);
    else if (last->kind == NK::IfStmt) ln = lif(k, static_cast<IfStmt*>(last), true);
    else return refuse("a sub whose last statement gives no Int");
    if (!ln) return nullptr;
    kids[ss.size() - 1] = ln;
    if (ss.size() == 1) return ln;
    KNode* n = k.node(KOp::Seq); n->kids = kids; n->nargs = (uint8_t)ss.size();
    return n;
}

// What a routine must be to have a kernel, from facts fixed when it is
// created: a sub (not a block, method, multi, builtin, native or regex) whose
// signature is plain required `$x` positionals — untyped or `Int`, `is copy`
// or not, no default, other trait or where — with no `-->` but `Int`, no
// placeholders and no `@_`/`%_`. The body's half of the test is the compile
// itself, which accepts no CATCH, phaser or declaration it cannot model, so
// nothing a first call works out is needed here.
// (cand: a multi's candidate, whose literals and `where`s compileMulti asks about)
bool kernelShape(const Callable& c, bool cand = false) {
    if (c.ci().isBlock || c.ci().isMethod || c.ci().builtin || c.cold().isNative || c.ci().isMultiDispatcher ||
        (c.ci().isMultiCandidate && !cand) || c.ci().isProto || c.ci().isWhateverCode || c.ci().isRegexRoutine || c.cold().deprecated || c.ci().isCached ||
        c.ci().testAssertion || !c.ci().hadSig || !c.ci().params || !c.ci().body || c.ci().body->empty() ||
        !c.ci().placeholders.empty() || c.ci().usesArgs || c.ci().implicitArgs || c.cold().hasPrimed ||
        c.ci().retLiteral || c.ci().retRw || c.ci().params->size() > (size_t)kMaxParams)
        return false;
    // `--> Int` / `--> Int:D`: every value a kernel returns is a defined Int —
    // and `--> int`, whose value the generic path hands back as a plain Int too
    if (!c.cold().retType.empty() &&
        (retTypeCoerces(c.cold().retType) || retTypeSmiley(c.cold().retType) == 'U' ||
         !(retTypeName(c.cold().retType) == "Int" || nativeIntTypeName(retTypeName(c.cold().retType)))))
        return false;
    // …and an `Int` / `Int:D` parameter is one a plain Int binds to as it is
    // (any other argument keeps the call path, and its type check). An `int`
    // one is too: overflow bails, as it does everywhere in a kernel, and the
    // generic path then does the 64-bit wrap a native int does.
    for (auto& p : *c.ci().params)
        if (p.sigil != '$' || p.named || p.slurpy || p.optional || p.invocant ||
            p.isRw || p.isRaw || p.defaultVal || p.subSig || ((p.litVal || p.whereExpr || p.hadWhere) && !cand) ||
            (p.hadWhere && !p.whereExpr) || p.defConstraint == 2 || p.coerce || p.typeCapture || p.codeSig ||
            !p.captureName.empty() ||
            !(p.type.empty() || p.type == "Int" || nativeIntTypeName(p.type) || (cand && candTakes(p.type, KT::Int))) ||
            (p.name.size() < 2 && !cand) || (p.name.size() > 2 && (p.name[1] == '!' || p.name[1] == '.')))
            return false;
    return true;
}

// …and a multi: candidates of one number of `$` parameters each, and at most a
// proto that only hands on (whose own signature multiPickByShape looks at)
bool multiShape(const Callable& c) {
    if (c.ci().isMethod || !c.ci().isMultiDispatcher || c.ci().builtin || c.cold().candidates.empty()) return false;
    size_t np = 0;
    bool any = false;
    for (auto& v : c.cold().candidates) {
        if (!v.code()) return false;
        if (v.code()->ci().isProto) continue;
        if (!v.code()->ci().params || v.code()->ci().builtin || !v.code()->ci().body) return false;
        const size_t n = v.code()->ci().params->size();
        if (!n || n > (size_t)kMaxParams || (any && n != np)) return false;
        np = n;
        any = true;
    }
    return any;
}
// Would a dispatch still choose as it did when this was compiled?
bool multiHolds(Interpreter& I, IKernel& k) {
    const PickFact& pf = *k.multi;
    auto& cands = pf.mc->cold().candidates;
    if (cands.size() != pf.ncand) return false;
    for (auto& v : cands) if (!v.code() || !v.code()->cold().wrappers.empty()) return false;
    const uint64_t gen = g_symbolGen.load(std::memory_order_relaxed);
    if (gen == k.multiGen.load(std::memory_order_relaxed)) return true;
    if (!pickHolds(I, pf, true)) return false;
    k.multiGen.store(gen, std::memory_order_relaxed);
    return true;
}

// The kernel slot's states: -1 undecided, 0 none, 1 compiled, 2 being compiled.
bool Compiler::compileSub(Callable& c, IKernel*& out) {
    auto& slot = c.ci().intKernel;
    const signed char st = slot.state.load(std::memory_order_acquire);
    if (st == 1 || st == 2) {
        out = static_cast<IKernel*>(slot.k.load(std::memory_order_acquire));
        // a kernel being built by THIS session (recursion) is fine; one being
        // built by another thread is not ours to link to
        for (auto* s : session) if (s == out) return !s->failed;
        return st == 1 && out;
    }
    if (st == 0) return false;
    const bool multi = c.ci().isMultiDispatcher;
    if (multi ? !multiShape(c) : !kernelShape(c)) return false;
    signed char expect = -1;
    if (!slot.state.compare_exchange_strong(expect, 2, std::memory_order_acq_rel)) return false;
    auto* k = new IKernel;
    k->owner = &c;
    const size_t mine = session.size();
    // A kernel compiled since may call this one: none of them stands without it.
    auto settle = [&] {
        if (k->body) return true;
        for (size_t i = mine; i < session.size(); i++) session[i]->failed = true;
        return false;
    };
    if (multi) {
        slot.k.store(k, std::memory_order_release);
        session.push_back(k);
        if (!compileMulti(c, *k)) k->body = nullptr;
        out = k;
        return settle();
    }
    k->nparams = k->nframe = (int)c.ci().params->size();
    for (int i = 0; i < k->nparams; i++)
        if (nativeIntTypeName((*c.ci().params)[i].type)) k->natParams |= 1u << i;
    slot.k.store(k, std::memory_order_release);
    session.push_back(k);
    k->body = stmts(*k, c, *c.ci().body, true);
    if (!k->body && !resolveFailed) {
        // not one expression: the body as statements, on a frame of the
        // parameters and the sub's own `my`s (an `is copy` parameter is
        // writable, the others read-only)
        k->callees.clear(); k->keepAlive.clear(); k->calleeOwners.clear(); k->calls.clear();
        LoopCx cx;
        cx.sub = &c;
        cx.nint = k->nparams;
        cx.scopes.emplace_back();
        for (size_t i = 0; i < c.ci().params->size(); i++)
            cx.scopes.back().push_back({(*c.ci().params)[i].name, KT::Int, (int)i, !(*c.ci().params)[i].isCopy});
        LoopCx* saved = L;
        L = &cx;
        k->body = ltail(*k, *c.ci().body);
        L = saved;
        k->nframe = cx.nint;
        if (cx.nint > kMaxFrame) k->body = nullptr;
    }
    out = k;
    return settle();
}

// A multi of Ints as a kernel of its own, so that it can call itself (`fact(0)`,
// `fact(Int $n)`): the tests that say which candidate takes the arguments, and
// that candidate's body, all on one frame. What a dispatch would choose is a
// fact of the kernel (multiHolds).
bool Compiler::compileMulti(Callable& c, IKernel& k) {
    auto& cands = c.cold().candidates;
    size_t np = 0;
    for (auto& v : cands) if (!v.code()->ci().isProto) np = v.code()->ci().params->size();
    k.nparams = k.nframe = (int)np;
    k.multi.reset(new PickFact{&c, cands.size(), std::vector<KT>(np, KT::Int), {}});
    Interpreter::MultiTests mt;
    if (!interp || !pickByKinds(*interp, c, k.multi->ats, mt)) return false;
    k.multi->win = winners(mt);
    k.multiGen.store(g_symbolGen.load(std::memory_order_relaxed), std::memory_order_relaxed);
    // (one scope for every candidate: a kernel resolves its calls from one)
    const Env* home = nullptr;
    bool first = true;
    auto fits = [&](const Value& v) {
        const Callable& cc = *v.code();
        const Env* e = cc.closure ? cc.closure.get() : global;
        if (!first && e != home) return false;
        first = false;
        home = e;
        return kernelShape(cc, true) && cc.ci().params->size() == np;
    };
    LoopCx* const saved = L;
    auto on = [&](const Callable& cc, LoopCx& cx) {
        cx.sub = &cc;
        cx.interp = interp;
        cx.nint = (int)np;
        cx.scopes.emplace_back();
        for (size_t i = 0; i < np; i++) cx.scopes.back().push_back({(*cc.ci().params)[i].name, KT::Int, (int)i, !(*cc.ci().params)[i].isCopy});
        L = &cx;
    };
    std::vector<KNode*> tests;
    for (auto& tt : mt.tests) {
        LoopCx cx;
        if (!fits(*tt.cand)) return false;
        on(*tt.cand->code(), cx);
        KNode* n = paramTest(k, *tt.p, {std::string(), KT::Int, (int)tt.arg, true});
        L = saved;
        if (!n || cx.nint != (int)np) return false;
        tests.push_back(n);
    }
    std::vector<std::pair<const Value*, KNode*>> bodies;
    for (auto* w : mt.win) {
        bool seen = false;
        for (auto& b : bodies) seen = seen || b.first == w;
        if (seen) continue;
        if (!w) { bodies.push_back({w, k.node(KOp::Bail)}); continue; }
        if (!fits(*w)) return false;
        const Callable& cc = *w->code();
        L = nullptr;
        KNode* n = stmts(k, cc, *cc.ci().body, true);
        if (!n && !resolveFailed) {
            LoopCx cx;
            on(cc, cx);
            n = ltail(k, *cc.ci().body);
            k.nframe = std::max(k.nframe, cx.nint);
        }
        L = saved;
        if (!n || k.nframe > kMaxFrame) return false;
        bodies.push_back({w, n});
    }
    k.body = testTree(k, tests, mt.win.size(), KT::Int, [&](uint32_t bits) {
        for (auto& b : bodies) if (b.first == mt.win[bits]) return b.second;
        return (KNode*)nullptr;
    });
    return k.body != nullptr;
}

void collectGraph(IKernel* k, std::vector<IKernel*>& g) {
    for (auto* x : g) if (x == k) return;
    g.push_back(k);
    for (auto* x : k->callees) collectGraph(x, g);
}

// --- running -----------------------------------------------------------------
//
// Each node runs through its own function, chosen once the kernel is built
// (link): a node is a direct call to a small function rather than a case of one
// big switch, and an operator whose operands are a slot or a literal reads
// them in place instead of calling through to them.

// What ends the statements in flight: a bail, a `return`, and in a loop
// kernel `next` / `last` and a `when` that matched. Bools rather than one word of bits: the call
// path SETS them with plain stores, and a read-modify-write of a flag word
// there cost fib 12% (measured; the instructions were otherwise identical).
// How to take back one write to a container of the program, logged before
// the write: a bail replays the log backwards, which leaves every container
// exactly as it was, and the loop then runs the ordinary way from the start.
struct CUndo {
    enum Kind : uint8_t { Elem, Size, HSet, HNew, Pop } kind;   // (Pop: the element `old`, taken off the end, from index idx)
    uint16_t ci;          // the container (KConts::conts)
    void* c;              // Elem, Size: the ValueList; HSet: the element (a hash entry never moves
                          // while the hash lives, ValueHash's contract); HNew: the ValueHash
    size_t idx;           // Elem: the element; Size: the length before
    const std::string* key;   // HSet, HNew: the live entry's own key (ValueHash never moves or
                              // destroys an entry before clear(), an erased one included)
    Value old;            // Elem, HSet: what the element held
};

struct KRun {
    char* stackFloor;     // below this address the generic path would refuse
    int depthLeft;        // …or past this many more frames
    bool bail = false;
    bool ret = false;
    bool next = false;
    bool last = false;
    bool succeed = false;         // a `when` matched: leave its `given`
    std::string* sfr = nullptr;   // a loop kernel's string slots
    struct KConts* cc = nullptr;  // the containers a loop kernel uses in place (one pointer: the
                                  // layout of this struct moves the scalar loops' timing)
};
// The containers a loop kernel uses in place, and how to take its writes to
// them back. The log is bounded by the containers, not by the iterations: once
// it outgrows the containers it covers, each of them is saved as it was before
// the loop (a copy with its log taken back on the copy) and logs no more.
struct KConts {
    Value* const* conts = nullptr;
    const LCont* info = nullptr;  // …as they were compiled
    size_t n = 0;
    std::vector<CUndo> undo;
    size_t check = 1024;          // the log length at which compacting is next considered
    uint8_t* logged = nullptr;    // per container: has entries in the log
    std::unique_ptr<ValueList>* savedList = nullptr;   // per container: its state before the loop
    std::unique_ptr<ValueHash>* savedHash = nullptr;
    // …kept here for the few containers a loop usually has, so that entering
    // a kernel (an inner loop, entered once per outer iteration) allocates
    // nothing for them
    static constexpr size_t kInline = 8;
    // The thread's generator, taken at the loop's first `rand` and given back
    // when the loop has run to its end: a bail leaves the thread's own where
    // it was, and the ordinary loop draws the same numbers from there.
    RandState rnd;
    bool drew = false;
    // Per container, the words of a packed array, found once at entry: nothing
    // in a kernel moves, grows or unpacks one. A boxed container has none, so
    // the one test an access makes, its index against `n`, sends it to the
    // boxed road, and an index out of range too.
    struct Words { int64_t* p = nullptr; size_t n = 0; };
    // (of a `my num @m[R;C]`: its R rows of C words, `n` being R)
    struct Shaped { std::unique_ptr<int64_t*[]> rows; size_t cols = 0; };
    std::unique_ptr<Shaped[]> shaped;
    Words* kw = nullptr;
    Words kwIn[kInline];
    std::unique_ptr<Words[]> kwHeap;
    uint8_t loggedIn[kInline] = {};
    std::unique_ptr<ValueList> savedListIn[kInline];
    std::unique_ptr<ValueHash> savedHashIn[kInline];
    std::unique_ptr<uint8_t[]> loggedHeap;
    std::unique_ptr<std::unique_ptr<ValueList>[]> savedListHeap;
    std::unique_ptr<std::unique_ptr<ValueHash>[]> savedHashHeap;
    void size(size_t nc) {
        if (nc <= kInline) { logged = loggedIn; savedList = savedListIn; savedHash = savedHashIn; kw = kwIn; return; }
        kwHeap.reset(new Words[nc]);
        kw = kwHeap.get();
        loggedHeap.reset(new uint8_t[nc]());
        savedListHeap.reset(new std::unique_ptr<ValueList>[nc]);
        savedHashHeap.reset(new std::unique_ptr<ValueHash>[nc]);
        logged = loggedHeap.get(); savedList = savedListHeap.get(); savedHash = savedHashHeap.get();
    }
    // The rows of the grids read so far, checked once and then known by where
    // they are in the grid: the loop stores into no grid and into no row of
    // one (tryLoopKernel, rowWritten), so a row stays what it was found to be.
    struct Row { const Value* at = nullptr; const int64_t* p = nullptr; const Value* el = nullptr; size_t n = 0; };
    std::unique_ptr<Row[]> rows;
    size_t rowMask = 0;
    RtWordUndo words;             // what the stores overwrote in packed arrays' words
    std::string key;              // a hash key being built
    size_t copied = 0;            // bytes of long strings copied since `copyFrom` (copiesTooMuch)
    std::chrono::steady_clock::time_point copyFrom{};
    // Per string slot, what `.chars` and `.substr` need of a variable's text,
    // so a scanner does not rescan it on every call: -1 not yet known, else
    // the grapheme count shifted left by one, with bit 0 set when the text is
    // plain — all ASCII and no CR, so a byte index is a grapheme index (CR LF
    // is the one ASCII pair that clusters). SSet, SApp and SGiven keep it.
    int64_t* sinfo = nullptr;
    // …and whether the text is NFC: 1, 0, or -1 not yet known. A non-ASCII
    // `~=` renormalizes only where the two texts meet when it is (nfcAppend),
    // so it is checked once, not on every append. The same three keep it.
    signed char* snfc = nullptr;
    // …and the CowStr the slot's text came from, while it is still that text:
    // what the variable held when the kernel was entered, the element SCGet
    // read, or what SSet or SGiven copied in with it. Empty otherwise, and
    // every other write to the slot empties it. A store of the slot shares it
    // (one body for a long text) where it would make a new string from the
    // text (VALUE32-PLAN: the kernels' string lane).
    CowStr* scow = nullptr;
    Value* ofr = nullptr;         // the object slots (objects that leave the loop)
};
[[gnu::always_inline]] inline bool stopped(const KRun& R) { return R.bail | R.ret | R.next | R.last | R.succeed; }

inline int64_t krun(const KNode* n, int64_t* fr, KRun& R) { return n->fn(n, fr, R); }
inline const std::string& srun(const KNode* n, int64_t* fr, KRun& R) { return n->sfn(n, fr, R); }

// The CowStr a store can share for what `n` yields, or null: a literal's, or
// a slot's while it still holds the text it was given (KConts::scow).
inline const CowStr* shareOf(const KNode* n, KRun& R) {
    if (n->op == KOp::SLit) return n->cow;
    if (n->op == KOp::SVar || n->op == KOp::SCGet) {
        const CowStr& c = R.cc->scow[n->slot];
        return c.empty() ? nullptr : &c;
    }
    return nullptr;
}
// The Str a store writes for text `t`, which `src` yielded
inline Value storedStr(const KNode* src, const std::string& t, KRun& R) {
    Value v;
    v.t = VT::Str;
    if (const CowStr* c = shareOf(src, R)) v.s = *c;
    else v.s = t;
    return v;
}
// Slot `slot` now holds text of its own
inline void unshare(int32_t slot, KRun& R) {
    CowStr& c = R.cc->scow[slot];
    if (!c.empty()) c.clear();
}
// Slot `slot` now holds what `src` yielded
inline void shareFrom(int32_t slot, const KNode* src, KRun& R) {
    if ((src->op == KOp::SVar || src->op == KOp::SCGet) && src->slot == slot) return;   // (itself)
    if (const CowStr* c = shareOf(src, R)) R.cc->scow[slot] = *c;
    else unshare(slot, R);
}

// operand kinds a fused operator reads in place
enum { kP = 0, kL = 1, kX = 2 };
template <int K>
[[gnu::always_inline]] inline int64_t leaf(const KNode* x, int64_t* fr, KRun& R) {
    if constexpr (K == kP) return fr[x->slot];
    else if constexpr (K == kL) return x->lit;
    else return x->fn(x, fr, R);
}
inline int kindOf(const KNode* x) { return x->op == KOp::Param ? kP : x->op == KOp::Lit ? kL : kX; }

template <KOp OP>
[[gnu::always_inline]] inline int64_t apply(int64_t x, int64_t y, KRun& R) {
    long long z = 0;
    if constexpr (OP == KOp::Add) { if (add_ovf(x, y, &z)) R.bail = true; return z; }
    else if constexpr (OP == KOp::Sub) { if (sub_ovf(x, y, &z)) R.bail = true; return z; }
    else if constexpr (OP == KOp::Mul) { if (mul_ovf(x, y, &z)) R.bail = true; return z; }
    else if constexpr (OP == KOp::Div) {
        if (y == 0 || (y == -1 && x == LLONG_MIN)) { R.bail = true; return 0; }
        int64_t q = x / y;
        if ((x % y != 0) && ((x < 0) != (y < 0))) q--;   // floor
        return q;
    }
    else if constexpr (OP == KOp::Mod) {
        if (y == 0) { R.bail = true; return 0; }
        if (y == -1) return 0;
        int64_t m = x % y;
        if (m && ((m < 0) != (y < 0))) m += y;           // the divisor's sign
        return m;
    }
    else if constexpr (OP == KOp::DivBy) {
        if (y == 0) { R.bail = true; return 0; }
        return y == -1 || x % y == 0;
    }
    else if constexpr (OP == KOp::Pow) {
        // a negative exponent makes a Rat, and a result past int64 a BigInt
        if (pow_ovf(x, y, &z)) R.bail = true;
        return z;
    }
    else if constexpr (OP == KOp::Min) return x < y ? x : y;
    else if constexpr (OP == KOp::Max) return x > y ? x : y;
    else if constexpr (OP == KOp::Gcd || OP == KOp::Lcm) {
        // applyArith's Int arm (rtIntWordOp, on the magnitudes); an answer past
        // int64 (-2**63 gcd 0, a wide lcm) is a BigInt, the generic path's
        if (!rtIntWordOp(OP == KOp::Gcd ? 'g' : 'l', 'c', x, y, z)) R.bail = true;
        return z;
    }
    else if constexpr (OP == KOp::BAnd) return x & y;
    else if constexpr (OP == KOp::BOr) return x | y;
    else if constexpr (OP == KOp::BXor) return x ^ y;
    else if constexpr (OP == KOp::Shl) {
        // what the generic `+<` shifts in place; a negative count (the other
        // direction) or a result that needs a BigInt is the generic path's
        if (y < 0 || y >= 62 || x <= -(1LL << (62 - y)) || x >= (1LL << (62 - y))) { R.bail = true; return 0; }
        return (int64_t)((uint64_t)x << y);
    }
    else if constexpr (OP == KOp::Shr) {
        if (y < 0) { R.bail = true; return 0; }
        return y >= 63 ? (x < 0 ? -1 : 0) : (x >> y);
    }
    else if constexpr (OP == KOp::Lt) return x < y;
    else if constexpr (OP == KOp::Le) return x <= y;
    else if constexpr (OP == KOp::Gt) return x > y;
    else if constexpr (OP == KOp::Ge) return x >= y;
    else if constexpr (OP == KOp::Eq) return x == y;
    else return x != y;
}

// The call path of a recursive integer kernel (fib) starts on cache lines of
// its own, so that code added elsewhere in this file does not move its timing
// (it moved fib by up to 5% either way). Not binFn: aligning every one of its
// instances cost the loop kernels 8% (mainwhen).
#if defined(__GNUC__) || defined(__clang__)
#define KHOT __attribute__((aligned(64)))
#else
#define KHOT
#endif

template <KOp OP, int L, int Rk>
int64_t binFn(const KNode* n, int64_t* fr, KRun& R) {
    const int64_t x = leaf<L>(n->a, fr, R);
    return apply<OP>(x, leaf<Rk>(n->b, fr, R), R);
}

template <KOp OP>
KFn binPick(int l, int r) {
    static const KFn T[3][3] = {
        {binFn<OP, kP, kP>, binFn<OP, kP, kL>, binFn<OP, kP, kX>},
        {binFn<OP, kL, kP>, binFn<OP, kL, kL>, binFn<OP, kL, kX>},
        {binFn<OP, kX, kP>, binFn<OP, kX, kL>, binFn<OP, kX, kX>}};
    return T[l][r];
}

int64_t paramFn(const KNode* n, int64_t* fr, KRun&) { return fr[n->slot]; }
int64_t litFn(const KNode* n, int64_t*, KRun&) { return n->lit; }
int64_t negFn(const KNode* n, int64_t* fr, KRun& R) {
    const int64_t x = krun(n->a, fr, R);
    if (x == LLONG_MIN) { R.bail = true; return 0; }
    return -x;
}
int64_t notFn(const KNode* n, int64_t* fr, KRun& R) { return krun(n->a, fr, R) == 0; }
int64_t andFn(const KNode* n, int64_t* fr, KRun& R) { return krun(n->a, fr, R) != 0 && krun(n->b, fr, R) != 0; }
int64_t orFn(const KNode* n, int64_t* fr, KRun& R) { return krun(n->a, fr, R) != 0 || krun(n->b, fr, R) != 0; }
KHOT int64_t condFn(const KNode* n, int64_t* fr, KRun& R) {
    return krun(n->a, fr, R) != 0 ? krun(n->b, fr, R) : krun(n->c, fr, R);
}
int64_t ifFn(const KNode* n, int64_t* fr, KRun& R) {
    if (krun(n->a, fr, R) != 0) return krun(n->b, fr, R);
    return n->c ? krun(n->c, fr, R) : 0;
}
int64_t retFn(const KNode* n, int64_t* fr, KRun& R) {
    const int64_t v = krun(n->a, fr, R);
    R.ret = true;
    return v;
}
int64_t inlFn(const KNode* n, int64_t* fr, KRun& R) {
    krun(n->a, fr, R);
    R.ret = false;
    return n->slot >= 0 ? fr[n->slot] : 0;
}
int64_t seqFn(const KNode* n, int64_t* fr, KRun& R) {
    int64_t v = 0;
    for (int i = 0; i < n->nargs; i++) {
        v = krun(n->kids[i], fr, R);
        if (stopped(R)) break;
    }
    return v;
}

// Where this frame sits on the stack (the frame address: a local's address
// means nothing under AddressSanitizer's fake frames — see DepthGuard).
[[gnu::always_inline]] inline char* stackHere() {
#if defined(_MSC_VER) && !defined(__clang__)
    return static_cast<char*>(_AddressOfReturnAddress());
#else
    return static_cast<char*>(__builtin_frame_address(0));
#endif
}

// A call: the arguments, then the limits the generic path would enforce, then
// the callee's body on a frame of machine integers. After a bail nothing more
// recurses, so a doomed attempt ends quickly.
template <int N>
KHOT int64_t callFn(const KNode* n, int64_t* fr, KRun& R) {
    int64_t a[N > 0 ? N : kMaxParams];   // (N = 0: four to six arguments)
    const int cnt = N > 0 ? N : n->nargs;
    for (int i = 0; i < cnt; i++) a[i] = krun(n->kids[i], fr, R);
    if (R.bail || --R.depthLeft < 0 || stackHere() <= R.stackFloor) {
        R.bail = true;
        return 0;
    }
    const int64_t v = krun(n->callee->body, a, R);
    R.ret = false;
    ++R.depthLeft;
    return v;
}

// A call into a kernel with `my`s of its own: the frame holds them after the
// arguments.
int64_t callFnL(const KNode* n, int64_t* fr, KRun& R) {
    int64_t a[kMaxFrame];
    for (int i = 0; i < n->nargs; i++) a[i] = krun(n->kids[i], fr, R);
    if (R.bail || --R.depthLeft < 0 || stackHere() <= R.stackFloor) {
        R.bail = true;
        return 0;
    }
    const int64_t v = krun(n->callee->body, a, R);
    R.ret = false;
    ++R.depthLeft;
    return v;
}

// --- loop kernels: running ---------------------------------------------------

// Integer stores. A value that would leave int64 bails before the slot is
// written, though nothing would see the slot after a bail anyway.
template <KOp OP, int K>
int64_t storeFn(const KNode* n, int64_t* fr, KRun& R) {
    const int64_t v = leaf<K>(n->a, fr, R);
    if constexpr (OP == KOp::Set) return fr[n->slot] = v;
    else {
        const int64_t r = apply<OP == KOp::AddTo ? KOp::Add : OP == KOp::SubTo ? KOp::Sub : KOp::Mul>(fr[n->slot], v, R);
        return fr[n->slot] = r;
    }
}
template <KOp OP>
KFn storePick(int k) {
    static const KFn T[3] = {storeFn<OP, kP>, storeFn<OP, kL>, storeFn<OP, kX>};
    return T[k];
}

template <int D, bool POST>
int64_t stepFn(const KNode* n, int64_t* fr, KRun& R) {
    const int64_t old = fr[n->slot];
    long long z;
    if (D > 0 ? add_ovf(old, 1, &z) : sub_ovf(old, 1, &z)) { R.bail = true; return 0; }
    fr[n->slot] = z;
    return POST ? old : z;
}

// What a loop does with the statements' stop flags at the end of a pass:
// `next` is spent, `last` ends the loop (and is spent), a bail ends everything.
// True: leave the loop.
[[gnu::always_inline]] inline bool loopStop(KRun& R) {
    if (R.bail || R.ret || R.succeed) return true;
    if (R.last) { R.last = false; return true; }
    R.next = false;
    return false;
}

int64_t forFn(const KNode* n, int64_t* fr, KRun& R) {
    const int64_t lo = krun(n->a, fr, R);
    const int64_t hi = R.bail ? 0 : krun(n->b, fr, R);
    if (R.bail) return 0;
    const KNode* body = n->c;
    const KFn bfn = body->fn;
    for (int64_t i = lo; i <= hi; i++) {
        fr[n->slot] = i;
        const int64_t v = bfn(body, fr, R);
        if (stopped(R) && loopStop(R)) return R.ret ? v : 0;   // a `return` carries its value out
        if (i == INT64_MAX) break;
    }
    return 0;
}

int64_t whileFn(const KNode* n, int64_t* fr, KRun& R) {
    for (;;) {
        const int64_t c = krun(n->a, fr, R);
        if (R.bail || !c) break;
        const int64_t v = krun(n->c, fr, R);
        if (stopped(R) && loopStop(R)) return R.ret ? v : 0;
    }
    return 0;
}
// (a `next` goes on to the condition, as it does in the generic loop)
int64_t repeatFn(const KNode* n, int64_t* fr, KRun& R) {
    for (;;) {
        const int64_t v = krun(n->c, fr, R);
        if (stopped(R) && loopStop(R)) return R.ret ? v : 0;
        const int64_t c = krun(n->a, fr, R);
        if (R.bail || !c) break;
    }
    return 0;
}
int64_t givenFn(const KNode* n, int64_t* fr, KRun& R) {
    fr[n->slot] = krun(n->a, fr, R);
    if (R.bail) return 0;
    const int64_t v = krun(n->c, fr, R);
    R.succeed = false;
    return R.ret ? v : 0;
}
int64_t sgivenFn(const KNode* n, int64_t* fr, KRun& R) {
    const std::string& t = srun(n->a, fr, R);
    if (&t != &R.sfr[n->slot]) R.sfr[n->slot] = t;
    shareFrom(n->slot, n->a, R);
    R.cc->sinfo[n->slot] = -1;
    R.cc->snfc[n->slot] = -1;
    const int64_t v = krun(n->c, fr, R);
    R.succeed = false;
    return R.ret ? v : 0;
}
int64_t whenFn(const KNode* n, int64_t* fr, KRun& R) {
    if (!krun(n->a, fr, R) || R.bail) return 0;
    const int64_t v = krun(n->c, fr, R);
    if (!stopped(R)) R.succeed = true;
    return R.ret ? v : 0;
}
// a C-style loop: `next` still runs the step, as the generic loop's does
int64_t cloopFn(const KNode* n, int64_t* fr, KRun& R) {
    for (;;) {
        if (n->a) {
            const int64_t c = krun(n->a, fr, R);
            if (R.bail || !c) break;
        }
        const int64_t v = krun(n->c, fr, R);
        if (stopped(R)) {
            if (R.bail || R.ret || R.succeed) return R.ret ? v : 0;
            if (R.last) { R.last = false; break; }
            R.next = false;
        }
        if (n->b) {
            krun(n->b, fr, R);
            if (R.bail) break;
        }
    }
    return 0;
}
int64_t lastFn(const KNode*, int64_t*, KRun& R) { R.last = true; return 0; }
int64_t nextFn(const KNode*, int64_t*, KRun& R) { R.next = true; return 0; }

// Strings. A plain Str is NFC already, and the generic path's `~` is
// NFC(l ~ r): text that is all ASCII joins to itself, and the rest is
// renormalized where the two meet (nfcAppend). `~=` appends an ASCII right
// side in place, as the generic path does.
inline bool allAscii(const std::string& s) { return ascii::run(s.data(), s.size()) == s.size(); }
const std::string& svarFn(const KNode* n, int64_t*, KRun& R) { return R.sfr[n->slot]; }
const std::string& slitFn(const KNode* n, int64_t*, KRun&) { return *n->str; }
const std::string& scatFn(const KNode* n, int64_t* fr, KRun& R) {
    std::string& out = R.sfr[n->slot];
    const std::string& l = srun(n->a, fr, R);
    if (&l != &out) out = l;   // (a temporary may be its own left operand only through a chain)
    const std::string& r = srun(n->b, fr, R);
    if (allAscii(out) && allAscii(r)) out += r;
    else {
        signed char known = n->a->op == KOp::SVar ? R.cc->snfc[n->a->slot] : n->a->op == KOp::SCat ? 1 : -1;
        nfcAppend(out, r, nullptr, &known);
    }
    R.cc->snfc[n->slot] = 1;   // a join's result is NFC
    return out;
}
const std::string& sintFn(const KNode* n, int64_t* fr, KRun& R) {
    std::string& out = R.sfr[n->slot];
    out = std::to_string(krun(n->a, fr, R));
    return out;
}
const std::string& scondFn(const KNode* n, int64_t* fr, KRun& R) {
    return krun(n->a, fr, R) != 0 ? srun(n->b, fr, R) : srun(n->c, fr, R);
}
const std::string& sinlFn(const KNode* n, int64_t* fr, KRun& R) {
    krun(n->a, fr, R);
    R.ret = false;
    return R.sfr[n->slot];
}
// (stopped part-way, by a bail: what it answers is never read)
const std::string& sseqFn(const KNode* n, int64_t* fr, KRun& R) {
    static const std::string none;
    for (int i = 0; i + 1 < n->nargs; i++) {
        krun(n->kids[i], fr, R);
        if (stopped(R)) return none;
    }
    return srun(n->kids[n->nargs - 1], fr, R);
}
inline int64_t textInfo(const std::string& s) {
    return byteIsGraphemeIndex(s) ? ((int64_t)s.size() << 1 | 1) : ((int64_t)graphemeCount(s) << 1);
}
inline int64_t slotInfo(int32_t slot, KRun& R) {
    int64_t& c = R.cc->sinfo[slot];
    if (c < 0) c = textInfo(R.sfr[slot]);
    return c;
}
int64_t charsFn(const KNode* n, int64_t* fr, KRun& R) { return textInfo(srun(n->a, fr, R)) >> 1; }
int64_t charsVarFn(const KNode* n, int64_t*, KRun& R) { return slotInfo(n->a->slot, R) >> 1; }
// `$k = $s` copies the text here where the walk shares it, so a loop that
// keeps a string it also grows would copy all of it on every pass. Once long
// copies are what the loop spends its time on, it is the walk's.
constexpr size_t kLongCopy = 4096, kCopyBudget = 16u << 20;
[[gnu::noinline]] bool copiesTooMuch(size_t n, KConts& c) {
    using clk = std::chrono::steady_clock;
    if (!c.copied) c.copyFrom = clk::now();
    if ((c.copied += n) < kCopyBudget) return false;
    c.copied = 0;
    return clk::now() - c.copyFrom < std::chrono::milliseconds(20);
}
int64_t ssetFn(const KNode* n, int64_t* fr, KRun& R) {
    const std::string& v = srun(n->a, fr, R);
    std::string& dst = R.sfr[n->slot];
    // a concatenation's temporary is dead once stored: take its buffer
    const KOp ao = n->a->op;
    if (ao == KOp::SCat || ao == KOp::SInt || ao == KOp::SNum || ao == KOp::Uc || ao == KOp::Lc || ao == KOp::Substr)
        std::swap(dst, R.sfr[n->a->slot]);
    else if (&v != &dst) {
        if (v.size() >= kLongCopy && copiesTooMuch(v.size(), *R.cc)) { R.bail = true; return 0; }
        dst = v;
    }
    shareFrom(n->slot, n->a, R);
    R.cc->sinfo[n->slot] = ao == KOp::SVar ? R.cc->sinfo[n->a->slot] : -1;
    R.cc->snfc[n->slot] = ao == KOp::SVar || ao == KOp::SCat ? R.cc->snfc[n->a->slot] : -1;
    return 0;
}
int64_t sappFn(const KNode* n, int64_t* fr, KRun& R) {
    const std::string& v = srun(n->a, fr, R);
    std::string& dst = R.sfr[n->slot];
    unshare(n->slot, R);
    int64_t& info = R.cc->sinfo[n->slot];
    if (allAscii(v) && !(info >= 0 && !(info & 1))) {
        // plain text joined to plain text stays plain, one character a byte
        if (info >= 0 && (info & 1) && std::memchr(v.data(), '\r', v.size()) == nullptr)
            info += (int64_t)v.size() << 1;
        else info = -1;
        dst += v;
    }
    else {
        // renormalized where the two meet, and the grapheme count carried
        // across the join when it is known, so `.chars` stays O(1) here too
        long long chars = info >= 0 ? info >> 1 : -1;
        nfcAppend(dst, v, &chars, &R.cc->snfc[n->slot]);
        info = chars >= 0 ? chars << 1 : -1;
    }
    return 0;
}

// The six string comparisons: a byte compare, which for UTF-8 is code-point
// order — what applyArith answers for two plain Strs.
template <KOp OP>
int64_t scmpFn(const KNode* n, int64_t* fr, KRun& R) {
    const std::string& x = srun(n->a, fr, R);
    const std::string& y = srun(n->b, fr, R);
    if constexpr (OP == KOp::SEq) return x.size() == y.size() && x.compare(y) == 0;
    else if constexpr (OP == KOp::SNe) return !(x.size() == y.size() && x.compare(y) == 0);
    else {
        const int c = x.compare(y);
        if constexpr (OP == KOp::SLt) return c < 0;
        else if constexpr (OP == KOp::SLe) return c <= 0;
        else if constexpr (OP == KOp::SGt) return c > 0;
        else return c >= 0;
    }
}

// Nums. Each operation is the one rtNumArith (Interpreter.h), applyArith's
// double lane, performs; where those decline or fail — a zero
// divisor, a power that underflows — the kernel bails.
template <KOp OP>
[[gnu::always_inline]] inline int64_t napply(double x, double y, KRun& R) {
    if constexpr (OP == KOp::NAdd) return dbits(x + y);
    else if constexpr (OP == KOp::NSub) return dbits(x - y);
    else if constexpr (OP == KOp::NMul) return dbits(x * y);
    else if constexpr (OP == KOp::NDiv) {
        if (y == 0.0) { R.bail = true; return 0; }
        return dbits(x / y);
    }
    else if constexpr (OP == KOp::NPow) {
        const double r = std::pow(x, y);
        if (r == 0 && x != 0 && !std::isnan(x) && std::isfinite(y)) { R.bail = true; return 0; }
        return dbits(r);
    }
    else if constexpr (OP == KOp::NLt) return x < y;
    else if constexpr (OP == KOp::NLe) return x <= y;
    else if constexpr (OP == KOp::NGt) return x > y;
    else if constexpr (OP == KOp::NGe) return x >= y;
    else if constexpr (OP == KOp::NEq) return x == y;
    else return x != y;
}
template <KOp OP, int L, int Rk>
int64_t nbinFn(const KNode* n, int64_t* fr, KRun& R) {
    const double x = bitsd(leaf<L>(n->a, fr, R));
    return napply<OP>(x, bitsd(leaf<Rk>(n->b, fr, R)), R);
}
template <KOp OP>
KFn nbinPick(int l, int r) {
    static const KFn T[3][3] = {
        {nbinFn<OP, kP, kP>, nbinFn<OP, kP, kL>, nbinFn<OP, kP, kX>},
        {nbinFn<OP, kL, kP>, nbinFn<OP, kL, kL>, nbinFn<OP, kL, kX>},
        {nbinFn<OP, kX, kP>, nbinFn<OP, kX, kL>, nbinFn<OP, kX, kX>}};
    return T[l][r];
}
template <KOp OP, int K>
int64_t nstoreFn(const KNode* n, int64_t* fr, KRun& R) {
    const double v = bitsd(leaf<K>(n->a, fr, R));
    constexpr KOp B = OP == KOp::NAddTo ? KOp::NAdd : OP == KOp::NSubTo ? KOp::NSub
                    : OP == KOp::NMulTo ? KOp::NMul : KOp::NDiv;
    const int64_t r = napply<B>(bitsd(fr[n->slot]), v, R);
    if (R.bail) return 0;
    return fr[n->slot] = r;
}
template <KOp OP>
KFn nstorePick(int k) {
    static const KFn T[3] = {nstoreFn<OP, kP>, nstoreFn<OP, kL>, nstoreFn<OP, kX>};
    return T[k];
}
template <int D, bool POST>
int64_t nstepFn(const KNode* n, int64_t* fr, KRun&) {
    const int64_t old = fr[n->slot];
    const int64_t z = dbits(bitsd(old) + (D > 0 ? 1.0 : -1.0));
    fr[n->slot] = z;
    return POST ? old : z;
}
int64_t nnegFn(const KNode* n, int64_t* fr, KRun& R) { return dbits(-bitsd(krun(n->a, fr, R))); }
int64_t nofintFn(const KNode* n, int64_t* fr, KRun& R) { return dbits((double)krun(n->a, fr, R)); }
int64_t nrandFn(const KNode* n, int64_t* fr, KRun& R) {
    double x = 1.0;
    if (n->a) { x = bitsd(krun(n->a, fr, R)); if (R.bail) return 0; }
    if (!R.cc->drew) { R.cc->rnd = randTake(); R.cc->drew = true; }
    return dbits(n->a ? x * R.cc->rnd.next() : R.cc->rnd.next());
}
int64_t nwholeFn(const KNode* n, int64_t* fr, KRun& R) {
    double x = bitsd(krun(n->a, fr, R));
    x = n->lit == 'f' ? std::floor(x) : n->lit == 'c' ? std::ceil(x) : n->lit == 'r' ? std::floor(x + 0.5) : std::trunc(x);
    if (!(x < 9223372036854775807.0 && x > -9223372036854775808.0)) { R.bail = true; return 0; }   // (a BigInt, Inf or NaN)
    return (int64_t)x;
}
int64_t ntruthFn(const KNode* n, int64_t* fr, KRun& R) { return bitsd(krun(n->a, fr, R)) != 0.0; }
// (a negative, -0e0 among them, is the generic path's to answer: NaN, or a
// Complex under 6.e)
int64_t nsqrtFn(const KNode* n, int64_t* fr, KRun& R) {
    const double x = bitsd(krun(n->a, fr, R));
    if (std::signbit(x)) { R.bail = true; return 0; }
    return dbits(std::sqrt(x));
}
int64_t nabsFn(const KNode* n, int64_t* fr, KRun& R) { return dbits(std::fabs(bitsd(krun(n->a, fr, R)))); }
const std::string& snumFn(const KNode* n, int64_t* fr, KRun& R) {
    std::string& out = R.sfr[n->slot];
    out = Value::number(bitsd(krun(n->a, fr, R))).toStr();
    return out;
}

// Pure methods.
int64_t absFn(const KNode* n, int64_t* fr, KRun& R) {
    const int64_t x = krun(n->a, fr, R);
    if (x == LLONG_MIN) { R.bail = true; return 0; }
    return x < 0 ? -x : x;
}
int64_t signFn(const KNode* n, int64_t* fr, KRun& R) {
    const int64_t x = krun(n->a, fr, R);
    return (x > 0) - (x < 0);
}
int64_t isPrimeFn(const KNode* n, int64_t* fr, KRun& R) {
    const int64_t x = krun(n->a, fr, R);
    return x > 0 && isPrimeU64((uint64_t)x);
}
// `.ord` of an ASCII first character; an empty string's is Nil
int64_t ordFn(const KNode* n, int64_t* fr, KRun& R) {
    const std::string& s = srun(n->a, fr, R);
    if (s.empty() || (unsigned char)s[0] >= 0x80) { R.bail = true; return 0; }
    return (unsigned char)s[0];
}
// `nqp::ordat(STR, AT)` and `nqp::chars(STR)`, whose units are bytes in plain
// text and code points in any other, which bails. Past either end ordat is -1.
int64_t ordAtFn(const KNode* n, int64_t* fr, KRun& R) {
    const std::string& s = srun(n->a, fr, R);
    const bool plain = n->a->op == KOp::SVar ? (slotInfo(n->a->slot, R) & 1) : byteIsGraphemeIndex(s);
    if (!plain) { R.bail = true; return 0; }
    if (!n->b) return (int64_t)s.size();
    const int64_t at = krun(n->b, fr, R);
    return at < 0 || (uint64_t)at >= s.size() ? -1 : (int64_t)(unsigned char)s[(size_t)at];
}
template <bool UP>
const std::string& caseFn(const KNode* n, int64_t* fr, KRun& R) {
    std::string& out = R.sfr[n->slot];
    const std::string& s = srun(n->a, fr, R);
    if (!allAscii(s)) { R.bail = true; return out; }
    if (&s != &out) out = s;
    UP ? ascii::upcase(out.data(), out.size()) : ascii::downcase(out.data(), out.size());
    return out;
}
// `.substr(FROM)` / `.substr(FROM, CHARS)` of plain text (see KConts::sinfo);
// a start outside it or a negative length is a Failure, so it bails
const std::string& substrFn(const KNode* n, int64_t* fr, KRun& R) {
    std::string& out = R.sfr[n->slot];
    const std::string& s = srun(n->a, fr, R);
    const int64_t from = krun(n->b, fr, R);
    const int64_t len = n->c ? krun(n->c, fr, R) : INT64_MAX;
    const bool plain = n->a->op == KOp::SVar ? (slotInfo(n->a->slot, R) & 1) : byteIsGraphemeIndex(s);
    if (R.bail || !plain || from < 0 || from > (int64_t)s.size() || len < 0) { R.bail = true; return out; }
    const size_t cnt = (size_t)std::min<int64_t>(len, (int64_t)s.size() - from);
    if (&s == &out) out = s.substr((size_t)from, cnt);
    else out.assign(s, (size_t)from, cnt);
    return out;
}

// `.sin` and its kind; `.log` of a number not above zero (`slot`) is the
// generic path's to answer, as `.sqrt`'s is
int64_t nfnFn(const KNode* n, int64_t* fr, KRun& R) {
    const double x = bitsd(krun(n->a, fr, R));
    if (n->slot && !(x > 0)) { R.bail = true; return 0; }
    return dbits(n->nf(x));
}

// Two words: an exact number's or a Complex's, moved as they are.
int64_t xvarFn(const KNode* n, int64_t* fr, KRun&) { fr[kDenSlot] = fr[n->slot + 1]; return fr[n->slot]; }
int64_t xlitFn(const KNode* n, int64_t* fr, KRun&) { fr[kDenSlot] = n->den; return n->lit; }
int64_t xsetFn(const KNode* n, int64_t* fr, KRun& R) {
    const int64_t v = krun(n->a, fr, R);
    fr[n->slot] = v;
    fr[n->slot + 1] = fr[kDenSlot];
    return v;
}

// Complex numbers, by the formulas every other tier uses (ComplexOps.h).
inline Cx crun(const KNode* n, int64_t* fr, KRun& R) {
    if (n->op == KOp::XVar) return {bitsd(fr[n->slot]), bitsd(fr[n->slot + 1])};
    const int64_t re = krun(n, fr, R);
    return {bitsd(re), bitsd(fr[kDenSlot])};
}
inline double drun(const KNode* n, int64_t* fr, KRun& R) { return bitsd(krun(n, fr, R)); }
inline int64_t cput(Cx z, int64_t* fr) { fr[kDenSlot] = dbits(z.im); return dbits(z.re); }
template <KOp OP>
int64_t cxbinFn(const KNode* n, int64_t* fr, KRun& R) {
    constexpr bool REAL = OP == KOp::CxAddR || OP == KOp::CxSubR || OP == KOp::CxMulR || OP == KOp::CxDivR || OP == KOp::CxPowR;
    if constexpr (OP == KOp::CxRSub) { const double a = drun(n->a, fr, R); return cput(cxRSub(a, crun(n->b, fr, R)), fr); }
    else if constexpr (REAL) {
        Cx a;
        double b;
        if (n->slot) { b = drun(n->b, fr, R); a = crun(n->a, fr, R); }   // (the Real was written first)
        else { a = crun(n->a, fr, R); b = drun(n->b, fr, R); }
        // (a zero divisor is an error, which the generic path makes)
        if constexpr (OP == KOp::CxDivR) if (b == 0.0) { R.bail = true; return 0; }
        return cput(OP == KOp::CxAddR ? cxAddR(a, b) : OP == KOp::CxSubR ? cxSubR(a, b) : OP == KOp::CxMulR ? cxMulR(a, b)
                    : OP == KOp::CxDivR ? cxDivR(a, b) : cxPowR(a, b), fr);
    }
    else {
        const Cx a = crun(n->a, fr, R), b = crun(n->b, fr, R);
        if constexpr (OP == KOp::CxEq) return a.re == b.re && a.im == b.im;
        else if constexpr (OP == KOp::CxNe) return !(a.re == b.re && a.im == b.im);
        else return cput(OP == KOp::CxAdd ? cxAdd(a, b) : OP == KOp::CxSub ? cxSub(a, b) : OP == KOp::CxMul ? cxMul(a, b)
                         : OP == KOp::CxDiv ? cxDiv(a, b) : cxPow(a, b), fr);
    }
}
template <KOp OP>
int64_t cxstoreFn(const KNode* n, int64_t* fr, KRun& R) {
    constexpr bool REAL = OP == KOp::CxAddRTo || OP == KOp::CxSubRTo || OP == KOp::CxMulRTo || OP == KOp::CxDivRTo;
    Cx z;
    if constexpr (REAL) {
        const double b = drun(n->a, fr, R);
        const Cx a{bitsd(fr[n->slot]), bitsd(fr[n->slot + 1])};
        if constexpr (OP == KOp::CxDivRTo) if (b == 0.0) { R.bail = true; return 0; }
        z = OP == KOp::CxAddRTo ? cxAddR(a, b) : OP == KOp::CxSubRTo ? cxSubR(a, b) : OP == KOp::CxMulRTo ? cxMulR(a, b) : cxDivR(a, b);
    }
    else {
        const Cx b = crun(n->a, fr, R);
        const Cx a{bitsd(fr[n->slot]), bitsd(fr[n->slot + 1])};
        z = OP == KOp::CxAddTo ? cxAdd(a, b) : OP == KOp::CxSubTo ? cxSub(a, b) : OP == KOp::CxMulTo ? cxMul(a, b) : cxDiv(a, b);
    }
    fr[n->slot] = dbits(z.re);
    fr[n->slot + 1] = dbits(z.im);
    return cput(z, fr);
}
int64_t cxmakeFn(const KNode* n, int64_t* fr, KRun& R) {
    const int64_t re = krun(n->a, fr, R), im = krun(n->b, fr, R);
    fr[kDenSlot] = im;
    return re;
}
int64_t cxofnumFn(const KNode* n, int64_t* fr, KRun& R) { const int64_t v = krun(n->a, fr, R); fr[kDenSlot] = dbits(0.0); return v; }
int64_t cximFn(const KNode* n, int64_t* fr, KRun& R) { return dbits(crun(n->a, fr, R).im); }
int64_t cxreFn(const KNode* n, int64_t* fr, KRun& R) { return dbits(crun(n->a, fr, R).re); }
int64_t cxabsFn(const KNode* n, int64_t* fr, KRun& R) { return dbits(cxAbs(crun(n->a, fr, R))); }
int64_t cxconjFn(const KNode* n, int64_t* fr, KRun& R) { const Cx a = crun(n->a, fr, R); return cput({a.re, -a.im}, fr); }
int64_t cxnegFn(const KNode* n, int64_t* fr, KRun& R) { return cput(cxNeg(crun(n->a, fr, R)), fr); }
int64_t cxtimesiFn(const KNode* n, int64_t* fr, KRun& R) { const Cx a = crun(n->a, fr, R); return cput({-a.im, a.re}, fr); }
int64_t cxtruthFn(const KNode* n, int64_t* fr, KRun& R) { const Cx a = crun(n->a, fr, R); return a.re != 0.0 || a.im != 0.0; }
int64_t cxfnFn(const KNode* n, int64_t* fr, KRun& R) { return cput(n->cf(crun(n->a, fr, R)), fr); }
int64_t cxcisFn(const KNode* n, int64_t* fr, KRun& R) { return cput(cxUnpolar(1.0, drun(n->a, fr, R)), fr); }
const std::string& scxFn(const KNode* n, int64_t* fr, KRun& R) {
    std::string& out = R.sfr[n->slot];
    const Cx a = crun(n->a, fr, R);
    out = Value::complex(a.re, a.im).toStr();
    return out;
}

// Exact numbers: what applyArith's exact tower answers for an Int and a Rat
// whose parts fit an int64 — a Rat reduced, with a positive denominator, and
// still a Rat when that denominator is 1. Products are taken in 128 bits; a
// result whose parts leave int64 bails, as does a zero divisor, and the
// generic path decides (a BigInt Rat, or the Num a large denominator spills to).
#if RAKUPP_HAS_INT128
[[gnu::noinline]] int64_t xratio(__int128 n, __int128 d, int64_t* fr, KRun& R) {
    if (d == 0) { R.bail = true; return 0; }
    if (d < 0) { n = -n; d = -d; }
    unsigned __int128 a = (unsigned __int128)(n < 0 ? -n : n), b = (unsigned __int128)d;
    auto ctz = [](unsigned __int128 x) -> int {
        const unsigned long long lo = (unsigned long long)x;
        return lo ? __builtin_ctzll(lo) : 64 + __builtin_ctzll((unsigned long long)(x >> 64));
    };
    if (a) {
        const int sh = ctz(a | b);
        a >>= ctz(a);
        while (b) {
            b >>= ctz(b);
            if (a > b) { const unsigned __int128 t = a; a = b; b = t; }
            b -= a;
        }
        const unsigned __int128 g = a << sh;
        if (g > 1) { n /= (__int128)g; d /= (__int128)g; }
    }
    else d = 1;   // 0/x is 0/1
    if (n < (__int128)INT64_MIN || n > (__int128)INT64_MAX || d > (__int128)INT64_MAX) { R.bail = true; return 0; }
    fr[kDenSlot] = (int64_t)d;
    return (int64_t)n;
}
// the two operands of an exact operator, each with its denominator (1 for an Int)
struct XPair { int64_t x, xd, y, yd; bool ints; };
[[gnu::always_inline]] inline XPair xoperands(const KNode* n, int64_t* fr, KRun& R) {
    XPair p;
    p.x = krun(n->a, fr, R); p.xd = fr[kDenSlot];
    p.y = krun(n->b, fr, R); p.yd = fr[kDenSlot];
    p.ints = !p.xd && !p.yd;
    if (!p.xd) p.xd = 1;
    if (!p.yd) p.yd = 1;
    return p;
}
template <KOp OP>
[[gnu::always_inline]] inline int64_t xapply(int64_t x, int64_t xd, int64_t y, int64_t yd, bool ints, int64_t* fr, KRun& R) {
    if constexpr (OP == KOp::XAdd || OP == KOp::XSub || OP == KOp::XMul) {
        if (ints) {
            long long z = 0;
            if (OP == KOp::XAdd ? add_ovf(x, y, &z) : OP == KOp::XSub ? sub_ovf(x, y, &z) : mul_ovf(x, y, &z))
                R.bail = true;
            fr[kDenSlot] = 0;
            return z;
        }
        if constexpr (OP == KOp::XMul) return xratio((__int128)x * y, (__int128)xd * yd, fr, R);
        else {
            const __int128 a = (__int128)x * yd, b = (__int128)y * xd;
            return xratio(OP == KOp::XAdd ? a + b : a - b, (__int128)xd * yd, fr, R);
        }
    }
    else if constexpr (OP == KOp::XDiv) {
        if (y == 0) { R.bail = true; return 0; }
        return xratio((__int128)x * yd, (__int128)xd * y, fr, R);
    }
    else {
        const __int128 a = (__int128)x * yd, b = (__int128)y * xd;
        if constexpr (OP == KOp::XLt) return a < b;
        else if constexpr (OP == KOp::XLe) return a <= b;
        else if constexpr (OP == KOp::XGt) return a > b;
        else if constexpr (OP == KOp::XGe) return a >= b;
        else if constexpr (OP == KOp::XEq) return a == b;
        else return a != b;
    }
}
template <KOp OP>
int64_t xbinFn(const KNode* n, int64_t* fr, KRun& R) {
    const XPair p = xoperands(n, fr, R);
    return xapply<OP>(p.x, p.xd, p.y, p.yd, p.ints, fr, R);
}
template <KOp OP>
int64_t xstoreFn(const KNode* n, int64_t* fr, KRun& R) {
    const int64_t y = krun(n->a, fr, R);
    const int64_t yd = fr[kDenSlot];
    const int64_t xd = fr[n->slot + 1];
    constexpr KOp B = OP == KOp::XAddTo ? KOp::XAdd : OP == KOp::XSubTo ? KOp::XSub
                    : OP == KOp::XMulTo ? KOp::XMul : KOp::XDiv;
    const int64_t r = xapply<B>(fr[n->slot], xd ? xd : 1, y, yd ? yd : 1, !xd && !yd, fr, R);
    if (R.bail) return 0;
    fr[n->slot] = r;
    fr[n->slot + 1] = fr[kDenSlot];
    return r;
}
// `++` / `--`: an Int steps by 1, a Rat by its denominator (and stays reduced)
template <int D, bool POST>
int64_t xstepFn(const KNode* n, int64_t* fr, KRun& R) {
    const int64_t old = fr[n->slot], d = fr[n->slot + 1];
    long long z;
    if (D > 0 ? add_ovf(old, d ? d : 1, &z) : sub_ovf(old, d ? d : 1, &z)) { R.bail = true; return 0; }
    fr[n->slot] = z;
    fr[kDenSlot] = d;
    return POST ? old : z;
}
int64_t xofintFn(const KNode* n, int64_t* fr, KRun& R) { const int64_t v = krun(n->a, fr, R); fr[kDenSlot] = 0; return v; }
int64_t xnegFn(const KNode* n, int64_t* fr, KRun& R) {
    const int64_t v = krun(n->a, fr, R);
    if (v == INT64_MIN) { R.bail = true; return 0; }
    return -v;   // the operand's denominator stays in fr[kDenSlot]
}
int64_t xtruthFn(const KNode* n, int64_t* fr, KRun& R) { return krun(n->a, fr, R) != 0; }
int64_t xnumerFn(const KNode* n, int64_t* fr, KRun& R) { return krun(n->a, fr, R); }
int64_t xdenomFn(const KNode* n, int64_t* fr, KRun& R) { krun(n->a, fr, R); return fr[kDenSlot] ? fr[kDenSlot] : 1; }
Value ratValue(int64_t n, int64_t d) {
    Value v;
    v.t = VT::Rat;
    v.setRatParts(BigInt((long long)n), BigInt((long long)d));
    return v;
}
int64_t xtonumFn(const KNode* n, int64_t* fr, KRun& R) {
    const int64_t v = krun(n->a, fr, R), d = fr[kDenSlot];
    return dbits(d ? ratValue(v, d).toNum() : (double)v);
}
const std::string& sexactFn(const KNode* n, int64_t* fr, KRun& R) {
    std::string& out = R.sfr[n->slot];
    const int64_t v = krun(n->a, fr, R);
    out = fr[kDenSlot] ? ratValue(v, fr[kDenSlot]).toStr() : std::to_string(v);
    return out;
}
#endif

void compactUndo(KConts& cc);
// Log a write to container `ci` — unless it has been saved whole already
// whether a write to container `ci` still needs an entry: once the container
// is saved whole, none does — asked BEFORE the entry is built, since building
// one copies the element (all of a long string) and its key
inline bool logging(const KConts& cc, int ci) { return !(cc.savedList[ci] || cc.savedHash[ci]); }
inline void logWrite(KConts& cc, int ci, CUndo&& u) {
    if (!logging(cc, ci)) return;
    u.ci = (uint16_t)ci;
    cc.logged[ci] = 1;
    cc.undo.push_back(std::move(u));
    if (cc.undo.size() >= cc.check) compactUndo(cc);
}
// The log has grown: when it is longer than the containers it covers hold,
// save each of them as it was before the loop and stop logging them.
void compactUndo(KConts& cc) {
    size_t total = 0;
    for (size_t i = 0; i < cc.n; i++)
        if (cc.logged[i]) {
            const Value& c = *cc.conts[i];
            total += c.t == VT::Hash ? c.hash()->size() : c.arr()->size();
        }
    // compact once the log would take more room than a saved copy of the
    // containers it covers (an entry is larger than an element)
    const size_t worth = total * sizeof(Value) / sizeof(CUndo) + 1;
    if (cc.undo.size() < worth) { cc.check = std::max(cc.undo.size() + 1, std::min(cc.undo.size() * 2, worth)); return; }
    for (size_t i = 0; i < cc.n; i++)
        if (cc.logged[i]) {
            const Value& c = *cc.conts[i];
            if (c.t == VT::Hash) cc.savedHash[i].reset(new ValueHash(*c.hash()));
            else cc.savedList[i].reset(new ValueList(*c.arr()));
        }
    for (auto it = cc.undo.rbegin(); it != cc.undo.rend(); ++it) {
        if (auto* l = cc.savedList[it->ci].get()) {
            if (it->kind == CUndo::Elem) (*l)[it->idx] = std::move(it->old);
            else if (it->kind == CUndo::Pop) l->push_back(std::move(it->old));
            else l->resize(it->idx);
        }
        else if (auto* h = cc.savedHash[it->ci].get()) {
            if (it->kind == CUndo::HSet) { auto f = h->find(*it->key); if (f != h->end()) f->second = std::move(it->old); }
            else h->erase(*it->key);
        }
    }
    cc.undo.clear();
    cc.check = 1024;
}
// A bail's undo: the log replayed backwards, then every saved container put
// back IN PLACE (an element or an entry keeps its identity: a Proxy or a live
// Pair that holds one still reaches it)
void undoContainers(KConts& cc) {
    for (auto it = cc.undo.rbegin(); it != cc.undo.rend(); ++it) {
        switch (it->kind) {
            case CUndo::Elem: (*static_cast<ValueList*>(it->c))[it->idx] = std::move(it->old); break;
            case CUndo::Size: static_cast<ValueList*>(it->c)->resize(it->idx); break;
            case CUndo::HSet: *static_cast<Value*>(it->c) = std::move(it->old); break;
            case CUndo::Pop: static_cast<ValueList*>(it->c)->push_back(std::move(it->old)); break;
            case CUndo::HNew: static_cast<ValueHash*>(it->c)->erase(*it->key); break;
        }
    }
    cc.undo.clear();
    for (size_t i = 0; i < cc.n; i++) {
        if (auto* l = cc.savedList[i].get()) {
            ValueList& live = *cc.conts[i]->arr();
            live.resize(l->size());
            for (size_t j = 0; j < l->size(); j++) live[j] = std::move((*l)[j]);
        }
        else if (auto* h = cc.savedHash[i].get()) {
            ValueHash& live = *cc.conts[i]->hash();
            std::vector<std::string> added;   // (a loop never deletes a key: it can only add)
            for (auto& kv : live) if (h->find(kv.first) == h->end()) added.push_back(kv.first);
            for (auto& k : added) live.erase(k);
            for (auto& kv : *h) { auto f = live.find(kv.first); if (f != live.end()) f->second = kv.second; }
        }
    }
}

// Containers in place. contSlot finds the element a node names: null when it
// is absent (an index past the end, a missing key) and `write` is false, or
// on a bail. A write is logged before anything changes: a key or a stretch of
// array the store creates, then what the element held. (Inline in each node
// that asks: with the word forms beside it the compiler stopped doing so on
// its own, and a read of a list cost 16 instructions more.)
[[gnu::always_inline]] inline Value* contSlot(const KNode* n, int64_t* fr, KRun& R, bool write) {
    const Value& c = *R.cc->conts[n->lit];
    if (n->nargs & kCHash) {
        ValueHash& h = *c.hash();
        std::string& key = R.cc->key;
        if (n->nargs & kCStrKey) key = srun(n->a, fr, R);
        else {
            // an Int key is its decimal text, as hashSubKey makes it
            char buf[24];
            char* e = buf + sizeof buf;
            char* p = e;
            const int64_t v = krun(n->a, fr, R);
            uint64_t u = v < 0 ? 0 - (uint64_t)v : (uint64_t)v;
            do { *--p = char('0' + u % 10); u /= 10; } while (u);
            if (v < 0) *--p = '-';
            key.assign(p, (size_t)(e - p));
        }
        if (R.bail) return nullptr;
        auto it = h.find(key);
        if (it == h.end()) {
            if (!write) return nullptr;
            auto ins = h.emplace(key, Value::any());
            // (logged once the entry exists, for its key; nothing can bail in between)
            if (logging(*R.cc, (int)n->lit))
                logWrite(*R.cc, (int)n->lit, {CUndo::HNew, 0, &h, 0, &ins.first->first, Value()});
            return &ins.first->second;
        }
        if (write && logging(*R.cc, (int)n->lit)) logWrite(*R.cc, (int)n->lit, {CUndo::HSet, 0, &it->second, 0, &it->first, it->second});
        return &it->second;
    }
    ValueList& a = *c.arr();
    const int64_t i = krun(n->a, fr, R);
    if (R.bail) return nullptr;
    // a negative index is an error, and a store far past the end is the
    // generic path's to make
    if (i < 0 || (write && (uint64_t)i > a.size() + (size_t(1) << 20))) { R.bail = true; return nullptr; }
    if ((uint64_t)i >= a.size()) {
        if (!write) return nullptr;
        const size_t was = a.size();
        if (logging(*R.cc, (int)n->lit)) logWrite(*R.cc, (int)n->lit, {CUndo::Size, 0, &a, was, nullptr, Value()});
        a.resize((size_t)i + 1);
        for (size_t j = was; j <= (size_t)i; j++) a[j] = Value::hole();
    }
    if (write && logging(*R.cc, (int)n->lit)) logWrite(*R.cc, (int)n->lit, {CUndo::Elem, 0, &a, (size_t)i, nullptr, a[(size_t)i]});
    return &a[(size_t)i];
}
// …and the element a store may replace: a plain Int, Str, Num, Bool or Complex, or a hole.
// Anything else (a bound container, a typed value) bails — logged already,
// so the undo puts it back unchanged.
inline Value* contStore(const KNode* n, int64_t* fr, KRun& R) {
    Value* el = contSlot(n, fr, R, true);
    if (el && !plainIntValue(*el) && !plainStrValue(*el) && !plainNumValue(*el) && !plainBoolValue(*el) && !plainAnyValue(*el) &&
        !plainCxValue(*el)) {
        R.bail = true;
        return nullptr;
    }
    return el;
}
// A container that is words (an array that packed itself, or a `num` one): the
// word the node names, null out of range, which bails as a read of a hole or
// a store the generic path must make does
inline int64_t* contWord(const KNode* n, int64_t* fr, KRun& R) {
    const int64_t i = krun(n->a, fr, R);
    if (R.bail) return nullptr;
    const KConts::Words& w = R.cc->kw[n->lit];
    if ((uint64_t)i >= w.n) { R.bail = true; return nullptr; }
    return w.p + i;
}
// An element read by its index: the words' road first, then the boxed one,
// which is a function of its own (beside the other, its frame was paid for on
// every read of words) and checks the element. A hash is always boxed.
template <bool NUM>
int64_t boxedIn(const Value* el, KRun& R) {
    if (!el || !(NUM ? plainNumValue(*el) : plainIntValue(*el))) { R.bail = true; return 0; }
    return NUM ? dbits(el->n) : el->i;
}
template <bool NUM>
[[gnu::noinline]] int64_t cgetBoxed(const Value& c, int64_t i, KRun& R) {
    if (c.pk_ == PK::Packed) { R.bail = true; return 0; }   // (words, and past their end)
    const ValueList& a = *c.arr();
    return boxedIn<NUM>((uint64_t)i < a.size() ? &a[(size_t)i] : nullptr, R);
}
template <bool NUM>
int64_t cgetFn(const KNode* n, int64_t* fr, KRun& R) {
    const int64_t i = krun(n->a, fr, R);
    if (R.bail) return 0;
    const KConts::Words& w = R.cc->kw[n->lit];
    if ((uint64_t)i < w.n) return w.p[i];
    return cgetBoxed<NUM>(*R.cc->conts[n->lit], i, R);
}
template <bool NUM>
int64_t chgetFn(const KNode* n, int64_t* fr, KRun& R) { return boxedIn<NUM>(contSlot(n, fr, R, false), R); }
// an element of a container of Bools: a plain Bool, as 0 or 1 (a hole, an
// Int or anything else bails, as CGet bails on what is not an Int)
int64_t cbgetFn(const KNode* n, int64_t* fr, KRun& R) {
    if (R.cc->conts[n->lit]->pk_ == PK::Packed) { R.bail = true; return 0; }
    const Value* el = contSlot(n, fr, R, false);
    if (!el || !plainBoolValue(*el)) { R.bail = true; return 0; }
    return el->b ? 1 : 0;
}
// Whether a grid's row is a container the loop stores into (`my @r := @g[0]`,
// or a row pushed elsewhere): the walk's read of it may be of the element
// itself, not of what it held, so the kernel leaves such a loop to it.
bool rowWritten(const Value& row, KRun& R) {
    const void* const body = contBody(row);
    for (size_t i = 0; i < R.cc->n; i++)
        if (R.cc->info[i].written && contBody(*R.cc->conts[i]) == body) return true;
    return false;
}
// `at` is where the grid holds a row: a plain Array, or words, with the first
// of its elements in the row cache. False (and a bail) when it is no such row.
template <KT T>
[[gnu::noinline]] bool findRow(const KNode* n, const Value* at, KRun& R, KConts::Row& out) {
    const Value* row = at->deref();
    if (!row || row->t != VT::Array || (n->nargs && rowWritten(*row, R))) return !(R.bail = true);
    if (row->pk_ == PK::Packed) {
        if (T == KT::Bool || !plainPackedWords(*row, T == KT::Num)) return !(R.bail = true);
        out = {at, row->packed()->w.data(), nullptr, row->packed()->w.size()};
        return true;
    }
    if (!plainContainer(*row, false, true)) return !(R.bail = true);
    out = {at, nullptr, row->arr()->data(), row->arr()->size()};
    return true;
}
// a grid's element: a plain Int, Num or Bool, looked at on every read when it
// is boxed; a row or an element that is not there bails
template <KT T>
int64_t ggetFn(const KNode* n, int64_t* fr, KRun& R) {
    const ValueList& g = *R.cc->conts[n->lit]->arr();
    const int64_t i = krun(n->a, fr, R);
    if (R.bail) return 0;
    const int64_t j = krun(n->b, fr, R);
    if (R.bail) return 0;
    if ((uint64_t)i >= g.size()) { R.bail = true; return 0; }
    KConts& cc = *R.cc;
    if (!cc.rows) {   // (few enough that a short loop over a big grid does not pay for its size)
        size_t want = 16;
        while (want < g.size() && want < 256) want *= 2;
        cc.rows.reset(new KConts::Row[want]);
        cc.rowMask = want - 1;
    }
    const Value* const at = &g[(size_t)i];
    KConts::Row& row = cc.rows[((size_t)i + (size_t)n->lit * 61) & cc.rowMask];
    if (row.at != at && !findRow<T>(n, at, R, row)) return 0;
    if ((uint64_t)j >= row.n) { R.bail = true; return 0; }
    if (T != KT::Bool && row.p) return row.p[j];
    const Value& el = row.el[j];
    if (!(T == KT::Num ? plainNumValue(el) : T == KT::Bool ? plainBoolValue(el) : plainIntValue(el))) { R.bail = true; return 0; }
    return T == KT::Num ? dbits(el.n) : T == KT::Bool ? (int64_t)el.b : el.i;
}
const std::string& scgetFn(const KNode* n, int64_t* fr, KRun& R) {
    std::string& out = R.sfr[n->slot];
    const Value* el = contSlot(n, fr, R, false);
    if (!el || !plainStrValue(*el)) { R.bail = true; out.clear(); unshare(n->slot, R); return out; }
    out = el->s.str();
    R.cc->scow[n->slot] = el->s;
    return out;
}
// Stores into a container of Nums.
inline void putNum(Value* el, int64_t bits) {
    if (el->t == VT::Num) el->n = bitsd(bits);   // (a plain one: contStore)
    else *el = Value::number(bitsd(bits));
}
[[gnu::noinline]] int64_t cnsetBoxed(const KNode* n, int64_t* fr, KRun& R, int64_t v) {
    Value* el = contStore(n, fr, R);
    if (!el) return 0;
    putNum(el, v);
    return v;
}
int64_t cnsetFn(const KNode* n, int64_t* fr, KRun& R) {
    const int64_t v = krun(n->b, fr, R);
    if (R.bail) return 0;
    if (R.cc->conts[n->lit]->pk_ != PK::Packed) return cnsetBoxed(n, fr, R, v);
    int64_t* w = contWord(n, fr, R);
    if (!w) return 0;
    R.cc->words.note(w);
    *w = v;
    return v;
}
// `op=` and ++/-- on one. A hole starts from the operator's identity, an Int,
// so it holds a Num after a Num is added to it; after an Int or a Rat (and
// after a step) it would not, and `/=` has no identity: those bail (kCNotNum).
template <KOp OP>
int64_t cnmodFn(const KNode* n, int64_t* fr, KRun& R) {
    constexpr bool STEP = OP == KOp::CNPreInc || OP == KOp::CNPreDec || OP == KOp::CNPostInc || OP == KOp::CNPostDec;
    double v = OP == KOp::CNPreDec || OP == KOp::CNPostDec ? -1.0 : 1.0;
    if constexpr (!STEP) {
        v = bitsd(krun(n->b, fr, R));
        if (R.bail) return 0;
    }
    int64_t* word = nullptr;
    Value* el = nullptr;
    double old;
    if (const Value& c = *R.cc->conts[n->lit]; c.pk_ == PK::Packed) {
        word = contWord(n, fr, R);
        if (!word) return 0;
        old = bitsd(*word);
    }
    else {
        el = contStore(n, fr, R);
        if (!el) return 0;
        if (el->t == VT::Num) old = el->n;
        else if (el->t != VT::Any || (n->nargs & kCNotNum) || OP == KOp::CNDivTo) { R.bail = true; return 0; }
        else old = OP == KOp::CNMulTo ? 1.0 : 0.0;
    }
    constexpr KOp B = OP == KOp::CNSubTo ? KOp::NSub : OP == KOp::CNMulTo ? KOp::NMul : OP == KOp::CNDivTo ? KOp::NDiv : KOp::NAdd;
    const int64_t z = napply<B>(old, v, R);
    if (R.bail) return 0;
    if (word) { R.cc->words.note(word); *word = z; }
    else putNum(el, z);
    return OP == KOp::CNPostInc || OP == KOp::CNPostDec ? dbits(old) : z;
}
// A `my num @m[R;C]`'s element: its word, out of range a bail
inline int64_t* shapedWord(const KNode* n, int64_t* fr, KRun& R) {
    const int64_t i = krun(n->a, fr, R);
    if (R.bail) return nullptr;
    const int64_t j = krun(n->b, fr, R);
    if (R.bail) return nullptr;
    const KConts::Shaped& m = R.cc->shaped[n->lit];
    if ((uint64_t)i >= R.cc->kw[n->lit].n || (uint64_t)j >= m.cols) { R.bail = true; return nullptr; }
    return m.rows[i] + j;
}
int64_t mgetFn(const KNode* n, int64_t* fr, KRun& R) {
    const int64_t* w = shapedWord(n, fr, R);
    return w ? *w : 0;
}
template <KOp OP>
int64_t mstoreFn(const KNode* n, int64_t* fr, KRun& R) {
    int64_t v = krun(n->c, fr, R);
    if (R.bail) return 0;
    int64_t* w = shapedWord(n, fr, R);
    if (!w) return 0;
    if constexpr (OP != KOp::MSet) {
        constexpr KOp B = OP == KOp::MSubTo ? KOp::NSub : OP == KOp::MMulTo ? KOp::NMul : OP == KOp::MDivTo ? KOp::NDiv : KOp::NAdd;
        v = napply<B>(bitsd(*w), bitsd(v), R);
        if (R.bail) return 0;
    }
    R.cc->words.note(w);
    return *w = v;
}
int64_t cbsetFn(const KNode* n, int64_t* fr, KRun& R) {
    const int64_t v = krun(n->b, fr, R);
    if (R.bail) return 0;
    Value* el = contStore(n, fr, R);
    if (!el) return 0;
    if (el->t == VT::Bool) el->b = v != 0;
    else *el = Value::boolean(v != 0);
    return v != 0;
}
int64_t celemsFn(const KNode* n, int64_t*, KRun& R) {
    const Value& c = *R.cc->conts[n->lit];
    if (c.pk_ == PK::Packed) return (int64_t)c.packed()->w.size();   // (arr() would unpack it)
    return (n->nargs & kCHash) ? (int64_t)c.hash()->size() : (int64_t)c.arr()->size();
}
int64_t csetFn(const KNode* n, int64_t* fr, KRun& R) {
    const int64_t v = krun(n->b, fr, R);
    if (R.bail) return 0;
    if (const Value& c = *R.cc->conts[n->lit]; c.pk_ == PK::Packed) {
        int64_t* w = contWord(n, fr, R);
        if (!w) return 0;
        R.cc->words.note(w);
        *w = v;
        return v;
    }
    Value* el = contStore(n, fr, R);
    if (!el) return 0;
    *el = Value::integer(v);
    return v;
}
int64_t scsetFn(const KNode* n, int64_t* fr, KRun& R) {
    const std::string& v = srun(n->b, fr, R);
    if (R.bail) return 0;
    Value sv = storedStr(n->b, v, R);   // (before contSlot, which builds a hash key over a buffer of its own)
    Value* el = contStore(n, fr, R);
    if (!el) return 0;
    *el = std::move(sv);
    return 0;
}
// `op=` and ++/-- on an element: a hole or a missing key starts from the
// operator's identity (0, or 1 for `*=`), as the generic path's do
template <KOp OP>
int64_t cmodFn(const KNode* n, int64_t* fr, KRun& R) {
    int64_t v = 0;
    if constexpr (OP == KOp::CAddTo || OP == KOp::CSubTo || OP == KOp::CMulTo) {
        v = krun(n->b, fr, R);
        if (R.bail) return 0;
    }
    int64_t* word = nullptr;
    Value* el = nullptr;
    if (const Value& c = *R.cc->conts[n->lit]; c.pk_ == PK::Packed) {
        word = contWord(n, fr, R);
        if (!word) return 0;
    }
    else {
        el = contStore(n, fr, R);
        if (!el) return 0;
    }
    // (a postfix one answers that identity too: `my $x; $x++` is 0)
    const bool hole = el && el->t == VT::Any;
    if (el && !hole && el->t != VT::Int) { R.bail = true; return 0; }   // (contStore lets any plain element be replaced; this one is read)
    const int64_t old = word ? *word : hole ? (OP == KOp::CMulTo ? 1 : 0) : el->i;
    long long z = 0;
    bool ovf;
    if constexpr (OP == KOp::CAddTo) ovf = add_ovf(old, v, &z);
    else if constexpr (OP == KOp::CSubTo) ovf = sub_ovf(old, v, &z);
    else if constexpr (OP == KOp::CMulTo) ovf = mul_ovf(old, v, &z);
    else if constexpr (OP == KOp::CPreInc || OP == KOp::CPostInc) ovf = add_ovf(old, 1, &z);
    else ovf = sub_ovf(old, 1, &z);
    if (ovf) { R.bail = true; return 0; }
    if (word) { R.cc->words.note(word); *word = z; }
    else *el = Value::integer(z);
    return (OP == KOp::CPostInc || OP == KOp::CPostDec) ? old : z;
}
int64_t csappFn(const KNode* n, int64_t* fr, KRun& R) {
    // (a copy: the store below may write the very string `v` was read from)
    std::string v = srun(n->b, fr, R);
    if (R.bail) return 0;
    Value* el = contStore(n, fr, R);
    if (!el) return 0;
    if (el->t == VT::Any) { *el = storedStr(n->b, v, R); return 0; }
    if (el->t != VT::Str) { R.bail = true; return 0; }
    // appended in place: the element's own text, detached once from any
    // other Value that shares it, then grown, not rebuilt each time
    if (allAscii(v)) el->s += v;
    else nfcAppendCow(el->s, v);   // (renormalized where the two meet, the element's NFC flag kept)
    return 0;
}
template <KT T>
int64_t cpushFn(const KNode* n, int64_t* fr, KRun& R) {
    const int64_t v = krun(n->a, fr, R);
    if (R.bail) return 0;
    ValueList& a = *R.cc->conts[n->lit]->arr();
    logWrite(*R.cc, (int)n->lit, {CUndo::Size, 0, &a, a.size(), nullptr, Value()});
    a.push_back(T == KT::Num ? Value::number(bitsd(v)) : T == KT::Bool ? Value::boolean(v != 0) : Value::integer(v));
    return 0;
}
// `.pop`: one from an empty Array is a Failure, which the walk makes
inline bool popped(const KNode* n, KRun& R, bool (*plain)(const Value&), Value& out) {
    if (R.bail) return false;
    ValueList& a = *R.cc->conts[n->lit]->arr();
    if (a.empty() || !plain(a.back())) { R.bail = true; return false; }
    out = a.back();
    if (logging(*R.cc, (int)n->lit)) {
        // (off first: the log may be compacted here, from the container as it now is)
        const size_t at = a.size() - 1;
        a.pop_back();
        logWrite(*R.cc, (int)n->lit, {CUndo::Pop, 0, &a, at, nullptr, out});
    }
    else a.pop_back();
    return true;
}
int64_t cpopFn(const KNode* n, int64_t*, KRun& R) {
    Value v;
    return popped(n, R, [](const Value& x) { return plainIntValue(x); }, v) ? v.i : 0;
}
int64_t cnpopFn(const KNode* n, int64_t*, KRun& R) {
    Value v;
    return popped(n, R, [](const Value& x) { return plainNumValue(x); }, v) ? dbits(v.n) : 0;
}
int64_t cbpopFn(const KNode* n, int64_t*, KRun& R) {
    Value v;
    return popped(n, R, [](const Value& x) { return plainBoolValue(x); }, v) && v.b;
}
const std::string& scpopFn(const KNode* n, int64_t*, KRun& R) {
    std::string& out = R.sfr[n->slot];
    Value v;
    if (!popped(n, R, [](const Value& x) { return plainStrValue(x); }, v)) { out.clear(); unshare(n->slot, R); return out; }
    out = v.s.str();
    unshare(n->slot, R);
    return out;
}
// A container of Complexes: each a plain one, read, replaced, stepped by
// `op=`, pushed and popped
int64_t cxgetFn(const KNode* n, int64_t* fr, KRun& R) {
    if (R.cc->conts[n->lit]->pk_ == PK::Packed) { R.bail = true; return 0; }
    const Value* el = contSlot(n, fr, R, false);
    if (!el || !plainCxValue(*el)) { R.bail = true; return 0; }
    return cput(cxOfValue(*el), fr);
}
inline int64_t putCx(Value* el, Cx z, int64_t* fr) {
    if (el->t == VT::Complex) { el->n = z.re; el->imM() = z.im; }   // (a plain one: contStore)
    else *el = Value::complex(z.re, z.im);
    return cput(z, fr);
}
int64_t cxsetFn(const KNode* n, int64_t* fr, KRun& R) {
    const Cx z = crun(n->b, fr, R);
    if (R.bail) return 0;
    if (R.cc->conts[n->lit]->pk_ == PK::Packed) { R.bail = true; return 0; }
    Value* el = contStore(n, fr, R);
    return el ? putCx(el, z, fr) : 0;
}
// (a hole starts from the operator's identity, an Int, and `/=` has none)
template <KOp OP>
int64_t cxmodFn(const KNode* n, int64_t* fr, KRun& R) {
    const bool real = n->nargs & kCReal;
    Cx b;
    if (real) b = {drun(n->b, fr, R), 0.0};
    else b = crun(n->b, fr, R);
    if (R.bail) return 0;
    if (R.cc->conts[n->lit]->pk_ == PK::Packed) { R.bail = true; return 0; }
    Value* el = contStore(n, fr, R);
    if (!el) return 0;
    if (el->t != VT::Complex) {
        if (el->t != VT::Any || real || OP == KOp::CXDivTo) { R.bail = true; return 0; }
        return putCx(el, OP == KOp::CXAddTo ? cxAddR(b, 0.0) : OP == KOp::CXSubTo ? cxRSub(0.0, b) : cxMulR(b, 1.0), fr);
    }
    const Cx a = cxOfValue(*el);
    if (real && OP == KOp::CXDivTo && b.re == 0.0) { R.bail = true; return 0; }
    return putCx(el, OP == KOp::CXAddTo ? (real ? cxAddR(a, b.re) : cxAdd(a, b)) : OP == KOp::CXSubTo ? (real ? cxSubR(a, b.re) : cxSub(a, b))
                     : OP == KOp::CXMulTo ? (real ? cxMulR(a, b.re) : cxMul(a, b)) : real ? cxDivR(a, b.re) : cxDiv(a, b), fr);
}
int64_t cxpushFn(const KNode* n, int64_t* fr, KRun& R) {
    const Cx z = crun(n->a, fr, R);
    if (R.bail) return 0;
    ValueList& a = *R.cc->conts[n->lit]->arr();
    logWrite(*R.cc, (int)n->lit, {CUndo::Size, 0, &a, a.size(), nullptr, Value()});
    a.push_back(Value::complex(z.re, z.im));
    return 0;
}
int64_t cxpopFn(const KNode* n, int64_t* fr, KRun& R) {
    Value v;
    return popped(n, R, [](const Value& x) { return plainCxValue(x); }, v) ? cput(cxOfValue(v), fr) : 0;
}
int64_t bailFn(const KNode*, int64_t*, KRun& R) { R.bail = true; return 0; }
const std::string& sbailFn(const KNode*, int64_t*, KRun& R) {
    static const std::string none;
    R.bail = true;
    return none;
}
// An object made as its `.new` makes it (plainFillRun, the arguments being
// the slots): nothing of the program runs, so a bail only drops it.
int64_t omakeFn(const KNode* n, int64_t* fr, KRun& R) {
    if (R.bail) return 0;
    const MakePlan& m = *n->mk;
    auto od = makePayload<ObjectData>();
    od->cls = m.cls;
    const size_t ns = m.plan.slots.size();
    od->attrs.reserve(ns);
    for (size_t i = 0; i < ns; i++) {
        const PlainFill::Slot& s = m.plan.slots[i];
        const VAttr& a = m.src[i];
        Value v;
        if (a.t == KT::Void || !s.takesArg) v = s.dflt;
        else if (a.t == KT::Int) v = Value::integer(fr[a.slot]);
        else if (a.t == KT::Num) v = Value::number(bitsd(fr[a.slot]));
        else if (a.t == KT::Bool) v = Value::boolean(fr[a.slot] != 0);
        else if (a.t == KT::Cx) v = cxValue(fr[a.slot], fr[a.slot + 1]);
        else {
            v = Value::integer(fr[a.slot]);
#if RAKUPP_HAS_INT128
            if (fr[a.slot + 1]) v = ratValue(fr[a.slot], fr[a.slot + 1]);
#endif
        }
        v.readonly = v.immutableBind = false;
        od->attrs.addFresh(s.key, s.hash, std::move(v));
    }
    od->attrs.adoptLayoutFilled(m.plan.lid, ns);
    R.cc->ofr[n->slot] = Value::object(od);
    return 0;
}
int64_t ocopyFn(const KNode* n, int64_t*, KRun& R) {
    R.cc->ofr[n->slot] = R.cc->ofr[n->lit];
    return 0;
}
int64_t opushFn(const KNode* n, int64_t*, KRun& R) {
    if (R.bail) return 0;
    ValueList& a = *R.cc->conts[n->lit]->arr();
    logWrite(*R.cc, (int)n->lit, {CUndo::Size, 0, &a, a.size(), nullptr, Value()});
    a.push_back(R.cc->ofr[n->slot]);
    return 0;
}
int64_t scpushFn(const KNode* n, int64_t* fr, KRun& R) {
    const std::string& t = srun(n->a, fr, R);
    if (R.bail) return 0;
    Value v = storedStr(n->a, t, R);
    ValueList& a = *R.cc->conts[n->lit]->arr();
    logWrite(*R.cc, (int)n->lit, {CUndo::Size, 0, &a, a.size(), nullptr, Value()});
    a.push_back(std::move(v));
    return 0;
}

void link(KNode* n) {
    if (!n) return;
    link(n->a); link(n->b); link(n->c);
    if (n->kids) for (int i = 0; i < n->nargs; i++) link(n->kids[i]);
    const int l = n->a ? kindOf(n->a) : kX, r = n->b ? kindOf(n->b) : kX;
    switch (n->op) {
        case KOp::Param: n->fn = paramFn; break;
        case KOp::Lit: n->fn = litFn; break;
        case KOp::Add: n->fn = binPick<KOp::Add>(l, r); break;
        case KOp::Sub: n->fn = binPick<KOp::Sub>(l, r); break;
        case KOp::Mul: n->fn = binPick<KOp::Mul>(l, r); break;
        case KOp::Div: n->fn = binFn<KOp::Div, kX, kX>; break;
        case KOp::Mod: n->fn = binFn<KOp::Mod, kX, kX>; break;
        case KOp::DivBy: n->fn = binFn<KOp::DivBy, kX, kX>; break;
        case KOp::Lt: n->fn = binPick<KOp::Lt>(l, r); break;
        case KOp::Le: n->fn = binPick<KOp::Le>(l, r); break;
        case KOp::Gt: n->fn = binPick<KOp::Gt>(l, r); break;
        case KOp::Ge: n->fn = binPick<KOp::Ge>(l, r); break;
        case KOp::Eq: n->fn = binPick<KOp::Eq>(l, r); break;
        case KOp::Ne: n->fn = binPick<KOp::Ne>(l, r); break;
        case KOp::Neg: n->fn = negFn; break;
        case KOp::Not: n->fn = notFn; break;
        case KOp::And: n->fn = andFn; break;
        case KOp::Or: n->fn = orFn; break;
        case KOp::Cond: n->fn = condFn; break;
        case KOp::If: n->fn = ifFn; break;
        case KOp::Ret: n->fn = retFn; break;
        case KOp::Inl: n->fn = inlFn; break;
        case KOp::Seq: n->fn = seqFn; break;
        case KOp::Call:
            n->fn = n->callee->nframe > n->nargs ? callFnL
                  : n->nargs == 1 ? callFn<1> : n->nargs == 2 ? callFn<2> : n->nargs == 3 ? callFn<3>
                                                                                           : callFn<0>;
            break;
        case KOp::Set: n->fn = storePick<KOp::Set>(l); break;
        case KOp::AddTo: n->fn = storePick<KOp::AddTo>(l); break;
        case KOp::SubTo: n->fn = storePick<KOp::SubTo>(l); break;
        case KOp::MulTo: n->fn = storePick<KOp::MulTo>(l); break;
        case KOp::PreInc: n->fn = stepFn<1, false>; break;
        case KOp::PreDec: n->fn = stepFn<-1, false>; break;
        case KOp::PostInc: n->fn = stepFn<1, true>; break;
        case KOp::PostDec: n->fn = stepFn<-1, true>; break;
        case KOp::For: n->fn = forFn; break;
        case KOp::While: n->fn = whileFn; break;
        case KOp::Repeat: n->fn = repeatFn; break;
        case KOp::Last: n->fn = lastFn; break;
        case KOp::Next: n->fn = nextFn; break;
        case KOp::Given: n->fn = givenFn; break;
        case KOp::SGiven: n->fn = sgivenFn; break;
        case KOp::When: n->fn = whenFn; break;
        case KOp::CLoop: n->fn = cloopFn; break;
        case KOp::SInt: n->sfn = sintFn; break;
        case KOp::SCond: n->sfn = scondFn; break;
        case KOp::SInl: n->sfn = sinlFn; break;
        case KOp::SSeq: n->sfn = sseqFn; break;
        case KOp::Chars: n->fn = n->a->op == KOp::SVar ? charsVarFn : charsFn; break;
        case KOp::SVar: n->sfn = svarFn; break;
        case KOp::SLit: n->sfn = slitFn; break;
        case KOp::SCat: n->sfn = scatFn; break;
        case KOp::SSet: n->fn = ssetFn; break;
        case KOp::SApp: n->fn = sappFn; break;
        case KOp::SEq: n->fn = scmpFn<KOp::SEq>; break;
        case KOp::SNe: n->fn = scmpFn<KOp::SNe>; break;
        case KOp::SLt: n->fn = scmpFn<KOp::SLt>; break;
        case KOp::SLe: n->fn = scmpFn<KOp::SLe>; break;
        case KOp::SGt: n->fn = scmpFn<KOp::SGt>; break;
        case KOp::SGe: n->fn = scmpFn<KOp::SGe>; break;
        case KOp::NAdd: n->fn = nbinPick<KOp::NAdd>(l, r); break;
        case KOp::NSub: n->fn = nbinPick<KOp::NSub>(l, r); break;
        case KOp::NMul: n->fn = nbinPick<KOp::NMul>(l, r); break;
        case KOp::NDiv: n->fn = nbinPick<KOp::NDiv>(l, r); break;
        case KOp::NPow: n->fn = nbinFn<KOp::NPow, kX, kX>; break;
        case KOp::NLt: n->fn = nbinPick<KOp::NLt>(l, r); break;
        case KOp::NLe: n->fn = nbinPick<KOp::NLe>(l, r); break;
        case KOp::NGt: n->fn = nbinPick<KOp::NGt>(l, r); break;
        case KOp::NGe: n->fn = nbinPick<KOp::NGe>(l, r); break;
        case KOp::NEq: n->fn = nbinPick<KOp::NEq>(l, r); break;
        case KOp::NNe: n->fn = nbinPick<KOp::NNe>(l, r); break;
        case KOp::NNeg: n->fn = nnegFn; break;
        case KOp::NSqrt: n->fn = nsqrtFn; break;
        case KOp::NAbs: n->fn = nabsFn; break;
        case KOp::NAddTo: n->fn = nstorePick<KOp::NAddTo>(l); break;
        case KOp::NSubTo: n->fn = nstorePick<KOp::NSubTo>(l); break;
        case KOp::NMulTo: n->fn = nstorePick<KOp::NMulTo>(l); break;
        case KOp::NDivTo: n->fn = nstorePick<KOp::NDivTo>(l); break;
        case KOp::NPreInc: n->fn = nstepFn<1, false>; break;
        case KOp::NPreDec: n->fn = nstepFn<-1, false>; break;
        case KOp::NPostInc: n->fn = nstepFn<1, true>; break;
        case KOp::NPostDec: n->fn = nstepFn<-1, true>; break;
        case KOp::NOfInt: n->fn = nofintFn; break;
        case KOp::NRand: n->fn = nrandFn; break;
        case KOp::NWhole: n->fn = nwholeFn; break;
        case KOp::NTruth: n->fn = ntruthFn; break;
        case KOp::SNum: n->sfn = snumFn; break;
        case KOp::Pow: n->fn = binFn<KOp::Pow, kX, kX>; break;
        case KOp::Min: n->fn = binPick<KOp::Min>(l, r); break;
        case KOp::Max: n->fn = binPick<KOp::Max>(l, r); break;
        case KOp::Gcd: n->fn = binFn<KOp::Gcd, kX, kX>; break;
        case KOp::Lcm: n->fn = binFn<KOp::Lcm, kX, kX>; break;
        case KOp::BAnd: n->fn = binPick<KOp::BAnd>(l, r); break;
        case KOp::BOr: n->fn = binPick<KOp::BOr>(l, r); break;
        case KOp::BXor: n->fn = binPick<KOp::BXor>(l, r); break;
        case KOp::Shl: n->fn = binFn<KOp::Shl, kX, kX>; break;
        case KOp::Shr: n->fn = binFn<KOp::Shr, kX, kX>; break;
        case KOp::Abs: n->fn = absFn; break;
        case KOp::Sign: n->fn = signFn; break;
        case KOp::IsPrime: n->fn = isPrimeFn; break;
        case KOp::Ord: n->fn = ordFn; break;
        case KOp::OrdAt: n->fn = ordAtFn; break;
        case KOp::Uc: n->sfn = caseFn<true>; break;
        case KOp::Lc: n->sfn = caseFn<false>; break;
        case KOp::Substr: n->sfn = substrFn; break;
        case KOp::CGet: n->fn = n->nargs & kCHash ? chgetFn<false> : cgetFn<false>; break;
        case KOp::GGet: n->fn = ggetFn<KT::Int>; break;
        case KOp::GNGet: n->fn = ggetFn<KT::Num>; break;
        case KOp::CBGet: n->fn = cbgetFn; break;
        case KOp::GBGet: n->fn = ggetFn<KT::Bool>; break;
        case KOp::CNGet: n->fn = n->nargs & kCHash ? chgetFn<true> : cgetFn<true>; break;
        case KOp::CNSet: n->fn = cnsetFn; break;
        case KOp::CNAddTo: n->fn = cnmodFn<KOp::CNAddTo>; break;
        case KOp::CNSubTo: n->fn = cnmodFn<KOp::CNSubTo>; break;
        case KOp::CNMulTo: n->fn = cnmodFn<KOp::CNMulTo>; break;
        case KOp::CNDivTo: n->fn = cnmodFn<KOp::CNDivTo>; break;
        case KOp::CNPreInc: n->fn = cnmodFn<KOp::CNPreInc>; break;
        case KOp::CNPreDec: n->fn = cnmodFn<KOp::CNPreDec>; break;
        case KOp::CNPostInc: n->fn = cnmodFn<KOp::CNPostInc>; break;
        case KOp::CNPostDec: n->fn = cnmodFn<KOp::CNPostDec>; break;
        case KOp::CNPush: n->fn = cpushFn<KT::Num>; break;
        case KOp::CNPop: n->fn = cnpopFn; break;
        case KOp::CBSet: n->fn = cbsetFn; break;
        case KOp::MGet: n->fn = mgetFn; break;
        case KOp::MSet: n->fn = mstoreFn<KOp::MSet>; break;
        case KOp::MAddTo: n->fn = mstoreFn<KOp::MAddTo>; break;
        case KOp::MSubTo: n->fn = mstoreFn<KOp::MSubTo>; break;
        case KOp::MMulTo: n->fn = mstoreFn<KOp::MMulTo>; break;
        case KOp::MDivTo: n->fn = mstoreFn<KOp::MDivTo>; break;
        case KOp::CBPush: n->fn = cpushFn<KT::Bool>; break;
        case KOp::CBPop: n->fn = cbpopFn; break;
        case KOp::SCGet: n->sfn = scgetFn; break;
        case KOp::CElems: n->fn = celemsFn; break;
        case KOp::CSet: n->fn = csetFn; break;
        case KOp::SCSet: n->fn = scsetFn; break;
        case KOp::CAddTo: n->fn = cmodFn<KOp::CAddTo>; break;
        case KOp::CSubTo: n->fn = cmodFn<KOp::CSubTo>; break;
        case KOp::CMulTo: n->fn = cmodFn<KOp::CMulTo>; break;
        case KOp::CPreInc: n->fn = cmodFn<KOp::CPreInc>; break;
        case KOp::CPreDec: n->fn = cmodFn<KOp::CPreDec>; break;
        case KOp::CPostInc: n->fn = cmodFn<KOp::CPostInc>; break;
        case KOp::CPostDec: n->fn = cmodFn<KOp::CPostDec>; break;
        case KOp::CSApp: n->fn = csappFn; break;
        case KOp::CPush: n->fn = cpushFn<KT::Int>; break;
        case KOp::SCPush: n->fn = scpushFn; break;
        case KOp::CPop: n->fn = cpopFn; break;
        case KOp::SCPop: n->sfn = scpopFn; break;
        case KOp::Bail: n->fn = bailFn; break;
        case KOp::SBail: n->sfn = sbailFn; break;
        case KOp::OMake: n->fn = omakeFn; break;
        case KOp::OCopy: n->fn = ocopyFn; break;
        case KOp::OPush: n->fn = opushFn; break;
        case KOp::XVar: n->fn = xvarFn; break;
        case KOp::XLit: n->fn = xlitFn; break;
        case KOp::XSet: n->fn = xsetFn; break;
        case KOp::NFn: n->fn = nfnFn; break;
        case KOp::CxMake: n->fn = cxmakeFn; break;
        case KOp::CxOfNum: n->fn = cxofnumFn; break;
        case KOp::CxRe: n->fn = cxreFn; break;
        case KOp::CxIm: n->fn = cximFn; break;
        case KOp::CxAbs: n->fn = cxabsFn; break;
        case KOp::CxConj: n->fn = cxconjFn; break;
        case KOp::CxNeg: n->fn = cxnegFn; break;
        case KOp::CxTimesI: n->fn = cxtimesiFn; break;
        case KOp::CxTruth: n->fn = cxtruthFn; break;
        case KOp::CxFn: n->fn = cxfnFn; break;
        case KOp::CxCis: n->fn = cxcisFn; break;
        case KOp::SCx: n->sfn = scxFn; break;
        case KOp::CXGet: n->fn = cxgetFn; break;
        case KOp::CXSet: n->fn = cxsetFn; break;
        case KOp::CXPush: n->fn = cxpushFn; break;
        case KOp::CXPop: n->fn = cxpopFn; break;
        case KOp::CxAdd: n->fn = cxbinFn<KOp::CxAdd>; break;
        case KOp::CxSub: n->fn = cxbinFn<KOp::CxSub>; break;
        case KOp::CxMul: n->fn = cxbinFn<KOp::CxMul>; break;
        case KOp::CxDiv: n->fn = cxbinFn<KOp::CxDiv>; break;
        case KOp::CxAddR: n->fn = cxbinFn<KOp::CxAddR>; break;
        case KOp::CxSubR: n->fn = cxbinFn<KOp::CxSubR>; break;
        case KOp::CxRSub: n->fn = cxbinFn<KOp::CxRSub>; break;
        case KOp::CxMulR: n->fn = cxbinFn<KOp::CxMulR>; break;
        case KOp::CxDivR: n->fn = cxbinFn<KOp::CxDivR>; break;
        case KOp::CxPow: n->fn = cxbinFn<KOp::CxPow>; break;
        case KOp::CxPowR: n->fn = cxbinFn<KOp::CxPowR>; break;
        case KOp::CxEq: n->fn = cxbinFn<KOp::CxEq>; break;
        case KOp::CxNe: n->fn = cxbinFn<KOp::CxNe>; break;
        case KOp::CxAddTo: n->fn = cxstoreFn<KOp::CxAddTo>; break;
        case KOp::CxSubTo: n->fn = cxstoreFn<KOp::CxSubTo>; break;
        case KOp::CxMulTo: n->fn = cxstoreFn<KOp::CxMulTo>; break;
        case KOp::CxDivTo: n->fn = cxstoreFn<KOp::CxDivTo>; break;
        case KOp::CxAddRTo: n->fn = cxstoreFn<KOp::CxAddRTo>; break;
        case KOp::CxSubRTo: n->fn = cxstoreFn<KOp::CxSubRTo>; break;
        case KOp::CxMulRTo: n->fn = cxstoreFn<KOp::CxMulRTo>; break;
        case KOp::CxDivRTo: n->fn = cxstoreFn<KOp::CxDivRTo>; break;
        case KOp::CXAddTo: n->fn = cxmodFn<KOp::CXAddTo>; break;
        case KOp::CXSubTo: n->fn = cxmodFn<KOp::CXSubTo>; break;
        case KOp::CXMulTo: n->fn = cxmodFn<KOp::CXMulTo>; break;
        case KOp::CXDivTo: n->fn = cxmodFn<KOp::CXDivTo>; break;
#if RAKUPP_HAS_INT128
        case KOp::XOfInt: n->fn = xofintFn; break;
        case KOp::XAdd: n->fn = xbinFn<KOp::XAdd>; break;
        case KOp::XSub: n->fn = xbinFn<KOp::XSub>; break;
        case KOp::XMul: n->fn = xbinFn<KOp::XMul>; break;
        case KOp::XDiv: n->fn = xbinFn<KOp::XDiv>; break;
        case KOp::XNeg: n->fn = xnegFn; break;
        case KOp::XLt: n->fn = xbinFn<KOp::XLt>; break;
        case KOp::XLe: n->fn = xbinFn<KOp::XLe>; break;
        case KOp::XGt: n->fn = xbinFn<KOp::XGt>; break;
        case KOp::XGe: n->fn = xbinFn<KOp::XGe>; break;
        case KOp::XEq: n->fn = xbinFn<KOp::XEq>; break;
        case KOp::XNe: n->fn = xbinFn<KOp::XNe>; break;
        case KOp::XAddTo: n->fn = xstoreFn<KOp::XAddTo>; break;
        case KOp::XSubTo: n->fn = xstoreFn<KOp::XSubTo>; break;
        case KOp::XMulTo: n->fn = xstoreFn<KOp::XMulTo>; break;
        case KOp::XDivTo: n->fn = xstoreFn<KOp::XDivTo>; break;
        case KOp::XPreInc: n->fn = xstepFn<1, false>; break;
        case KOp::XPreDec: n->fn = xstepFn<-1, false>; break;
        case KOp::XPostInc: n->fn = xstepFn<1, true>; break;
        case KOp::XPostDec: n->fn = xstepFn<-1, true>; break;
        case KOp::XTruth: n->fn = xtruthFn; break;
        case KOp::SExact: n->sfn = sexactFn; break;
        case KOp::XNumer: n->fn = xnumerFn; break;
        case KOp::XDenom: n->fn = xdenomFn; break;
        case KOp::XToNum: n->fn = xtonumFn; break;
#else
        default: break;   // never built: no exact numbers without 128-bit integers
#endif
    }
}

// The binary-operator shadow test the typed fast paths use (binaryShadowMaybe
// in InterpreterCore.cpp).
// `op` is the name the node was written with (noteOp records Binary::written()).
bool opShadowed(const std::string& op) {
    return g_lexShadowMask.load(std::memory_order_relaxed) && lexShadowPossible(op);
}

// An argument the kernel may take as its number alone.
inline bool plainIntArg(const Value& v) {
    return v.t == VT::Int && !v.x_ && v.pk_ == PK::None && !v.natBits() && !v.natSigned && !v.natFloat &&
           !v.b && !v.isList && !v.objKeyed && !v.namedArg && v.enumName().empty() && v.enumType().empty() &&
           v.hashKind.empty() && v.s.empty();
}
// …and one an `int` parameter takes as its number: that, or a native int's own value
inline bool nativeIntArg(const Value& v) {
    if (v.natBits() == 0) return plainIntArg(v);
    return v.natBits() == 64 && v.natSigned && !v.natFloat && v.t == VT::Int && !v.x_ && v.pk_ == PK::None &&
           !v.b && !v.isList && !v.objKeyed && !v.namedArg && v.enumName().empty() && v.enumType().empty() &&
           v.hashKind.empty() && v.s.empty();
}

const bool g_noKernels = [] {
    const char* e = std::getenv("RAKUPP_NO_KERNELS");
    // the race detector (RAKUPP_RACE, RAKUPP_RACE_TRACE) has no hooks in a
    // kernel's native loop, so it runs without them (read here, not through
    // g_race: another file's static, not yet initialized)
    const char* r = std::getenv("RAKUPP_RACE");
    const char* t = std::getenv("RAKUPP_RACE_TRACE");
    return (e && *e && *e != '0') || (r && *r && *r != '0') || (t && *t);
}();
// RAKUPP_KERNEL_TRACE=1: name each routine as its kernel is decided (stderr)
const bool g_kernelTrace = [] {
    const char* e = std::getenv("RAKUPP_KERNEL_TRACE");
    return e && *e && *e != '0';
}();

std::mutex g_compileMu;
// …and whether THIS thread holds it, compiling (see awaitKernelVerdict)
thread_local bool t_compiling = false;
struct CompilingHere {
    CompilingHere() { t_compiling = true; }
    ~CompilingHere() { t_compiling = false; }
};
// A routine another thread is compiling right now (state 2): wait for its
// verdict — the compile holds g_compileMu until the state settles — instead
// of running the whole call interpreted. 1 call in 10 at N=4 lost its kernel
// that way when four workers made the first call at once.
signed char awaitKernelVerdict(std::atomic<signed char>& state) {
    signed char st = state.load(std::memory_order_acquire);
    if (t_compiling) return st;   // this thread's own compile: not one to wait for
    for (int i = 0; st == 2 && i < 64; i++) {
        { std::lock_guard<std::mutex> lk(g_compileMu); }
        st = state.load(std::memory_order_acquire);
        if (st == 2) std::this_thread::yield();   // (a borrowed kernel is settled without the lock)
    }
    return st;
}
// LoopStmt::loopKernelTries' high bit: a compile declined only because other
// threads were live, so entries while they are skip it until they are gone
constexpr unsigned char kThreadsDeclined = 0x80;

// Stmt::kernelHome's "this body can never be a kernel"
void* const kNeverKernel = reinterpret_cast<void*>(uintptr_t(1));

// A compiled loop kernel, owned by its ForStmt (loopKernel) and never freed:
// like the AST it hangs from, it lives as long as the program.
struct LKernel {
    IKernel k;                 // the nodes; k.body is the loop; k.graph the sub kernels it calls
    std::vector<LOuter> outer; // the program's variables it copies, in slot order of discovery
    std::vector<LCont> conts;  // the program's containers it uses in place
    std::vector<std::pair<std::string, Callable*>> calls;   // `&name` → the routine, found from the loop's scope
    int nint = 0, nstr = 0;
    std::vector<Stmt*> exits;  // the loop's own `return`s, and the slot that says which ended it (LoopCx)
    int exitSlot = -1;
    std::vector<std::string> binOps;
    bool usesPrefix = false;
    bool usesMethods = false;
    std::vector<std::string> builtins;
    std::atomic<unsigned char> bails{0};
    // objects held as slots: the class names it resolved and the methods it
    // compiled in place, under the symbol generation it was compiled in
    struct ClassFact { std::string name, subKey, termKey; ClassInfo* ci; uint64_t serial; PlainFill plan; bool readOnly = false; };
    std::vector<ClassFact> classes;
    std::vector<ObjFact> facts;
    std::vector<PickFact> picks;
    std::vector<Value> inlined;
    std::vector<LAlias> aliases;
    std::vector<BodyCall> bodyCalls;
    std::vector<std::pair<const Callable*, std::shared_ptr<Env>>> homes;
    bool alone = false;             // (LCont::alone)
    std::vector<LOuterObj> oobjs;   // objects of the program it reads, their attributes copied in at entry
    int nobj = 0;                   // object slots
    std::vector<std::unique_ptr<MakePlan>> makes;
    std::atomic<uint64_t> symGen{0};
};

// The kernel slot of a loop statement: a `for` over an integer Range, a
// `while` / `until`, or a C-style `loop`.
PublishedOnce<void*>* loopSlot(Stmt* s, DecidedOnce<unsigned char>*& tries) {
    switch (s->kind) {
        case NK::ForStmt: { auto* f = static_cast<ForStmt*>(s); tries = &f->loopKernelTries; return &f->loopKernel; }
        case NK::WhileStmt: { auto* w = static_cast<WhileStmt*>(s); tries = &w->loopKernelTries; return &w->loopKernel; }
        case NK::LoopStmt: { auto* l = static_cast<LoopStmt*>(s); tries = &l->loopKernelTries; return &l->loopKernel; }
        case NK::RepeatStmt: { auto* r = static_cast<RepeatStmt*>(s); tries = &r->loopKernelTries; return &r->loopKernel; }
        default: return nullptr;
    }
}

// The frame slots 0 and 1 hold a top-level loop's bounds and 2 its variable.
constexpr int kLoSlot = 0, kHiSlot = 1, kVarSlot = 2;

// The container a free name of the loop denotes HERE, found as Env::find finds
// it, with the frame that owns it.
Value* outerCell(Env* env, const std::string& name, Env** owner) {
    Value* raw = env->findRaw(name, owner);
    return raw ? raw->deref() : nullptr;
}

// A container the kernel will STORE to must be one a plain store is exactly
// right for: every trait below makes the generic store do something more (a
// type or `where` check, a coercion, a default, a native width, an `is rw`
// write-through, a readonly refusal), and the write-back does none of it.
// Is `name` declared with the very type the kernel's slot holds (`my Int $hi`
// for an Int slot)? Every store the kernel makes keeps that type — a change is
// refused when it compiles — so the declared constraint always holds.
bool slotTypeDeclared(const EnvExtras& x, const std::string& name, KT t) {
    auto di = x.varDefault.find(name);
    if (di == x.varDefault.end() || x.varDefaultUntyped.count(name)) return false;
    auto ti = x.varDefaultType.find(name);
    const Value& ty = ti != x.varDefaultType.end() ? ti->second : di->second;
    if (ty.t != VT::Type) return false;   // (the reset value matters not: no kernel stores Nil)
    const std::string_view n = ty.s.str();
    return (t == KT::Int && n == "Int") || (t == KT::Num && n == "Num") || (t == KT::Str && n == "Str") || (t == KT::Cx && n == "Complex");
}

bool writableCell(const Value& v, Env* owner, const std::string& name, KT t = KT::Void) {
    if (v.readonly || v.immutableBind || v.itemized || v.pairValRO) return false;
    if (owner && owner->ex) {
        const EnvExtras& x = *owner->ex;
        if ((x.varDefault.count(name) && !slotTypeDeclared(x, name, t)) || x.varCoerce.count(name) || x.varDynamic.count(name) ||
            x.varSmiley.count(name) || x.varWhere.count(name) || x.varConstant.count(name) ||
            x.varValueBound.count(name) || x.rwLinks.count(name) || x.rwDirect.count(name) ||
            x.rwRoots.count(name) || x.rwSynced.count(name) || x.rwDead.count(name) ||
            x.rwCelled.count(name))
            return false;
    }
    return true;
}

// All or nothing: the kernels one compile built link to each other, so they
// are published together or not at all. `asker` is the routine whose call
// started it (settled for good when it fails; the others may still qualify on
// their own), null for a loop.
void finishSession(Compiler& cc, bool ok, const Callable* asker) {
    for (auto* k : cc.session) {
        if (ok && !k->failed) {
            collectGraph(k, k->graph);
            link(k->body);
            k->binOps = cc.ops;
            k->usesPrefix = cc.prefix;
            k->owner->ci().intKernel.state.store(1, std::memory_order_release);
        }
        else {
            k->owner->ci().intKernel.k.store(nullptr, std::memory_order_release);
            k->owner->ci().intKernel.state.store(k->owner == asker ? 0 : -1, std::memory_order_release);
            delete k;
        }
    }
}

// Are the routines a kernel graph calls still the ones it was compiled
// against, and none of them wrapped? (Checked at each entry: a `my &g` can be
// re-assigned and a sub re-bound, which a compiled call would not see.)
// `root`'s own calls are resolved from `rootScope`, the scope of the closure
// ENTERING it: every closure of one body shares its kernel (CodeInfo), so the
// one that compiled it, whose scope root->scope is, may be another closure, or
// gone. (Its self-call entry is that closure too: the caller asks about the
// entering one's wrappers.)
bool callsBound(Interpreter& I, const std::vector<IKernel*>& graph, const IKernel* root = nullptr, Env* rootScope = nullptr) {
    for (auto* g : graph) {
        if (g->multi && !multiHolds(I, *g)) return false;
        for (auto* o : g->calleeOwners)
            if ((!root || o != root->owner) && !o->cold().wrappers.empty()) return false;
        Env* const scope = g == root && !g->multi ? rootScope : g->scope;
        for (auto& kc : g->calls) {
            const Value* f = scope ? scope->find(kc.first) : nullptr;
            if (!f || f->t != VT::Code || f->code() != kc.second) return false;
        }
    }
    return true;
}

}  // namespace

void intKernelFree(void* k) { delete static_cast<IKernel*>(k); }

bool Interpreter::tryIntKernel(Callable& c, ValueList& args, int callDepth, Value& out) {
    if (g_noKernels || g_traceStmts || ratnum::recording) return false;
    signed char st = c.ci().intKernel.state.load(std::memory_order_acquire);
    if (st == 2) st = awaitKernelVerdict(c.ci().intKernel.state);
    if (st == 0 || st == 2) return false;
    if (st < 0) {
        // most routines fail the static test: settle those without the lock
        const bool multi = c.ci().isMultiDispatcher;
        if (multi ? !multiShape(c) : !kernelShape(c)) { c.ci().intKernel.state.store(0, std::memory_order_relaxed); return false; }
        // a closure made from a body that already has a kernel (or never
        // will) takes that verdict: closures are rebuilt from the AST on
        // every evaluation, and compiling each one cost more than it ran
        if (void* h = multi ? nullptr : (*c.ci().body)[0]->kernelHome.get()) {
            if (h == kNeverKernel) { c.ci().intKernel.state.store(0, std::memory_order_relaxed); return false; }
            signed char expect = -1;
            if (c.ci().intKernel.state.compare_exchange_strong(expect, 2, std::memory_order_acq_rel)) {
                c.ci().intKernel.borrowed.store(true, std::memory_order_relaxed);
                c.ci().intKernel.k.store(h, std::memory_order_relaxed);
                c.ci().intKernel.state.store(1, std::memory_order_release);
                if (g_kernelTrace)
                    std::fprintf(stderr, "kernel: %s shared\n", c.ci().name.empty() ? "<anon>" : c.ci().name.c_str());
            }
            else if (expect == 2) awaitKernelVerdict(c.ci().intKernel.state);   // another thread is deciding
        }
        std::unique_lock<std::mutex> lk(g_compileMu, std::defer_lock);
        st = c.ci().intKernel.state.load(std::memory_order_acquire);
        if (st < 0) {
            lk.lock();
            st = c.ci().intKernel.state.load(std::memory_order_acquire);
        }
        if (st < 0) {
            CompilingHere ch;
            Compiler cc;
            cc.global = global_.get();
            cc.interp = this;
            if (liveWorkers_.load(std::memory_order_acquire) == 0) cc.constants = &constantNames_;
            IKernel* root = nullptr;
            const bool ok = cc.compileSub(c, root) && root == static_cast<IKernel*>(c.ci().intKernel.k.load());
            finishSession(cc, ok, &c);
            if (!ok && c.ci().intKernel.state.load() != 0) c.ci().intKernel.state.store(0, std::memory_order_release);
            // what depends on the body alone is shared through its AST: a
            // kernel that calls nothing, or a verdict the syntax gave
            if (multi) {}
            else if (ok && root->callees.empty()) {
                if ((*c.ci().body)[0]->kernelHome.publish(root) == root) c.ci().intKernel.borrowed.store(true, std::memory_order_relaxed);
            }
            else if (!ok && !cc.resolveFailed)
                (*c.ci().body)[0]->kernelHome.publish(kNeverKernel);
            if (g_kernelTrace)
                std::fprintf(stderr, "kernel: %s %s\n", c.ci().name.empty() ? "<anon>" : c.ci().name.c_str(),
                             ok ? "compiled" : "declined");
            st = c.ci().intKernel.state.load(std::memory_order_acquire);
        }
        if (st == 2) {   // another thread's compile, under way: its verdict
            if (lk.owns_lock()) lk.unlock();
            st = awaitKernelVerdict(c.ci().intKernel.state);
        }
        if (st != 1) return false;
    }
    auto* k = static_cast<IKernel*>(c.ci().intKernel.k.load(std::memory_order_acquire));
    if (!k || args.size() != (size_t)k->nparams || (k->multi && k->owner != &c)) return false;
    int64_t a[kMaxFrame];
    for (size_t i = 0; i < args.size(); i++) {
        if (!((k->natParams >> i) & 1 ? nativeIntArg(args[i]) : plainIntArg(args[i]))) return false;
        a[i] = args[i].i;
    }
    if (!c.cold().wrappers.empty() ||
        !callsBound(*this, k->graph, k, c.closure ? c.closure.get() : global_.get())) return false;
    for (auto& op : k->binOps)
        if (opShadowed(op)) return false;
    if ((k->usesPrefix && g_userPrefixShadow.load(std::memory_order_relaxed)) || kernelTypeNameTaken()) return false;   // (…or a scope bound `Int` or its kin: a kernel reads those names as the core types)
    // the generic path's own limits (DepthGuard): bail where it would refuse,
    // and it will refuse with its own error. (Recorded here when no guarded
    // frame has run yet: a sub called from the mainline declined until one
    // had, so only a RECURSIVE sub ever got its kernel at the top level.)
    KRun R;
    R.stackFloor = kernelStackFloor(stackHere());
    R.depthLeft = kCallDepthBackstop - callDepth - 1;
    if (R.depthLeft <= 0) return false;
    const int64_t v = krun(k->body, a, R);
    if (R.bail) {
        if (g_kernelTrace)
            std::fprintf(stderr, "kernel: %s bailed\n", c.ci().name.empty() ? "<anon>" : c.ci().name.c_str());
        // a kernel that keeps bailing (its numbers outgrow int64) stops trying
        const unsigned char b = c.ci().intKernel.bails.load(std::memory_order_relaxed);
        if (b >= 8) c.ci().intKernel.state.store(0, std::memory_order_release);
        else c.ci().intKernel.bails.store((unsigned char)(b + 1), std::memory_order_relaxed);
        return false;
    }
    if (c.ci().intKernel.bails.load(std::memory_order_relaxed)) c.ci().intKernel.bails.store(0, std::memory_order_relaxed);
    out = Value::integer(v);
    return true;
}

// A loop statement run as a loop kernel: a `for` over an integer Range with
// `lo .. hi` already worked out (`var` its loop variable, `$_` when it names
// none), or a `while` / `until`, or a C-style `loop` whose init has already
// run. False: nothing ran and nothing changed — run the loop the ordinary way.
// Was the loop's last refusal for what its variables held? Then one iteration
// may have settled them (`my $t; for ^N { $t = K.new }`), and the loop asks once more.
bool Interpreter::loopKernelWaits(Stmt* loop) {
    DecidedOnce<unsigned char>* tries = nullptr;
    PublishedOnce<void*>* slot = loopSlot(loop, tries);
    return slot && !slot->get() && *tries && !(*tries & kThreadsDeclined);
}

bool Interpreter::tryLoopKernel(Stmt* loop, const std::string& var, long long lo, long long hi, const ChainPlan* chain) {
    const bool isFor = loop->kind == NK::ForStmt;
    // (`--cnp` sites see only the loops a kernel declines: the kernel
    // is asked first, and it caches a refusal)
    if (g_noKernels || g_traceStmts || ratnum::recording || (isFor && lo > hi)) return false;
    // The kernel holds the loop's variables in its frame until the loop is
    // done. While another thread is live (PARALLEL-SCALING-PLAN P5) it may
    // hold only variables no other thread can reach, checked at entry below;
    // a loop over a container stays out meanwhile, since another thread may
    // hold the same Array, and a compile that only that refused waits for the
    // threads to be gone before it is tried again.
    const bool threads = liveWorkers_.load(std::memory_order_acquire) > 0 ||
                         cuedLoads_.load(std::memory_order_acquire) > 0;
    DecidedOnce<unsigned char>* tries = nullptr;
    PublishedOnce<void*>* slot = loopSlot(loop, tries);
    if (!slot) return false;
    void* h = slot->get();
    if (h == kNeverKernel) return false;
    if (!h && threads && (*tries & kThreadsDeclined)) return false;
    Env* env = tctx().cur.get();
    if (!h) {
        // Decided on the first entry, from the syntax and from the types the
        // loop's variables hold now. Body checks that do not depend on the
        // values come first, so a loop that can never qualify says so for good.
        std::lock_guard<std::mutex> lk(g_compileMu);
        CompilingHere ch;
        if (!threads && (*tries & kThreadsDeclined)) *tries = (unsigned char)(*tries & ~kThreadsDeclined);
        if (!(h = slot->get())) {
            LKernel* lk2 = nullptr;
            LoopCx cx;
            Compiler cc;
            KNode* body = nullptr;
            KNode* root = nullptr;
            // A second compile (or more) when the first finds an Int variable
            // that is given a Rat: it then holds an exact slot from the start.
            // …or an object that leaves the loop by its name: the name then
            // holds the object itself from its declaration on.
            std::vector<std::string> promote, boxed;
            for (int attempt = 0;; attempt++) {
                lk2 = new LKernel;
                cx = LoopCx{};
                cx.promote = promote;
                cx.boxed = boxed;
                cx.env = env;
                cx.threads = threads;
                cx.interp = this;
                cx.nint = 3;   // a `for`'s bounds and loop variable
                cx.loops = 1;
                cc = Compiler{};
                cc.global = global_.get();
                cc.interp = this;
                if (!threads) cc.constants = &constantNames_;
                cc.L = &cx;
                body = root = nullptr;
                if (chain) {   // a `.map`/`.grep` chain (ChainKernel.cpp): the loop it is
                    cx.scopes.push_back({{std::string(), KT::Int, kVarSlot, true}});
                    cx.usesMethods = true;   // (the core's `.map`, `.grep`, `.sum`: an augment declines it at entry)
                    body = cc.lchain(lk2->k, *chain, 0, kVarSlot);
                    if (body) {
                        KNode* loLeaf = lk2->k.node(KOp::Param); loLeaf->slot = kLoSlot;
                        KNode* hiLeaf = lk2->k.node(KOp::Param); hiLeaf->slot = kHiSlot;
                        root = lk2->k.node(KOp::For);
                        root->slot = kVarSlot; root->a = loLeaf; root->b = hiLeaf; root->c = body;
                    }
                }
                else if (isFor) {
                    auto* fs = static_cast<ForStmt*>(loop);
                    cx.scopes.push_back({{var, KT::Int, kVarSlot, true}});
                    cx.inModifier = fs->modifier;
                    if (fs->asExpr || fs->destructure || fs->rwVars || (!fs->params.empty() && !countedForParam(fs)) ||
                        fs->emptyPointy || fs->hyper || fs->vars.size() > 1 || !fs->label.empty())
                        cx.why = "a `for` of this shape";
                    else {
                        bool traits = false;
                        for (auto tr : fs->varTraits) traits = traits || tr;
                        if (traits) cx.why = "an `is rw` / `is raw` loop variable";
                        else body = cc.lbody(lk2->k, fs->body.get(), !fs->modifier);
                    }
                    if (body) {
                        KNode* loLeaf = lk2->k.node(KOp::Param); loLeaf->slot = kLoSlot;
                        KNode* hiLeaf = lk2->k.node(KOp::Param); hiLeaf->slot = kHiSlot;
                        root = lk2->k.node(KOp::For);
                        root->slot = kVarSlot; root->a = loLeaf; root->b = hiLeaf; root->c = body;
                    }
                }
                else if (loop->kind == NK::WhileStmt) {
                    // the condition declares nothing the kernel could keep (a `my`
                    // there belongs to the enclosing block, after the loop too)
                    auto* ws = static_cast<WhileStmt*>(loop);
                    cx.scopes.emplace_back();
                    if (ws->asExpr || !ws->var.empty() || !ws->params.empty() || !ws->label.empty())
                        cx.why = "a `while` of this shape";
                    else {
                        KT ct;
                        cx.inModifier = true;
                        KNode* cn = cc.cexpr(lk2->k, nullptr, ws->cond.get(), ct);
                        if (cn && (ct == KT::Str || ct == KT::Void)) { cn = nullptr; cx.why = "a Str as a condition"; }
                        if (cn && ws->isUntil) { KNode* nn = lk2->k.node(KOp::Not); nn->a = cn; cn = nn; }
                        // (`STMT while COND`: the statement has no block of its own)
                        cx.inModifier = ws->modifier;
                        if (cn) body = cc.lbody(lk2->k, ws->body.get(), !ws->modifier);
                        cx.inModifier = false;
                        if (body) { root = lk2->k.node(KOp::While); root->a = cn; root->c = body; }
                    }
                }
                else if (loop->kind == NK::RepeatStmt) {
                    auto* rs = static_cast<RepeatStmt*>(loop);
                    cx.scopes.emplace_back();
                    if (!rs->var.empty() || !rs->label.empty() || !rs->cond) cx.why = "a `repeat` of this shape";
                    else {
                        KT ct;
                        cx.inModifier = true;
                        KNode* cn = cc.cexpr(lk2->k, nullptr, rs->cond.get(), ct);
                        cx.inModifier = false;
                        if (cn && (ct == KT::Str || ct == KT::Void)) { cn = nullptr; cx.why = "a Str as a condition"; }
                        if (cn && rs->isUntil) { KNode* nn = lk2->k.node(KOp::Not); nn->a = cn; cn = nn; }
                        if (cn) body = cc.lbody(lk2->k, rs->body.get(), true);
                        if (body) { root = lk2->k.node(KOp::Repeat); root->a = cn; root->c = body; }
                    }
                }
                else {
                    // `loop (INIT; COND; STEP)`: the interpreter has run INIT, so
                    // what it declared is a variable of the program by now
                    auto* ls = static_cast<LoopStmt*>(loop);
                    cx.scopes.emplace_back();
                    if (ls->asExpr || !ls->label.empty()) cx.why = "a `loop` of this shape";
                    else {
                        KT ct = KT::Int, st = KT::Int;
                        KNode* cn = nullptr;
                        KNode* sn = nullptr;
                        bool ok = true;
                        cx.inModifier = true;
                        if (ls->cond) {
                            cn = cc.cexpr(lk2->k, nullptr, ls->cond.get(), ct);
                            ok = cn && ct != KT::Str && ct != KT::Void;
                        }
                        if (ok && ls->incr) {
                            sn = cc.expr(lk2->k, nullptr, ls->incr.get(), false, st);
                            ok = sn && st != KT::Str;
                        }
                        cx.inModifier = false;
                        if (ok) body = cc.lbody(lk2->k, ls->body.get(), true);
                        else if (cx.why.empty()) cx.why = "a `loop` header of this kind";
                        if (body) { root = lk2->k.node(KOp::CLoop); root->a = cn; root->b = sn; root->c = body; }
                    }
                }
                if (body || !cx.again || attempt >= 4) break;
                promote = cx.promote;
                boxed = cx.boxed;
                finishSession(cc, false, nullptr);
                delete lk2;
            }
            // A grid's rows are Arrays a store could reach by another name: in a
            // loop that also stores into a container, each read of one asks
            // whether its row is such an Array (rowWritten).
            if (root) {
                bool grid = false, wrote = false;
                for (auto& ct : cx.conts) { grid = grid || ct.grid; wrote = wrote || ct.written; }
                for (auto& ct : cx.conts)   // (`$p = …` in the loop: another object's container from then on)
                    if (ct.oobj >= 0 && cx.oobjs[ct.oobj].dirty >= 0) { root = body = nullptr; cx.why = "a container of an object the loop replaces"; }
                if (root && grid && wrote) for (KNode* n : cx.gridReads) n->nargs = kGWrote;
            }
            // the sub kernels the body calls were compiled with it
            finishSession(cc, body != nullptr, nullptr);
            // a body nothing can be compiled for is settled for good; one that
            // met a value of another type (or a name not yet bound) may be
            // tried again on a later entry — but not on every one
            if (!root) {
                const bool valueDependent = cx.why.find("holds neither") != std::string::npos ||
                                            cx.why.find("not in scope") != std::string::npos ||
                                            cx.why.find("holds none of its class") != std::string::npos;
                if (g_kernelTrace)
                    std::fprintf(stderr, "kernel: loop at line %d declined: %s\n", loop->line,
                                 cx.why.empty() ? "?" : cx.why.c_str());
                delete lk2;
                if (cx.why.find("while other threads are live") != std::string::npos) {
                    *tries = (unsigned char)(*tries | kThreadsDeclined);
                    return false;
                }
                if (valueDependent) {
                    const unsigned char t = *tries & ~kThreadsDeclined;
                    *tries = (unsigned char)(t + 1);
                    if (t + 1 < 4) return false;
                }
                slot->publish(kNeverKernel);
                return false;
            }
            link(root);
            lk2->k.body = root;
            // the loop's own calls resolve from the scope it runs in, which is
            // a different frame at every entry: checked there (below), not
            // through k.scope
            lk2->calls = std::move(lk2->k.calls);
            lk2->k.calls.clear();
            lk2->k.scope = nullptr;
            collectGraph(&lk2->k, lk2->k.graph);
            lk2->outer = std::move(cx.outer);
            lk2->conts = std::move(cx.conts);
            lk2->nint = cx.nint;
            lk2->nstr = cx.nstr;
            lk2->exits = std::move(cx.exits);
            lk2->exitSlot = cx.exitSlot;
            lk2->binOps = cc.ops;
            lk2->usesPrefix = cc.prefix;
            lk2->usesMethods = cx.usesMethods;
            lk2->builtins = std::move(cx.builtins);
            for (auto& d : cx.classes) {
                bool have = false;
                for (auto& n : lk2->classes) have = have || n.name == d.first->name;
                if (!have)
                    lk2->classes.push_back({d.first->name, "&" + d.first->name, "&term:<" + d.first->name + ">", d.second,
                                            d.second->serial, *plainFillPlan(*d.second)});
            }
            for (auto& oo : cx.oobjs) {   // (their classes: found from the object, not by a name)
                bool have = false;
                for (auto& n : lk2->classes) have = have || n.ci == oo.ci;
                if (!have) lk2->classes.push_back({oo.ci->name, "", "", oo.ci, oo.serial, *plainFillPlan(*oo.ci), oo.readOnly});
            }
            lk2->oobjs = std::move(cx.oobjs);
            lk2->nobj = cx.nobj;
            lk2->makes = std::move(cx.makes);
            lk2->facts = std::move(cx.facts);
            lk2->picks = std::move(cx.picks);
            lk2->inlined = cx.inlined;
            lk2->aliases = std::move(cx.aliases);
            lk2->bodyCalls = std::move(cx.bodyCalls);
            lk2->homes = std::move(cx.homes);
            for (auto& ct : lk2->conts) lk2->alone = lk2->alone || ct.alone;
            lk2->symGen.store(g_symbolGen.load(std::memory_order_relaxed), std::memory_order_relaxed);
            slot->publish(lk2);
            h = lk2;
            if (g_kernelTrace)
                std::fprintf(stderr, "kernel: loop at line %d compiled (%zu variable(s))%s\n", loop->line,
                             lk2->outer.size(), threads ? " while other threads are live" : "");
        }
        if (h == kNeverKernel) return false;
    }
    auto* L = static_cast<LKernel*>(h);
    auto notEntered = [&](const char* why, const std::string& name = std::string()) {
        if (g_kernelTrace)
            std::fprintf(stderr, "kernel: loop at line %d not entered: %s%s%s\n", loop->line, why,
                         name.empty() ? "" : " ", name.c_str());
        return false;
    };
    for (auto& op : L->binOps)
        if (opShadowed(op)) return notEntered("the program shadows operator", op);
    for (auto& kc : L->calls) {
        const Value* f = env->find(kc.first);
        if (!f || f->t != VT::Code || f->code() != kc.second)
            return notEntered("a call that finds another routine:", kc.first);
    }
    if (!callsBound(*this, L->k.graph)) return notEntered("a sub it calls is wrapped or re-bound");
    for (auto& b : L->builtins) if (builtinWrapped(b)) return notEntered("a wrapped built-in:", b);
    if (L->usesPrefix && g_userPrefixShadow.load(std::memory_order_relaxed))
        return notEntered("the program declares a prefix operator");
    if (L->usesMethods && touched(Touch::Ext)) return notEntered("a built-in type is augmented"); if (kernelTypeNameTaken()) return notEntered("a scope bound a core type's name");
    if (!L->classes.empty()) {
        // The classes it holds objects of are still what their names find
        // from this entry's scope, and no method it compiled in place is
        // wrapped. When a class, role or subset has been declared since the
        // facts were last looked at (the symbol generation), they are looked
        // at again: each class's fill and each method it resolved.
        if (threads || anyRevSwitch_ || haveCustomHows_.load(std::memory_order_relaxed))
            return notEntered("objects held as slots while threads are live, or under a custom metaobject");
        for (auto& cf : L->classes)
            if (!cf.subKey.empty() && kernelClassIn(*this, env, cf.name, cf.subKey, cf.termKey) != cf.ci)
                return notEntered("a name that finds another class:", cf.name);
        const uint64_t gen = g_symbolGen.load(std::memory_order_relaxed);
        if (gen != L->symGen.load(std::memory_order_relaxed)) {
            for (auto& cf : L->classes) {
                const PlainFill* pf = cf.ci->serial == cf.serial && cf.ci->shadowsAttrs <= 0 ? plainFillPlan(*cf.ci) : nullptr;
                if (!pf || !(pf->ok || cf.readOnly) || !pf->same(cf.plan)) return notEntered("a class that has changed:", cf.name);
            }
            for (auto& f : L->facts) {
                Callable* mc = nullptr;
                if (objMethodOf(*this, f.ci, f.name, f.nargs, mc) != f.kind || mc != f.mc)
                    return notEntered("a method that has changed:", f.name);
            }
        }
    }
    if (!L->inlined.empty()) {
        for (auto& mv : L->inlined)
            if (!mv.code()->cold().wrappers.empty()) return notEntered("a routine it compiled in place is wrapped");
        // …and the candidates it settled are still the ones a dispatch would choose
        const uint64_t gen = g_symbolGen.load(std::memory_order_relaxed);
        const bool moved = gen != L->symGen.load(std::memory_order_relaxed);
        for (auto& pf : L->picks)
            if (!pickHolds(*this, pf, moved)) return notEntered("a multi whose choice has changed");
        // …and each body still closes over the scope its names were found in
        for (auto& h : L->homes)
            if (h.first->closure != h.second) return notEntered("a routine it compiled in place has another scope");
        for (auto& bc : L->bodyCalls) {
            const Value* f = bc.scope->find(bc.key);
            if (!f || f->t != VT::Code || f->code() != bc.c) return notEntered("a call that finds another routine:", bc.key);
        }
    }
    if (!L->classes.empty() || !L->inlined.empty())
        L->symGen.store(g_symbolGen.load(std::memory_order_relaxed), std::memory_order_relaxed);
    // The program's variables, found again for THIS entry: each must still
    // hold the type its slots were compiled for, each one written must be a
    // plain container, and no two names may share a container (the kernel
    // would keep two copies of it).
    const size_t no = L->outer.size();
    Value* stackCells[16];
    std::unique_ptr<Value*[]> heapCells;
    Value** cells = no <= 16 ? stackCells : (heapCells.reset(new Value*[no]), heapCells.get());
    for (size_t i = 0; i < no; i++) {
        const LOuter& o = L->outer[i];
        Env* owner = nullptr;
        Value* cell = outerCell(o.scope ? o.scope : env, o.name, &owner);
        if (!cell) return notEntered("no variable", o.name);
        if (threads) {   // before anything reads it: another thread may be writing it
            std::string why;
            if (!cellPrivate(owner, cell, &why))
                return notEntered("while other threads are live:", o.name + " may be shared (" + why + ")");
        }
        if (o.nat ? !(o.t == KT::Int ? nativeInt64Value(*cell) : o.t == KT::Num ? nativeNum64Value(*cell) : plainStrValue(*cell))
            : o.t == KT::Int ? !plainIntValue(*cell) : o.t == KT::Num ? !plainNumValue(*cell)
            : o.t == KT::Exact ? !(plainIntValue(*cell) || plainRatValue(*cell))
            : o.t == KT::Bool ? !plainBoolValue(*cell) : o.t == KT::Cx ? !plainCxValue(*cell) : !plainStrValue(*cell))
            return notEntered("a value of another type in", o.name);
        if (o.written && !writableCell(*cell, owner, o.name, o.nat ? KT::Void : o.t))
            return notEntered("a container a plain store would not honour:", o.name);
        for (size_t j = 0; j < i; j++)
            if (cells[j] == cell) return notEntered("two names for one container:", o.name);
        cells[i] = cell;
    }
    // …and its containers: still plain ones (two names for one container are
    // fine here — every write goes to the container itself)
    const size_t nc = L->conts.size();
    if (threads && nc) return notEntered("while other threads are live: a container,", L->conts[0].name);
    Value* stackConts[8];
    std::unique_ptr<Value*[]> heapConts;
    Value** conts = nc <= 8 ? stackConts : (heapConts.reset(new Value*[nc]), heapConts.get());
    for (size_t i = 0; i < nc; i++) {
        Env* owner = nullptr;
        Value* cell = nullptr;
        if (const int oi = L->conts[i].oobj; oi >= 0) {   // an object's: its class is asked about below
            const Value* ov = outerCell(env, L->oobjs[oi].name, &owner);
            if (ov && ov->t == VT::Object && ov->obj())
                if (auto it = ov->obj()->attrs.find(L->conts[i].attr); it != ov->obj()->attrs.end() && it->second.deref() == &it->second)
                    cell = &it->second;
        }
        else cell = outerCell(L->conts[i].scope ? L->conts[i].scope : env, L->conts[i].name, &owner);
        if (!cell) return notEntered("no container", L->conts[i].name);
        cell->packedSettle();
        const LCont& lc = L->conts[i];
        // (a loop that pushes takes the Array as a list: a push may move the
        // words a store's undo log and a read point into)
        const auto words = [&] { return !lc.hash && ((lc.elem == KT::Int && plainPackedWords(*cell, false)) ||
                                                     (lc.elem == KT::Num && plainPackedWords(*cell, true))); };
        if (lc.pushed && words() && cell->packed()->selfPacked) { (void)cell->arr(); cell->packedSettle(); }
        if (lc.shaped ? !shapedNums(*cell) : !plainContainer(*cell, lc.hash) && (lc.pushed || !words()))
            return notEntered("a container of another kind:", lc.name);
        conts[i] = cell;
    }
    // (`@a[0] = @b.pop` with the two one Array: the walk has the element before the
    // pop; and one a push takes as a list may have been packed under another name too, asked above)
    for (size_t i = 0; i < nc; i++) {
        conts[i]->packedSettle();
        for (size_t j = 0; j < i; j++)   // (a grid the loop stores into by another name, too: KConts::rows)
            if ((L->alone || (L->conts[i].grid && L->conts[j].written) || (L->conts[j].grid && L->conts[i].written)) &&
                conts[j]->t == conts[i]->t && contBody(*conts[j]) == contBody(*conts[i]))
                return notEntered("two names for one container:", L->conts[i].name);
    }
    for (auto& al : L->aliases) {
        Env* owner = nullptr;
        const Value* cell = outerCell(al.scope ? al.scope : env, al.name, &owner);
        const Value* at = (al.cont ? conts : cells)[al.at];
        if (cell != at && !(al.cont && cell && cell->t == at->t && contBody(*cell) == contBody(*at)))
            return notEntered("two names no longer of one variable:", al.name);
    }
    // …and the objects it reads: each still an instance of the class it was
    // compiled for, each attribute it has a slot for still of that type
    const size_t nobj = L->oobjs.size();
    ObjectData* objs[8];
    Value* ocells[8];
    bool owrites = false;
    for (size_t i = 0; i < nobj; i++) {
        const LOuterObj& oo = L->oobjs[i];
        Env* owner = nullptr;
        Value* cell = outerCell(env, oo.name, &owner);
        ocells[i] = cell;
        if (oo.dirty >= 0) {
            owrites = true;
            if (!cell || !writableCell(*cell, owner, oo.name))
                return notEntered("a container a plain store would not honour:", oo.name);
        }
        ObjectData* od = cell && cell->t == VT::Object ? cell->obj() : nullptr;
        if (!od || od->cls.get() != oo.ci || oo.ci->serial != oo.serial || od->hasBoxed)
            return notEntered("an object of another class in", oo.name);
        for (auto& a : oo.o.attrs) {
            if (a.t == KT::Void) continue;
            auto it = od->attrs.find(a.name);
            if (it == od->attrs.end() || plainKT(it->second) != a.t) return notEntered("an attribute of another type in", oo.name);
        }
        objs[i] = od;
    }
    // (one the loop assigns keeps its own copy of the attributes: no second name for its container)
    for (size_t i = 0; owrites && i < nobj; i++)
        for (size_t j = 0; j < i; j++)
            if (ocells[j] == ocells[i]) return notEntered("two names for one container:", L->oobjs[i].name);
    // …and one it writes the attributes of is no other name's object
    bool awrites = false;
    for (size_t i = 0; i < nobj; i++) awrites = awrites || !L->oobjs[i].wr.empty();
    for (size_t i = 0; awrites && i < nobj; i++)
        for (size_t j = 0; j < i; j++)
            if (objs[j] == objs[i]) return notEntered("two names for one object:", L->oobjs[i].name);
    int64_t stackInts[33];   // kDenSlot first
    std::unique_ptr<int64_t[]> heapInts;
    int64_t* fr = 1 + (L->nint <= 32 ? stackInts : (heapInts.reset(new int64_t[L->nint + 1]), heapInts.get()));
    // (the string slots too: inline for a few)
    std::string stackStrs[8];
    std::unique_ptr<std::string[]> heapStrs;
    std::string* strs = L->nstr <= 8 ? stackStrs : (heapStrs.reset(new std::string[L->nstr]), heapStrs.get());
    CowStr stackCows[8];
    std::unique_ptr<CowStr[]> heapCows;
    CowStr* scow = L->nstr <= 8 ? stackCows : (heapCows.reset(new CowStr[L->nstr]), heapCows.get());
    int64_t stackInfo[16];
    std::unique_ptr<int64_t[]> heapInfo;
    int64_t* sinfo = L->nstr <= 16 ? stackInfo : (heapInfo.reset(new int64_t[L->nstr]), heapInfo.get());
    std::fill(sinfo, sinfo + L->nstr, -1);
    signed char stackNfc[16];
    std::unique_ptr<signed char[]> heapNfc;
    signed char* snfc = L->nstr <= 16 ? stackNfc : (heapNfc.reset(new signed char[L->nstr]), heapNfc.get());
    std::fill(snfc, snfc + L->nstr, (signed char)-1);
    Value stackObjs[4];
    std::unique_ptr<Value[]> heapObjs;
    Value* ofr = L->nobj <= 4 ? stackObjs : (heapObjs.reset(new Value[L->nobj]), heapObjs.get());
    for (size_t i = 0; i < nobj; i++)
        if (L->oobjs[i].o.box >= 0) ofr[L->oobjs[i].o.box] = *ocells[i];
    fr[kLoSlot] = lo;
    fr[kHiSlot] = hi;
    for (size_t i = 0; i < no; i++) {
        const LOuter& o = L->outer[i];
        if (o.t == KT::Int) fr[o.slot] = cells[i]->i;
        else if (o.t == KT::Num) fr[o.slot] = dbits(cells[i]->n);
        else if (o.t == KT::Bool) fr[o.slot] = cells[i]->b ? 1 : 0;
        else if (o.t == KT::Cx) { fr[o.slot] = dbits(cells[i]->n); fr[o.slot + 1] = dbits(cells[i]->im()); }
        else if (o.t == KT::Exact) {
            if (cells[i]->t == VT::Int) { fr[o.slot] = cells[i]->i; fr[o.slot + 1] = 0; }
            else { fr[o.slot] = cells[i]->ratN()->toLL(); fr[o.slot + 1] = cells[i]->ratD()->toLL(); }
        }
        else {
            strs[o.slot] = cells[i]->s.str();
            scow[o.slot] = cells[i]->s;
            if (const StrBody* b = cells[i]->s.body()) snfc[o.slot] = b->nfc.load(std::memory_order_relaxed);
        }
    }
    for (size_t i = 0; i < nobj; i++) {
        if (L->oobjs[i].dirty >= 0) fr[L->oobjs[i].dirty] = 0;
        for (auto& a : L->oobjs[i].o.attrs) {
            if (a.t == KT::Void) continue;
            const Value& v = objs[i]->attrs.find(a.name)->second;
            if (a.t == KT::Int) fr[a.slot] = v.i;
            else if (a.t == KT::Num) fr[a.slot] = dbits(v.n);
            else if (a.t == KT::Bool) fr[a.slot] = v.b ? 1 : 0;
            else if (a.t == KT::Cx) { fr[a.slot] = dbits(v.n); fr[a.slot + 1] = dbits(v.im()); }
            else if (a.t == KT::Exact) { fr[a.slot] = v.ratN()->toLL(); fr[a.slot + 1] = v.ratD()->toLL(); }
            else strs[a.slot] = v.s.str();
        }
    }
    // the generic path's own limits for the calls it makes (see tryIntKernel)
    KRun R;
    R.stackFloor = nullptr;
    R.depthLeft = 0;
    if (!L->k.callees.empty()) {
        R.stackFloor = kernelStackFloor(stackHere());
        R.depthLeft = kCallDepthBackstop - tctx().callDepth - 1;
        if (R.depthLeft <= 0) return false;
    }
    R.sfr = strs;
    KConts kc;
    kc.conts = conts;
    kc.info = L->conts.data();
    kc.n = nc;
    kc.sinfo = sinfo;
    kc.snfc = snfc;
    kc.scow = scow;
    kc.ofr = ofr;
    if (nc) kc.size(nc);
    for (size_t i = 0; i < nc; i++)
        if (conts[i]->pk_ == PK::Packed) {   // (a Num array's words, or an Int container's)
            std::vector<int64_t>& w = conts[i]->packed()->w;
            kc.kw[i].p = w.data(); kc.kw[i].n = w.size();
            if (L->conts[i].written) kc.words.add(w.data(), w.size());
        }
        else if (L->conts[i].shaped) {
            const ValueList& rows = *conts[i]->arr();
            if (!kc.shaped) kc.shaped.reset(new KConts::Shaped[nc]);
            KConts::Shaped& m = kc.shaped[i];
            m.rows.reset(new int64_t*[rows.size()]);
            m.cols = rows[0].packed()->w.size();
            kc.kw[i].n = rows.size();
            for (size_t r = 0; r < rows.size(); r++) {
                m.rows[r] = rows[r].packed()->w.data();
                if (L->conts[i].written) kc.words.add(m.rows[r], m.cols);
            }
        }
    R.cc = &kc;
    if (L->exitSlot >= 0) fr[L->exitSlot] = 0;
    krun(L->k.body, fr, R);
    if (R.bail) {
        undoContainers(kc);
        kc.words.undo();
        // the loop runs again the ordinary way, from the start; one that keeps
        // bailing (its numbers outgrow int64) stops trying
        const unsigned char b = L->bails.load(std::memory_order_relaxed);
        L->bails.store((unsigned char)(b + 1), std::memory_order_relaxed);
        if (b + 1 >= 2) *slot = kNeverKernel;
        if (g_kernelTrace) std::fprintf(stderr, "kernel: loop at line %d bailed\n", loop->line);
        return false;
    }
    if (kc.drew) randGive(kc.rnd);   // (first: what follows may run the program's code)
    // an object whose attributes the loop wrote: its own, from the slots
    for (size_t i = 0; i < nobj; i++) {
        const LOuterObj& oo = L->oobjs[i];
        for (size_t ai = 0; ai < oo.wr.size(); ai++) {
            if (!oo.wr[ai]) continue;
            const VAttr& a = oo.o.attrs[ai];
            Value& v = objs[i]->attrs.find(a.name)->second;
            if (a.t == KT::Int) v.i = fr[a.slot];
            else if (a.t == KT::Num) v.n = bitsd(fr[a.slot]);
            else v.b = fr[a.slot] != 0;
        }
    }
    // a variable the loop gave a new object: that object, made now from the
    // slots as its `.new` would have made it (the plain fill; the attributes
    // no slot stands for are the ones `.new` was not given)
    for (size_t i = 0; i < nobj; i++) {
        const LOuterObj& oo = L->oobjs[i];
        if (oo.dirty < 0 || !fr[oo.dirty]) continue;
        if (oo.o.box >= 0) { *ocells[i] = ofr[oo.o.box]; continue; }   // (made in the loop)
        const PlainFill* pf = plainFillPlan(*oo.ci);   // (never a readOnly one: it is not assigned)
        ValueList args;
        for (size_t ai = 0; ai < oo.o.attrs.size(); ai++) {
            const VAttr& a = oo.o.attrs[ai];
            if (a.t == KT::Void || ai >= pf->slots.size() || !pf->slots[ai].takesArg) continue;
            Value v = a.t == KT::Int ? Value::integer(fr[a.slot]) : a.t == KT::Num ? Value::number(bitsd(fr[a.slot]))
                    : a.t == KT::Bool ? Value::boolean(fr[a.slot] != 0) : Value::integer(fr[a.slot]);
#if RAKUPP_HAS_INT128
            if (a.t == KT::Exact && fr[a.slot + 1]) v = ratValue(fr[a.slot], fr[a.slot + 1]);
#endif
            if (a.t == KT::Cx) v = cxValue(fr[a.slot], fr[a.slot + 1]);
            Value pr = Value::pair(a.name, std::move(v));
            pr.namedArg = true;
            args.push_back(std::move(pr));
        }
        auto od = makePayload<ObjectData>();
        od->cls = objs[i]->cls;
        if (!plainFillRun(*this, *pf, *od, *oo.ci, args)) runAttrDefaults(od, objs[i]->cls, args);
        *ocells[i] = Value::object(od);
    }
    for (size_t i = 0; i < no; i++) {
        const LOuter& o = L->outer[i];
        if (!o.written) continue;
        if (o.t == KT::Int) cells[i]->i = fr[o.slot];
        else if (o.t == KT::Num) cells[i]->n = bitsd(fr[o.slot]);
        else if (o.t == KT::Bool) cells[i]->b = fr[o.slot] != 0;
        else if (o.t == KT::Cx) { cells[i]->n = bitsd(fr[o.slot]); cells[i]->imM() = bitsd(fr[o.slot + 1]); }
#if RAKUPP_HAS_INT128
        else if (o.t == KT::Exact) {
            // an Int stays in place; anything else is a new value in the plain
            // container (an Int that became a Rat, or the reverse)
            if (!fr[o.slot + 1] && cells[i]->t == VT::Int) cells[i]->i = fr[o.slot];
            else *cells[i] = fr[o.slot + 1] ? ratValue(fr[o.slot], fr[o.slot + 1]) : Value::integer(fr[o.slot]);
        }
#endif
        else {
            // what it was given, shared, when it holds that still (KConts::scow)
            if (!scow[o.slot].empty()) cells[i]->s = scow[o.slot];
            else cells[i]->s = std::move(strs[o.slot]);
            if (const StrBody* b = cells[i]->s.body()) b->nfc.store(snfc[o.slot], std::memory_order_relaxed);
        }
    }
    // a `return` ended it: the statement runs now, over what was written back
    if (L->exitSlot >= 0 && fr[L->exitSlot] > 0) exec(L->exits[(size_t)fr[L->exitSlot] - 1], false);
    return true;
}

// A loop of natively compiled code (`--exe`), handed to the loop kernel by
// the bridge Codegen puts in front of it (codegen/KernelBridge.cpp): `st` is
// the loop's own statement, serialized into the binary and read back once, and
// the native locals it reads are copied into a scope of their own for the
// kernel to find, and back out when it ran. False when the kernel declines
// (nothing ran, nothing changed): the native loop runs instead. So a compiled
// program gets the interpreter's kernels, and is never the slower of the two.
bool rtKernelLoop(Interpreter& I, Stmt* st, const char* const* names, Value** slots, size_t n, const Value* range,
                  const char* const* cnames, const Value* const* cvals, size_t nc) {
    DecidedOnce<unsigned char>* tries = nullptr;
    PublishedOnce<void*>* slot = st ? loopSlot(st, tries) : nullptr;
    if (!slot || slot->get() == kNeverKernel || g_noKernels) return false;
    std::string var;
    long long lo = 0, hi = 0;
    if (st->kind == NK::ForStmt) {   // (the interpreter's own tests before its `for` asks: InterpreterCore.cpp)
        if (!range || range->t != VT::Range || range->rNum() || range->ofType() == "Str" || range->ext() || range->big())
            return false;
        if (const RangeEnds* re = rangeEnds(*range))
            if ((re->from.t == VT::Int && re->from.big()) || (re->to.t == VT::Int && re->to.big())) return false;
        lo = range->rFrom() + (range->rExFrom() ? 1 : 0);
        hi = range->rTo() - (range->rExTo() ? 1 : 0);
        auto* fs = static_cast<ForStmt*>(st);
        const Param* cp = fs->params.empty() ? nullptr : countedForParam(fs);
        if (lo > hi || (!fs->params.empty() && !cp) || fs->vars.size() > 1) return false;
        var = cp ? cp->name : fs->vars.empty() ? "$_" : fs->vars[0];
    }
    // The top-level constants a sub twin's body reads (rtSubTwin), where the
    // kernel folds a term: in the global scope and constantNames_, as the
    // interpreter's own `constant` puts them. Compiled code keeps them as
    // statics; only an Int or Bool one folds, and nothing is published while
    // other threads may read the global scope.
    if (nc && I.liveWorkers_.load(std::memory_order_acquire) == 0)
        for (size_t i = 0; i < nc; i++)
            if ((plainIntValue(*cvals[i]) || plainBoolValue(*cvals[i])) && !I.global_->local(cnames[i])) {
                I.global_->define(cnames[i], *cvals[i]);
                I.constantNames_.insert(cnames[i]);
            }
    ExecContext& tcx = I.tctx();
    auto scope = makeSlabShared<Env>();
    scope->parent = tcx.cur;
    for (size_t i = 0; i < n; i++) scope->define(names[i], *slots[i]);
    struct Back {   // (on the way out by any route; the values only when the kernel may have written them; a sub twin's `&name` is never written)
        ExecContext& t; std::shared_ptr<Env> saved; Env* scope; const char* const* names; Value** slots; size_t n; bool copy;
        ~Back() {
            t.cur = std::move(saved);
            for (size_t i = 0; copy && i < n; i++)
                if (Value* p = names[i][0] == '&' ? nullptr : scope->local(names[i])) *slots[i] = *p;
        }
    } back{tcx, tcx.cur, scope.get(), names, slots, n, true};
    tcx.cur = scope;
    back.copy = I.tryLoopKernel(st, var, lo, hi);
    return back.copy;
}

}  // namespace rakupp
