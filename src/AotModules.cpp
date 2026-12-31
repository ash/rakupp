// Native routine bodies for embedded modules — see AotModules.h.
#include "AotModules.h"
#include "AstSerial.h"
#include "Interpreter.h"
#include "AttrLayout.h"
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <atomic>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <vector>

namespace rakupp {

extern std::atomic<int> g_attrInitWatchers;   // InterpreterOperators.cpp: construction is noting
void noteAttrInit(const ObjectData* od, const Value* slot);   // …the attribute slots it writes

// ---- the walk both sides share ---------------------------------------------

static void walkAot(std::vector<StmtPtr>& stmts, const std::function<void(SubDecl*)>& fn);

static void walkAotClass(ClassDecl* cd, const std::function<void(SubDecl*)>& fn) {
    // A role's routines are generic: `$?CLASS` is whichever class composes it
    // and a type parameter `T` is the parameterization's, which one native body
    // compiled for the role cannot be (`$?CLASS.^name` answered "::?CLASS",
    // `T()` "Undefined routine 'T'"). They stay interpreted.
    if (cd->isRole) return;
    for (auto& m : cd->methods) fn(m.get());
    walkAot(cd->body, fn);
}

static void walkAot(std::vector<StmtPtr>& stmts, const std::function<void(SubDecl*)>& fn) {
    for (auto& s : stmts) {
        if (!s) continue;
        if (s->kind == NK::SubDecl) fn(static_cast<SubDecl*>(s.get()));
        else if (s->kind == NK::ClassDecl) walkAotClass(static_cast<ClassDecl*>(s.get()), fn);
    }
}

void forEachAotRoutine(Program& prog, const std::function<void(SubDecl*)>& fn) {
    walkAot(prog.stmts, fn);
}

// ---- registration ----------------------------------------------------------

namespace {
struct AotTable { const AotEntry* entries; size_t n; };
// Written by generated startup code before the program runs, read-only after
// (the same contract as embeddedModules()).
std::map<std::string, AotTable>& aotTables() {
    static std::map<std::string, AotTable> m;
    return m;
}
bool aotTrace() {
    static const bool on = [] { const char* e = std::getenv("RAKUPP_AOT_TRACE"); return e && *e && *e != '0'; }();
    return on;
}
bool aotDisabled() {
    static const bool off = [] { const char* e = std::getenv("RAKUPP_NO_AOT"); return e && *e && *e != '0'; }();
    return off;
}
// `name` is one of the comma-separated items of the environment variable `var`
bool envListHas(const char* var, const std::string& name) {
    const char* e = std::getenv(var);
    if (!e || !*e) return false;
    return (std::string(",") + e + ",").find("," + name + ",") != std::string::npos;
}

// ---- RAKUPP_AOT_RUNLOG -------------------------------------------------------
struct RunBody {
    std::string module, name;
    int line;
    std::atomic<long> entered{0}, declined{0};
};
struct RunLog {
    std::mutex mu;
    std::map<Stmt*, std::unique_ptr<RunBody>> bodies;   // keyed by the body's first statement
    std::vector<std::string> events;                    // one row per attach decision, in order
    bool registered = false;
};
RunLog& runLog() { static RunLog* l = new RunLog; return *l; }   // never freed: atexit reads it
void writeRunLog() {
    const char* path = std::getenv("RAKUPP_AOT_RUNLOG");
    if (!path || !*path) return;
    RunLog& L = runLog();
    std::lock_guard<std::mutex> g(L.mu);
    FILE* f = std::fopen(path, "w");
    if (!f) return;
    std::fprintf(f, "# rakupp native module bodies, run log\n");
    for (auto& e : L.events) std::fprintf(f, "%s\n", e.c_str());
    std::vector<const RunBody*> rows;
    for (auto& kv : L.bodies) rows.push_back(kv.second.get());
    std::sort(rows.begin(), rows.end(), [](const RunBody* a, const RunBody* b) {
        return a->module != b->module ? a->module < b->module : a->line < b->line;
    });
    for (auto* b : rows)
        std::fprintf(f, "body\t%s\t%d\t%s\t%ld\t%ld\n", b->module.c_str(), b->line, b->name.c_str(),
                     b->entered.load(), b->declined.load());
    std::fclose(f);
}
void runLogEvent(const std::string& row) {
    RunLog& L = runLog();
    std::lock_guard<std::mutex> g(L.mu);
    L.events.push_back(row);
    if (!L.registered) { L.registered = true; std::atexit(writeRunLog); }
}

// RAKUPP_AOT_FAULT_DECLINE: a body that declines before running anything, as a
// real one does when it cannot bind an outer name.
bool aotFaultDecline(Interpreter&, Env*, Value&) { return false; }
} // namespace

const bool g_aotRunLog = [] { const char* e = std::getenv("RAKUPP_AOT_RUNLOG"); return e && *e; }();

bool aotRunLogged(Interpreter& I, Stmt* first, void* fn, Env* frame, Value& out) {
    RunBody* b = nullptr;
    {
        RunLog& L = runLog();
        std::lock_guard<std::mutex> g(L.mu);
        auto it = L.bodies.find(first);
        if (it != L.bodies.end()) b = it->second.get();
    }
    bool ran;
    try { ran = reinterpret_cast<AotBodyFn>(fn)(I, frame, out); }
    catch (...) { if (b) b->entered++; throw; }   // a body that throws has run
    if (b) (ran ? b->entered : b->declined)++;
    return ran;
}

void rakuppRegisterModuleAot(const char* module, const AotEntry* table, size_t n) {
    aotTables()[module] = AotTable{table, n};
}

void attachAotBodies(const std::string& module, Program& prog) {
    auto it = aotTables().find(module);
    if (it == aotTables().end()) return;
    if (aotDisabled()) { if (g_aotRunLog) runLogEvent("disabled\t" + module); return; }
    std::vector<SubDecl*> routines;
    forEachAotRoutine(prog, [&](SubDecl* d) { routines.push_back(d); });
    AotTable t = it->second;
    // RAKUPP_AOT_FAULT_TABLE (test-only): a copy of the table whose first
    // entry points at the routine after its own, or whose last entry names
    // another routine (`:name`)
    std::vector<AotEntry> corrupt;
    if (const char* ft = std::getenv("RAKUPP_AOT_FAULT_TABLE"); ft && *ft && t.n > 0) {
        std::string mod = ft;   // MODULE, or MODULE:name (module names have `::` of their own)
        const bool byName = mod.size() > 5 && mod.compare(mod.size() - 5, 5, ":name") == 0 &&
                            mod[mod.size() - 6] != ':';
        if (byName) mod.resize(mod.size() - 5);
        if (mod == module) {
            corrupt.assign(t.entries, t.entries + t.n);
            if (byName) corrupt.back().name = "\x01corrupt";
            else corrupt.front().index++;   // the next routine's slot: a table built for another AST
            t.entries = corrupt.data();
        }
    }
    // Check the whole table before attaching any of it: an entry whose index
    // or name does not match means the AST is not the one the bodies were
    // compiled from, and then none of them can be trusted.
    for (size_t i = 0; i < t.n; i++) {
        const AotEntry& e = t.entries[i];
        if (e.index < 0 || (size_t)e.index >= routines.size() || routines[e.index]->name != e.name ||
            routines[e.index]->body.empty()) {
            if (aotTrace())
                std::fprintf(stderr, "[aot] %s: table does not fit the module AST; running it interpreted\n",
                             module.c_str());
            if (g_aotRunLog) runLogEvent("refused\t" + module + "\tthe table does not fit the module AST");
            return;
        }
    }
    // RAKUPP_AOT_RANGE=LO-HI[,LO-HI…] attaches only the bodies whose ordinal
    // (counted across modules, in load order) falls in one of the ranges: a
    // bisection knob for finding the native bodies that disagree with the
    // interpreter.
    static std::vector<std::pair<long, long>> ranges;
    static long seq = 0;
    static const bool ranged = [] {
        const char* r = std::getenv("RAKUPP_AOT_RANGE");
        if (!r || !*r) return false;
        for (const char* p = r; *p;) {
            long lo = -1, hi = -1;
            if (std::sscanf(p, "%ld-%ld", &lo, &hi) == 2) ranges.push_back({lo, hi});
            const char* c = std::strchr(p, ',');
            if (!c) break;
            p = c + 1;
        }
        return true;
    }();
    size_t attached = 0;
    for (size_t i = 0; i < t.n; i++) {
        const AotEntry& e = t.entries[i];
        long n = seq++;
        bool in = !ranged;
        for (auto& rg : ranges) if (n >= rg.first && n <= rg.second) in = true;
        if (!in) continue;
        if (ranged && aotTrace()) std::fprintf(stderr, "[aot] #%ld %s::%s\n", n, module.c_str(), e.name);
        SubDecl* d = routines[e.index];
        AotBodyFn fn = envListHas("RAKUPP_AOT_FAULT_DECLINE", e.name) ? &aotFaultDecline : e.fn;
        d->body[0]->aotBody = reinterpret_cast<void*>(fn);
        if (g_aotRunLog) {
            RunLog& L = runLog();
            std::lock_guard<std::mutex> g(L.mu);
            auto& slot = L.bodies[d->body[0].get()];
            if (!slot) { slot = std::make_unique<RunBody>(); slot->module = module; slot->name = e.name; slot->line = d->line; }
        }
        attached++;
    }
    if (g_aotRunLog)
        runLogEvent("attached\t" + module + "\t" + std::to_string(attached) + " of " + std::to_string(routines.size()));
    if (aotTrace())
        std::fprintf(stderr, "[aot] %s: %zu of %zu routines native\n", module.c_str(), t.n, routines.size());
}

// ---- the program's own routines (attachMainAot) ----------------------------

const char* const kMainAotKey = "<main>";   // no module is named with a `<`

// FNV-1a over the serialized AST: equal fingerprints, the same tree
uint64_t aotFingerprint(const std::string& blob) {
    uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : blob) { h ^= c; h *= 1099511628211ULL; }
    return h;
}

namespace {
uint64_t g_mainFp = 0;
bool g_mainFpSet = false;   // written by generated startup code before the program runs
}

void rakuppRegisterMainAot(uint64_t fingerprint) {
    g_mainFp = fingerprint;
    g_mainFpSet = true;
}

void attachMainAot(Program& prog) {
    if (!g_mainFpSet || !aotTables().count(kMainAotKey)) return;   // every other binary, and the CLI
    if (aotFingerprint(serializeAst(prog)) != g_mainFp) {
        if (aotTrace())
            std::fprintf(stderr, "[aot] %s: the program parses to another tree than it was compiled from; "
                                 "running it interpreted\n", kMainAotKey);
        if (g_aotRunLog) runLogEvent(std::string("refused\t") + kMainAotKey + "\tthe parse differs");
        return;
    }
    attachAotBodies(kMainAotKey, prog);
}

// ---- what the generated bodies call ----------------------------------------
//
// Declared again, by prototype, at the top of the generated translation unit
// (which includes only Interpreter.h and Value.h).

// An outer name the body reads or writes, resolved through the frame the
// interpreter bound. Null declines the native body: either the name is not
// in scope at all, or it lives in the call frame itself — a frame is pooled
// and reused after the call, so a native closure must not keep a pointer
// into one. (Parameters are COPIED out of the frame instead; see rtAotParam.)
// The pointer is the name's SLOT, not the Value behind a cell: the body
// dereferences it at every use, because the slot can become a cell while the
// body runs (an `is rw` parameter binding it promotes it in place), and the
// Value it held then moves behind the cell.
Value* rtAotOuter(Env* frame, const char* name) {
    if (!frame) return nullptr;
    if (frame->localRaw(name)) {
        if (aotTrace()) std::fprintf(stderr, "[aot] decline: %s lives in the call frame\n", name);
        return nullptr;
    }
    Env* up = frame->parent.get();
    Value* p = up ? up->findRaw(name) : nullptr;
    if (!p && aotTrace()) std::fprintf(stderr, "[aot] decline: %s is not in scope\n", name);
    return p;
}

// …the same for a name the body resolves BY NAME (a bareword, `&name`, a call
// to a sub of the module graph; Codegen::aotSlot), which may be a builtin or a
// type and need not be in scope at all: null does not decline the body, the
// use then looks the name up as it always did. Bound here, from the routine's
// LEXICAL scope, so a closure the body hands out keeps seeing it (#240 #242).
Value* rtAotOuterOpt(Env* frame, const char* name) {
    if (!frame || frame->localRaw(name)) return nullptr;
    Env* up = frame->parent.get();
    return up ? up->findRaw(name) : nullptr;
}

// …and the way back, as a native body leaves. A Buf the caller passed is bound
// for copy-back (setupRwLinks puts the parameter in rwSynced, and copyOutRw
// writes it to the caller's variable when it changed), but the body worked on
// its COPY of the parameter, so `$b.write-uint16(…)` or `$b[2] = 3` in a
// natively compiled routine reached nobody (issue #186). Only a parameter
// bound that way is put back; the rest of the frame stays as it was bound.
void rtAotParamBack(Env* frame, const std::string& name, const Value& v) {
    if (!frame || !frame->ex || frame->ex->rwSynced.empty() || !frame->ex->rwSynced.count(name)) return;
    if (Value* p = frame->local(name)) { const bool ro = p->readonly; *p = v; p->readonly = ro; }
}

// `my $*X` in a module routine: declared in the routine's own frame.
Value& rtAotDeclDyn(Env* frame, const char* name) {
    return frame->define(name, Value::any());
}

// A variable the interpreter bound in the call frame (a parameter, `self`).
// The copy is a VALUE: the binder marks a parameter's slot read-only, and that
// mark must not travel with it into whatever the body stores it in — `$!title
// = $val` would have made the attribute read-only for every later write.
Value rtAotParam(Env* frame, const char* name) {
    if (frame)
        if (Value* p = frame->local(name)) { Value v = *p; v.readonly = false; return v; }
    return Value::any();
}
// …the same read for a generated call site that keeps the name and, in
// `cache`, the pad slot it found: a routine's frames share one layout, so
// after the first call a parameter is an index, not a name to hash. One
// atomic word holds both (the layout's address above bit 16, the slot + 1
// below), so a racing call site never pairs one layout with another's slot.
// A frame that binds by name (`vars`), or an address past 48 bits, reads by
// name as above.
Value rtAotParamAt(Env* frame, const std::string& name, std::atomic<uint64_t>& cache) {
    if (frame && frame->layout && frame->vars.empty()) {
        const auto L = reinterpret_cast<uintptr_t>(frame->layout);
        if (((uint64_t)L >> 48) == 0) {     // widened first: on a 32-bit target L >> 48 is undefined
            uint64_t k = cache.load(std::memory_order_relaxed);
            if ((k >> 16) != L) {
                auto it = frame->layout->byName.find(name);
                k = ((uint64_t)L << 16) | (uint64_t)(it == frame->layout->byName.end() ? 0 : it->second + 1);
                cache.store(k, std::memory_order_relaxed);
            }
            const int idx = (int)(k & 0xFFFF) - 1;
            if (idx >= 0 && idx < 64 && ((frame->padLive.load(std::memory_order_acquire) >> idx) & 1)) {
                Value v = *frame->pad[(size_t)idx].deref();
                v.readonly = false;
                return v;
            }
        }
    }
    if (frame)
        if (Value* p = frame->local(name)) { Value v = *p; v.readonly = false; return v; }
    return Value::any();
}
// `self`, by the slot the binder recorded rather than by name
Value rtAotSelf(Env* frame) {
    if (frame && frame->selfSlot) { Value v = *frame->selfSlot->deref(); v.readonly = false; return v; }
    return rtAotParam(frame, "self");
}

// …and the class whose method it was bound for, where the invocant's chain
// declares an attribute name twice ("" elsewhere): what a native closure keeps
// beside its `self` (`own` below; null in the method's own frame, which knows).
const char* rtAotOwner(Env* frame) {
    for (; frame; frame = frame->parent.get())
        if (frame->selfSlot) {
            const Value& self = *frame->selfSlot->deref();
            if (!frame->ex || frame->ex->selfOwner.empty() || self.t != VT::Object || !self.obj() || !self.obj()->cls) return "";
            const ClassInfo* c = chainClassNamed(self.obj()->cls.get(), frame->ex->selfOwner);
            return c ? c->name.c_str() : "";   // (the class's own string: a closure outlives the frame, and holds `self`)
        }
    return "";
}

// A subtree the native body hands to the interpreter, deserialized once.
Expr* rtAotNode(const unsigned char* blob, size_t n) {
    static std::mutex mu;
    static std::vector<std::unique_ptr<Program>> keep;   // the nodes live as long as the program
    auto p = std::make_unique<Program>();
    deserializeAst(std::string(reinterpret_cast<const char*>(blob), n), *p);
    Expr* e = nullptr;
    if (!p->stmts.empty() && p->stmts[0]->kind == NK::ExprStmt)
        e = static_cast<ExprStmt*>(p->stmts[0].get())->e.get();
    std::lock_guard<std::mutex> g(mu);
    keep.push_back(std::move(p));
    return e;
}

// A statement the native body hands to the interpreter whole (Codegen's
// delegateStmt), deserialized once.
Stmt* rtAotStmt(const unsigned char* blob, size_t n) {
    static std::mutex mu;
    static std::vector<std::unique_ptr<Program>> keep;
    auto p = std::make_unique<Program>();
    deserializeAst(std::string(reinterpret_cast<const char*>(blob), n), *p);
    Stmt* st = p->stmts.empty() ? nullptr : p->stmts[0].get();
    std::lock_guard<std::mutex> g(mu);
    keep.push_back(std::move(p));
    return st;
}

// The declaration a natively compiled class's ClassInfo points to (Codegen's
// classRegister): what an interpreted class's `decl` says of it, with each
// method a name and no body. `decl` is how the engine tells a class the
// program declared from one the setting or the MOP made, and the lanes that
// build, read and hold such a class's objects ask it (plainNewClass,
// plainAccessorClass, readableClass): without one a compiled `.new` took the
// general build, 2.6x the interpreter's instructions, and an accessor 7.5x.
ClassDecl* rtClassDecl(const char* name, int line, const char* parent, bool parentIsDoes,
                       std::initializer_list<const char*> extraParents, std::initializer_list<const char*> roles,
                       std::initializer_list<const char*> methods) {
    static std::mutex mu;
    static std::vector<std::unique_ptr<ClassDecl>> keep;   // program-lifetime, as an interpreted class's AST
    auto cd = std::make_unique<ClassDecl>();
    cd->name = name;
    cd->line = line;
    cd->parent = parent;
    cd->parentIsDoes = parentIsDoes;
    for (const char* p : extraParents) cd->extraParents.push_back(p);
    for (const char* r : roles) cd->roles.push_back(r);
    for (const char* m : methods) { auto sd = std::make_unique<SubDecl>(); sd->name = m; cd->methods.push_back(std::move(sd)); }
    ClassDecl* r = cd.get();
    std::lock_guard<std::mutex> g(mu);
    keep.push_back(std::move(cd));
    return r;
}

// A natively compiled method's KERNEL TWIN: its declaration, serialized into
// the binary by Codegen (codegenMethodTwin, codegen/KernelBridge.cpp), read
// back and made the Callable an interpreted class would hold for it, closed
// over the global scope (Codegen gives a twin only to a body that reads
// nothing but its parameters, `self` and attributes; a sub's, its parameters
// and top-level constants). The loop kernels compile it in place (objMethodOf,
// IntKernel.cpp); nothing calls it, so the method keeps its native body
// everywhere else. Made at the kernel's first ask, once.
std::vector<std::string> computePlaceholders(const std::vector<StmtPtr>& body);   // InterpreterCalls.cpp
static Value twinOf(Interpreter& I, const unsigned char* blob, size_t n, const char* cls) {
    static std::mutex mu;
    static std::vector<std::unique_ptr<Program>> keep;
    static std::vector<Value> codes;
    auto p = std::make_unique<Program>();
    deserializeAst(std::string(reinterpret_cast<const char*>(blob), n), *p);
    if (p->stmts.size() != 1 || p->stmts[0]->kind != NK::SubDecl) return Value::any();
    auto* md = static_cast<SubDecl*>(p->stmts[0].get());
    Value code;
    code.t = VT::Code;
    code.setCode(makePayload<Callable>());
    CodeInfo& ci = code.code()->ciM();
    ci.name = md->name;
    ci.pkg = cls ? cls : "GLOBAL";
    ci.params = &md->params;
    ci.body = &md->body;
    ci.isMethod = cls != nullptr;
    ci.hadSig = md->hadSig;
    ci.declLine = md->line;
    ci.langRev = I.langRev_;
    if (md->params.empty()) ci.placeholders = computePlaceholders(md->body);
    for (auto& ph : ci.placeholders) if (ph == "@_" || ph == "%_") ci.usesArgs = true;
    code.code()->closure = I.global_;
    std::lock_guard<std::mutex> g(mu);
    keep.push_back(std::move(p));
    codes.push_back(code);
    return code;
}
Callable* rtMethodTwin(Interpreter& I, const unsigned char* blob, size_t n, const char* cls) {
    Value v = twinOf(I, blob, n, cls);
    return v.t == VT::Code ? v.code() : nullptr;
}
// A program sub's twin, for a bridged loop that calls it (codegenKernelBridge):
// the loop's scope binds `&name` to it, and the kernel compiles its body there
// as it would the interpreter's own sub. Nothing ever calls it.
Value rtSubTwin(Interpreter& I, const unsigned char* blob, size_t n) { return twinOf(I, blob, n, nullptr); }

// Run a delegated statement in a scope of its own under the current frame,
// with the native locals it names copied in — and copied back out, on the way
// out by any route, so a write the statement made (or made before it died)
// lands in the local.
Value rtAotExec(Interpreter& I, Stmt* st, const char* const* names, Value** slots, size_t n,
                const Value* self, bool sink, const char* own) {
    ExecContext& tcx = I.tctx();
    auto scope = makeSlabShared<Env>();
    scope->parent = tcx.cur;
    if (self) { const std::string o = own ? own : rtAotOwner(tcx.cur.get()); scope->define("self", *self); if (!o.empty()) I.noteSelfOwner(*scope, *self, o); }
    for (size_t i = 0; i < n; i++) scope->define(names[i], *slots[i]);
    struct Back {
        ExecContext& t; std::shared_ptr<Env> saved; Env* scope;
        const char* const* names; Value** slots; size_t n;
        ~Back() {
            t.cur = std::move(saved);
            for (size_t i = 0; i < n; i++)
                if (Value* p = scope->local(names[i])) *slots[i] = *p;
        }
    } back{tcx, tcx.cur, scope.get(), names, slots, n};
    tcx.cur = scope;
    Value v = I.exec(st, sink);   // a statement in the middle of a body runs in sink context, as there
    // A `return` the interpreter ran cooperatively leaves the routine: hand it
    // on as the exception the native body's own boundary catches.
    if (tcx.returning) {
        tcx.returning = false;
        throw ReturnEx{std::move(tcx.returnV), 0};
    }
    return v;
}

// Evaluate a delegated node with `self` bound to the given invocant — for a
// node inside a native CLOSURE, which may run after its method has returned
// and its frame has been reused, so the frame cannot supply `self`. The
// scope is a non-owning view of a stack Env whose only content is `self`;
// lookups past it continue in the scope the call is made from.
static Value evalWithSelf(Interpreter& I, const Value& self, Expr* node, bool lvalue, Value** lv, const char* own) {
    Env scope;
    Value selfCopy = self;
    scope.selfSlot = &selfCopy;
    scope.vars.emplace("self", self);
    if (*own) I.noteSelfOwner(scope, self, own);
    ExecContext& tcx = I.tctx();
    scope.parent = tcx.cur;
    std::shared_ptr<Env> view(std::shared_ptr<Env>(), &scope);
    auto saved = tcx.cur;
    tcx.cur = view;
    struct Restore { ExecContext& t; std::shared_ptr<Env> s; ~Restore() { t.cur = std::move(s); } } r{tcx, std::move(saved)};
    if (lvalue) { *lv = I.lvalueOf(node); return Value(); }
    return I.eval(node);
}

// `$!x` / `$.x` in a method body. The common case — a plain object whose
// class chain declares no attribute twice, read through the `!` twigil — is
// the interpreter's own lookup done inline; everything else (`$.x`, which is
// a method call when a method of that name exists; shadowed private
// attributes; native-memory objects; twins) goes to the interpreter with
// `self` bound, so the answer is the interpreter's.
Value rtAotAttr(Interpreter& I, const Value& self, Expr* node, const char* own) {
    auto* ve = static_cast<VarExpr*>(node);
    if (self.t == VT::Object && self.obj() && ve->name.size() > 1 && ve->name[1] == '!' &&
        ve->attrTwin.empty()) {
        ObjectData* od = self.obj();
        ClassInfo* cls = od->cls.get();
        if (cls && cls->shadowsAttrs == 0 && cls->repr.empty()) {
            auto it = od->attrs.find(ve->attrBare);
            if (it != od->attrs.end()) {
                Interpreter::ParStripe rs(I, &it->second);
                return ve->name[0] == '$' ? rtItemized(it->second) : it->second;   // (one item, as interpreted)
            }
        }
    }
    if (!own) return I.eval(node);
    return evalWithSelf(I, self, node, false, nullptr, own);
}

// `$!x = v`. A defined value into a plain slot is the interpreter's store
// done inline (a `$` attribute itemizes what it is given). Anything else — Nil
// or a type object (which reset the attribute to its default), a Proxy slot,
// shadowed or native-memory attributes — is assigned BY the interpreter: an
// `ATTR = $v` node built once around the attribute, run with `self` and `$v`
// bound in a scope of its own.
// …the inline store is for an attribute that takes ANY value: one with a type,
// a `where` or a container trait checks what it is given (`has Int:U $!u`
// took a 5 when a native method stored it inline), and that check is the
// interpreter's assignment
static bool attrTakesAnything(ClassInfo* cls, const std::string& bare) {
    for (int depth = 0; cls && depth < 64; depth++) {
        for (auto& a : cls->attrs)
            if (a.name == bare) return (a.type.empty() || a.type == "Mu") && !a.where && a.containerIs.empty();
        if (!cls->extraParents.empty()) return false;
        cls = cls->parent.get();
    }
    return false;
}

Value rtAotAttrAssign(Interpreter& I, const Value& self, Expr* node, const char* own, Value v) {
    auto* ve = static_cast<VarExpr*>(node);
    const bool definedValue = v.t != VT::Any && v.t != VT::Nil && v.t != VT::Type &&
                              v.hashKind != "Failure" && v.hashKind != "Proxy";
    if (definedValue && self.t == VT::Object && self.obj() && ve->name.size() > 1 && ve->name[1] == '!' &&
        ve->attrTwin.empty()) {
        ObjectData* od = self.obj();
        ClassInfo* cls = od->cls.get();
        if (cls && cls->shadowsAttrs == 0 && cls->repr.empty()) {
            auto it = od->attrs.find(ve->attrBare);
            if (it != od->attrs.end() && it->second.hashKind != "Proxy" && !it->second.isCell() &&
                !it->second.readonly && attrTakesAnything(cls, ve->attrBare)) {
                if (ve->name[0] == '$') v = rtItemized(std::move(v));
                v.readonly = false;
                Interpreter::ParStripe ws(I, &it->second);
                it->second = std::move(v);
                return it->second;
            }
        }
    }
    // the slow path: `ATTR = $v` through the interpreter's own assignment
    static std::mutex mu;
    static std::map<Expr*, std::unique_ptr<Assign>> nodes;   // one per attribute site, kept for good
    Assign* as;
    {
        std::lock_guard<std::mutex> g(mu);
        auto& slot = nodes[node];
        if (!slot) {
            slot = std::make_unique<Assign>();
            slot->op = "=";
            auto t = std::make_unique<VarExpr>(ve->name);
            t->attrTwin = ve->attrTwin;
            t->line = ve->line;
            slot->target = std::move(t);
            slot->value = std::make_unique<VarExpr>("\x01aot-value");
            slot->line = ve->line;
        }
        as = slot.get();
    }
    ExecContext& tcx = I.tctx();
    auto scope = makeSlabShared<Env>();
    scope->parent = tcx.cur;
    const std::string owner = own ? own : rtAotOwner(tcx.cur.get());
    scope->define("self", self);
    if (!owner.empty()) I.noteSelfOwner(*scope, self, owner);
    scope->define("\x01aot-value", std::move(v));
    struct Restore { ExecContext& t; std::shared_ptr<Env> s; ~Restore() { t.cur = std::move(s); } } r{tcx, tcx.cur};
    tcx.cur = scope;
    return I.eval(as);
}

// `$obj.name = v` and `$obj."$name"() = v` (native codegen): the assignment
// through the interpreter's own lvalue of a method call, which knows what
// RT.accessorRef does not — a `%` or `@` attribute takes a container
// assignment, a typed one checks the value, an `is rw` method (`.calc`, an
// Array's `.tail`) hands out the container it returns.
Value rtAccessorAssign(Interpreter& I, const Value& inv, const std::string& name, Value v) {
    static std::mutex mu;
    static std::map<std::string, std::unique_ptr<Assign>> nodes;   // one per method name, kept for good
    Assign* as;
    {
        std::lock_guard<std::mutex> g(mu);
        auto& slot = nodes[name];
        if (!slot) {
            slot = std::make_unique<Assign>();
            slot->op = "=";
            auto mc = std::make_unique<MethodCall>();
            mc->inv = std::make_unique<VarExpr>("$\x01aot-inv");
            mc->method = name;
            slot->target = std::move(mc);
            slot->value = std::make_unique<VarExpr>("\x01aot-value");
        }
        as = slot.get();
    }
    ExecContext& tcx = I.tctx();
    auto scope = makeSlabShared<Env>();
    scope->parent = tcx.cur;
    scope->define("$\x01aot-inv", *inv.deref());
    scope->define("\x01aot-value", std::move(v));
    struct Restore { ExecContext& t; std::shared_ptr<Env> s; ~Restore() { t.cur = std::move(s); } } rs{tcx, tcx.cur};
    tcx.cur = scope;
    return I.eval(as);   // (an object, an Array, a Pair share what the store writes)
}

// A mutating method (push, append, write-…, splice …) on a value whose bytes
// live in the value itself — a Buf/Blob — changes the INVOCANT'S VARIABLE,
// which the interpreter reaches through the call's invocant expression. A
// native call has a container instead: the call runs through the interpreter
// on a scope variable holding the value, and the variable's new value is
// written back. Any other invocant takes the ordinary call.
Value rtMutMethod(Interpreter& I, Value& inv, const char* name, ValueList args) {
    Value* tgt = inv.deref();
    // (…and an undefined one goes through the interpreter's own method call
    // too, which vivifies it — `my $x; $x.push(1)` is `$[1]`, the itemized Array)
    if (!(tgt->t == VT::Str && (tgt->hashKind == "Buf" || tgt->hashKind == "Blob")) && tgt->t != VT::Any)
        return I.methodCall(*tgt, name, std::move(args));
    static std::mutex mu;
    static std::map<std::string, std::unique_ptr<MethodCall>> nodes;
    MethodCall* mc;
    {
        std::lock_guard<std::mutex> g(mu);
        auto& slot = nodes[name];
        if (!slot) {
            slot = std::make_unique<MethodCall>();
            slot->inv = std::make_unique<VarExpr>("$\x01aot-inv");
            slot->method = name;
            auto u = std::make_unique<Unary>();
            u->op = "|";
            u->operand = std::make_unique<VarExpr>("@\x01aot-args");
            slot->args.push_back(std::move(u));
        }
        mc = slot.get();
    }
    Value a = Value::array();
    for (auto& v : args) a.arr()->push_back(std::move(v));
    ExecContext& tcx = I.tctx();
    auto scope = makeSlabShared<Env>();
    scope->parent = tcx.cur;
    scope->define("$\x01aot-inv", *tgt);
    scope->define("@\x01aot-args", std::move(a));
    Value r;
    {
        struct Restore { ExecContext& t; std::shared_ptr<Env> s; ~Restore() { t.cur = std::move(s); } } rs{tcx, tcx.cur};
        tcx.cur = scope;
        r = I.eval(mc);
    }
    if (Value* p = scope->local("$\x01aot-inv")) *tgt = *p;
    return r;
}

Value& rtAotAttrRef(Interpreter& I, const Value& self, Expr* node, const char* own) {
    auto* ve = static_cast<VarExpr*>(node);
    if (self.t == VT::Object && self.obj() && ve->name.size() > 1 && ve->name[1] == '!' &&
        ve->attrTwin.empty()) {
        ObjectData* od = self.obj();
        ClassInfo* cls = od->cls.get();
        if (cls && cls->shadowsAttrs == 0 && cls->repr.empty()) {
            auto it = od->attrs.find(ve->attrBare);
            if (it != od->attrs.end()) {
                // (a write while the object is constructed counts for `is required`)
                if (g_attrInitWatchers.load(std::memory_order_relaxed)) noteAttrInit(od, &it->second);
                return it->second;
            }
        }
    }
    Value* p = nullptr;
    if (!own) p = I.lvalueOf(node);
    else evalWithSelf(I, self, node, true, &p, own);
    if (!p) throw RakuError{Value::typeObj("X::AdHoc"), "Cannot assign to attribute " + ve->name};
    return *p;
}

} // namespace rakupp
