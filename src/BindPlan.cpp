// BindPlan.cpp — building a signature's bind plan, and binding by it
// (see BindPlan.h)
#include "BindPlan.h"
#include "CallLanes.h"

namespace rakupp {

Value unpassedDefault(const std::string& type0, char sigil, bool blockParam, Env* scope);   // (InterpreterCore.cpp)

void bindPlanFree(const BindPlan* p) { delete p; }

// A parameter typed by a user class, or Mu: what its type name means, resolved
// once per symbol generation (Param::objAcceptKey). 0 neither, 1 a class
// (Param::objAcceptCls), 2 Mu.
unsigned Interpreter::paramObjKind(const Param& p) {
    const uint64_t gen = (g_symbolGen.load(std::memory_order_relaxed) + 1) << 2;
    uint64_t k = p.objAcceptKey;
    if ((k & ~uint64_t(3)) != gen) {
        unsigned kind = 0;
        const std::string& t = p.type;
        if (!t.empty() && !p.litVal && !p.codeSig && !p.typeCapture && !p.typeFromCapture && !p.coerce &&
            p.defConstraint != 2 && typeNameLead(t[0]) &&
            t.find_first_of("[(") == std::string::npos && !subsets_.count(t)) {
            if (t == "Mu") kind = p.defConstraint ? 0 : 2;
            else if (auto it = classes_.find(t); it != classes_.end() && it->second) {
                p.objAcceptCls = (const void*)it->second.get();
                kind = 1;
            }
        }
        k = gen | kind;
        p.objAcceptKey = k;
    }
    return (unsigned)(k & 3);
}

static bool classIsa(const ClassInfo* x, const ClassInfo* want) {
    for (; x; x = x->parent.get()) {
        if (x == want) return true;
        for (auto& pp : x->extraParents) if (classIsa(pp.get(), want)) return true;
    }
    return false;
}

// The class a container's element type names, when every instance of it or of a
// class below it conforms (paramObjKind's rule: no subset, no parameterization,
// no smiley, and no name the scope may read as another type). Null otherwise.
const ClassInfo* Interpreter::classOfTypeName(const std::string& t) {
    if (t.empty() || !typeNameLead(t[0]) || touched(Touch::CoreName)) return nullptr;
    auto it = classes_.find(t);
    if (it == classes_.end() || !it->second || t.find_first_of("[(") != std::string::npos || subsets_.count(t)) return nullptr;
    return it->second.get();
}
bool objectIsA(const Value& v, const ClassInfo* want) {
    return want && v.t == VT::Object && v.hashKind.empty() && v.obj() && v.obj()->cls && classIsa(v.obj()->cls.get(), want);
}

// …and, for kind 1, whether `v` is an instance of that class or of one below
// it (a defined one, under `:D`): a value every check of typeCheckBind passes.
bool Interpreter::paramObjAccepts(const Param& p, const Value& v) {
    if (v.t != VT::Object || !v.obj() || !v.obj()->cls) return false;
    const ClassInfo* want = (const ClassInfo*)(const void*)p.objAcceptCls;
    return want && classIsa(v.obj()->cls.get(), want) && (p.defConstraint != 1 || isDefined(v));
}

// A default the plan takes: a literal, which is the same value on every call
// and reads nothing. `scoped`: evaluating it looks an operator up (`-1`).
static bool literalDefault(const Expr* e, bool& scoped, const Expr*& lit) {
    scoped = false; lit = e;
    switch (e->kind) {
        case NK::IntLit: case NK::StrLit: case NK::BoolLit: return true;
        case NK::NumLit: return !static_cast<const NumLit*>(e)->imaginary;
        case NK::InterpStr:   // "abc": a literal when nothing in it interpolates
            for (auto& part : static_cast<const InterpStr*>(e)->parts)
                if (!part || part->kind != NK::StrLit) return false;
            scoped = true;
            return true;
        case NK::Unary: {
            auto* u = static_cast<const Unary*>(e);
            if (u->postfix || u->op != "-" || !u->operand) return false;
            const NK k = u->operand->kind;
            if (k != NK::IntLit && !(k == NK::NumLit && !static_cast<const NumLit*>(u->operand.get())->imaginary))
                return false;
            scoped = true; lit = u->operand.get();
            return true;
        }
        default: return false;
    }
}

// A core type that only a dispatch checks (BindPlan::judged): any value it
// matched binds as it is. No native (which wraps) and no Positional or
// Iterable (which bind a Seq as a List).
static bool judgedCoreType(const std::string& t) {
    for (const char* n : {"Any", "Mu", "Cool", "Real", "Numeric", "Stringy", "Rat", "FatRat", "Complex", "Bool"})
        if (t == n) return true;
    return false;
}

// Whether a plan that leaves something to the dispatch (BindPlan::judged) may
// bind this call's arguments: a dispatch matched them, and no `where` left a
// `$/` the body is to see; or the `where` is a comparison that answers here
// (plainWherePasses), for a candidate called by itself.
bool Interpreter::planJudged(const BindPlan& bp, const Callable& c, const ValueList& args, bool judged) {
    size_t i = 0;
    for (auto& a : args) {
        if (isNamedArg(a)) continue;
        if (i == bp.pos.size()) return false;
        const Param& p = *bp.pos[i++].p;
        if (judged && !(p.whereExpr && p.whereMatched)) continue;
        if (p.litVal || judgedCoreType(p.type) || !plainWherePasses(c, p, a, tctx())) return false;
    }
    return true;
}

static bool onlyReadsTopic(Interpreter* I, Callable& block);   // (below, with the topic's way back)
BindPlan* buildBindPlan(Interpreter* I, Callable& c) {
    auto bp = std::make_unique<BindPlan>();
    bp->sig = c.ci().params;
    bp->block = c.ci().isBlock;
    const auto dump = [&] {
        if (const char* e = std::getenv("RAKUPP_BIND_PLAN"); e && *e && *e != '0')
            std::fprintf(stderr, "bind plan: %s%s\n", c.ci().name.empty() ? "<anon>" : c.ci().name.c_str(),
                         bp->describe().c_str());
    };
    // a bare block (plainSubShape asks for one that reads no `@_` or `%_`)
    if (c.ci().isBlock && !c.ci().hadSig) {
        if (c.ci().params && !c.ci().params->empty()) return nullptr;
        bp->topic = true;
        bp->topicWrites = !c.ci().body || !onlyReadsTopic(I, c);
        // (the layout was made at the first call, by the same test; where
        // the two answers differ the block is taken to write, and the
        // write-back finds the topic in either place: rawTopicBack)
        if (const PadLayout* L = c.ci().padLayout.get(); L && !bp->topicWrites)
            if (auto it = L->byName.find(g_topicName); it != L->byName.end()) bp->topicSlot = it->second;
        bp->pos.push_back(BindParam{nullptr, nullptr, -1, LeanNone, false, false, false});   // (planTakes reads no more of it)
        dump();
        return bp.release();
    }
    if (!c.ci().params || !c.ci().padLayout) return nullptr;
    bool optionalSeen = false;
    const bool multi = c.ci().isMultiCandidate || c.ci().declaredMulti;
    for (auto& p : *c.ci().params) {
        const bool anon = p.name.empty() || p.name == "$";
        if (p.sigil != '$' || p.slurpy || p.invocant || p.isRw || p.isRaw || p.subSig ||
            p.hadWhere || p.defConstraint == 2 || p.coerce || p.typeCapture ||
            p.typeFromCapture || p.codeSig || !p.captureName.empty() ||
            (!anon && (p.padSlot < 0 || (const void*)p.padOwner != (const void*)c.ci().padLayout.get())) ||
            (p.name.size() > 2 && (p.name[1] == '!' || p.name[1] == '.')))
            return nullptr;
        signed char k = leanTypeOf(p.type, false);
        // what a multi's dispatch settles before its candidate runs: a `where`,
        // a literal, a core type with no check of its own here. (A parameter
        // the call may leave out is the general binder's: its `where` runs on
        // the default.)
        const bool core = k < 0 && judgedCoreType(p.type) && !p.typeFromCapture;
        if (p.whereExpr || p.litVal || core) {
            if (!multi || p.named || p.optional || p.defaultVal || p.memberLit > 0) return nullptr;
            bp->judged = true;
            if (core) k = LeanNone;
        }
        // a type that is no core LeanType: a class, as the scope of the whole
        // program knows it (typeCheckBind's own shortcut); a role or a subset
        // is checked by name, which is bindParams' to do
        if (k < 0) {
            if (!I || I->paramObjKind(p) != 1) return nullptr;   // (a class: coerceViaTypeVar has nothing to do)
            if (((const ClassInfo*)(const void*)p.objAcceptCls)->isRole) return nullptr;
            k = LeanCls;
        }
        if (p.defConstraint == 1 && k == LeanNone && !core) return nullptr;
        BindParam b{&p, nullptr, anon ? -1 : (int)p.padSlot, k, p.isCopy, false, false};
        b.copyTyped = p.isCopy && p.name.size() > 1 && !p.type.empty() && nominalDeclType(p.type);
        // a named one: the names it answers to, as bindParams looks them up
        if (p.named) {
            if (p.name.size() < 2 || bp->named.size() == 64 || k == LeanNum || k == LeanInt) return nullptr;
            const unsigned char at = (unsigned char)bp->named.size();
            bool own = true;   // (two parameters under one name are bindParams')
            auto answers = [&](const std::string& n) {
                if (const int had = bp->nameIndex(n); had < 0) bp->names.push_back({n, at});
                else if (had != at) own = false;
            };
            answers(p.namedKey.empty() ? p.name.substr(1) : p.namedKey);
            if (p.aliasBoth) answers(p.name.substr(1));
            for (auto& ak : p.aliasKeys) answers(ak);
            if (!own) return nullptr;
            if (p.required) bp->requiredNamed |= (uint64_t)1 << at;
        }
        if (p.named ? !p.required : p.optional || p.defaultVal) {
            // (a native one wraps what it is given, a `:D` one refuses to go
            // unpassed: both are the general binder's)
            if (k == LeanNum || k == LeanInt) return nullptr;
            if (p.defaultVal) {
                const Expr* lit = nullptr;
                if (!literalDefault(p.defaultVal.get(), b.dfltScoped, lit)) return nullptr;
                // …and a default of another type than the parameter's is refused there
                if (k != LeanNone) {
                    if (k == LeanCls || !I) return nullptr;
                    if (!leanArgFits(I->eval(const_cast<Expr*>(lit)), k)) return nullptr;
                }
                b.dflt = p.defaultVal.get();
            }
            else if (p.defConstraint == 1) return nullptr;
            if (!p.named) optionalSeen = true;
        }
        else if (p.named) { if (p.defaultVal) return nullptr; }
        else if (optionalSeen) return nullptr;
        else bp->required++;
        if (k != LeanNone) bp->checks = true;
        (p.named ? bp->named : bp->pos).push_back(b);
    }
    dump();
    return bp.release();
}

std::string BindPlan::describe() const {
    static const char* const checkName[] = {"", "num", "int", "Num", "Int", "Str", "class", "Bool"};
    if (topic) return std::string(", a bare block: its argument is `$_`") + (topicWrites ? ", which it may write" : "");
    std::string out = std::string(block ? ", a block" : "") + " (" + std::to_string(required) + " of " + std::to_string(pos.size()) + " required)";
    auto one = [&](const BindParam& b, bool optional) {
        out += "\n  slot " + std::to_string(b.slot) + "  " + b.p->name;
        if (b.check) out += std::string("  is ") + checkName[(int)b.check] + (b.check == LeanCls ? " " + b.p->type : "") +
                            (b.p->defConstraint == 1 ? ":D" : "");
        if (b.copy) out += b.copyTyped ? "  copy, typed" : "  copy";
        if (b.dflt) out += b.dfltScoped ? "  default (scoped)" : "  default";
        else if (optional) out += "  optional";
    };
    for (auto& b : pos) one(b, &b - pos.data() >= (ptrdiff_t)required);
    for (auto& b : named) {
        const size_t at = &b - named.data();
        one(b, !(requiredNamed >> at & 1));
        out += "  named";
        for (auto& n : names) if (n.param == at) out += " :" + n.name;
    }
    return out;
}

// A parameter the call did not pass, bound as bindParams' default and
// unpassed arms bind it: a literal default is its value, an optional with
// none its type object; read-only unless `is copy`.
void bindUnpassed(Interpreter& I, const BindParam& b, std::shared_ptr<Env>& env, bool block) {
    Value v;
    if (!b.dflt) v = unpassedDefault(b.p->type, '$', block, env.get());
    else if (!b.dfltScoped) v = I.eval(const_cast<Expr*>(b.dflt));
    else {   // in the scope being built, as any default is
        ExecContext& t = I.tctx();
        auto saved = std::move(t.cur); t.cur = env;
        try { v = I.eval(const_cast<Expr*>(b.dflt)); } catch (...) { t.cur = std::move(saved); throw; }
        t.cur = std::move(saved);
    }
    itemizeScalar(v);
    v.readonly = !b.copy;
    if (b.copy) {
        v.immutableBind = false;
        if (b.copyTyped) env->x().varDefault[b.p->name] = Value::typeObj(b.p->type);
    }
    if (b.slot >= 0) env->pad[b.slot] = std::move(v);
}

const std::string g_topicName("$_");

// What a block refuses of a call the program writes, in Rakudo's words: a
// named argument (it has no `%_`), and for a bare one a positional beyond its
// topic. (Here and not where it is asked: callCallableRaw is every call's.)
void refuseBlockArgs(const ValueList& args, bool bare) {
    size_t npos = 0;
    for (auto& a : args) npos += !isNamedArg(a);
    if (bare && npos > 1)
        throw RakuError{Value::typeObj("X::AdHoc"), "Too many positionals passed; expected 0 or 1 arguments but got " + std::to_string(npos)};
    for (auto& a : args)
        if (isNamedArg(a)) throw RakuError{Value::typeObj("X::AdHoc"), "Unexpected named argument '" + a.s + "' passed"};
}

// A bare block's signature is `$_ is raw`: its topic is the argument itself,
// so `my $f = { $_ = 5 }; $f($x)` sets $x, and `$f(3)` has nothing to set.
// Here the topic is a copy of the argument, and what the block left in it is
// stored into the argument when the call ends, as a list method's block
// writes its element (topicWriteBack). No link from the topic to the
// variable: an rw link (setupRwLinks) costs every later assignment of the
// program a look (anyRwLinks_), and nearly every block only reads its topic.

// Most blocks only read their topic (`{ $_ + 1 }`, `{ .name eq 'a' }`), and a
// call of one has nothing to put back. onlyReadsTopic says so from the body
// alone, once per block (BindPlan::topicWrites). What it clears:
//
//   * variables read, literals, value operators, subscripts, method calls;
//   * assignments and `++` to a variable that is not the topic
//     (`{ $sum += $_ }`, `{ my $n = $_; … }`);
//   * `if`, `unless`, `with`, `given`, `when`, `for`, `while`, `loop`,
//     `repeat`, `return`, `next` and `last`, when what they hold is clear
//     and they bind nothing by reference;
//   * a block or a pointy block in it, on the same terms (`.map({ $_ * 2 })`;
//     its own `$_` is written through to what it was given, so a write
//     there counts as one here);
//   * a call of a sub by name, when the sub takes no argument by reference
//     (callKeepsArgs), and of a builtin that fills none.
//
// Anything else may write, and the block then takes the write-back path:
// `$_ = …`, `$_++`, `.=`, `s///`, a binding, a call of a routine held in a
// variable, a method that fills an undefined topic (`.push`). A method of a
// user's class with an `is rw` parameter is not seen: a method is found at
// the call, and such a block keeps the copy it had before.
static const std::unordered_set<std::string> g_topicFills{
    "push", "append", "unshift", "prepend", "splice", "subst-mutate", "STORE", "ASSIGN-POS", "ASSIGN-KEY",
    "BIND-POS", "BIND-KEY", "AT-POS", "AT-KEY", "DELETE-POS", "DELETE-KEY", "VAR", "return-rw", "take-rw", "undefine"};

// A call by name inside a bare block: can the routine write an argument?
// The sub the block's scope holds under that name (a `my &f` that holds some
// other routine is not judged), each candidate of a multi, or a builtin.
bool Interpreter::callKeepsArgs(Env* from, const Call* call) {
    if (call->callee || call->dotAmp || callSpecialName(call) || nameEvalsCode(call->name) || g_topicFills.count(call->name))
        return false;
    const Value* v = from->find(callAmpName(call));
    Callable* cc = v ? v->code() : nullptr;
    if (!cc) return !v && builtinPtr(call->name) != nullptr;
    const auto keeps = [&](Callable& r) {
        if (r.ci().builtin || r.ci().isBlock || !r.ci().hadSig || !r.ci().params || r.ci().name != call->name) return false;
        for (auto& p : *r.ci().params)   // (a slurpy's elements and a capture are the arguments themselves)
            if (p.isRw || p.isRaw || p.slurpy || p.subSig || !p.captureName.empty() ||
                p.name.empty() || !std::strchr("$@%&", p.name[0]))
                return false;
        return true;
    };
    if (!cc->ci().isMultiDispatcher) return keeps(*cc);
    for (auto& cand : cc->cold().candidates)
        if (Callable* k = cand.code(); !k || !keeps(*k)) return false;
    return !cc->cold().candidates.empty();
}

// The operators that compute a value from their operands and store nothing
// (…and the prefixes, of which `+ - ~ | ^` are spelled as an infix is).
static const std::unordered_set<std::string> valueOps{
    "+", "-", "*", "/", "%", "%%", "**", "div", "mod", "~", "x", "xx", "==", "!=", "<", ">", "<=", ">=", "<=>",
    "eq", "ne", "lt", "gt", "le", "ge", "leg", "cmp", "===", "eqv", "&&", "||", "//", "and", "or", "^^", "xor", "min", "max",
    "~~", "!~~", "!==", "!eq", "!===", "!eqv", "=:=", "=~=", "before", "after", "andthen", "orelse", "notandthen",
    "gcd", "lcm", "+&", "+|", "+^", "+<", "+>", "~&", "~|", "~^", "?&", "?|", "?^", "|", "&", "^",
    "(elem)", "(cont)", "(|)", "(&)", "(-)", "(^)", "(<=)", "(>=)", "(<)", "(>)",
    "!", "?", "so", "not"};
bool topicPlainOp(const std::string& op) {
    return valueOps.count(op) && op != "~~" && op != "!~~" && op != "andthen" && op != "orelse" && op != "notandthen";
}

namespace {
struct TopicReads {
    Interpreter* I;
    Env* from;   // where a call's routine is looked up
    // a `for`'s or a `given`'s body, whose topic is the source's own container: the
    // variables the source reads (a store to one shows in the topic), and a method
    // handed the topic itself may take it `is rw`
    const std::set<std::string>* source = nullptr;
    bool otherVar(const Expr* e) const {   // a variable that is not the topic, or an element of one
        while (e && e->kind == NK::Index) e = static_cast<const Index*>(e)->base.get();
        return e && e->kind == NK::VarExpr && static_cast<const VarExpr*>(e)->name != g_topicName &&
               (!source || !source->count(static_cast<const VarExpr*>(e)->name));
    }
    bool hands(const std::vector<ExprPtr>& args) const {
        if (source) for (auto& a : args) if (a->kind == NK::VarExpr && static_cast<const VarExpr*>(a.get())->name == g_topicName) return true;
        return false;
    }
    // a name a construct binds: read-only, and no routine (callKeepsArgs looks a call up outside the block)
    static bool binder(const std::string& n) { return n.empty() || n[0] != '&'; }
    static bool binders(const std::vector<Param>& ps) {
        for (auto& p : ps)
            if (p.isRw || p.isRaw || p.slurpy || p.subSig || !p.captureName.empty() || p.name.empty() || !std::strchr("$@%", p.name[0]))
                return false;
        return true;
    }
    bool all(const std::vector<ExprPtr>& v) const { for (auto& x : v) if (!expr(x.get())) return false; return true; }
    bool stmts(const std::vector<StmtPtr>& v) const { for (auto& x : v) if (!stmt(x.get())) return false; return true; }
    bool body(const std::unique_ptr<Block>& b) const { return !b || stmts(b->stmts); }
    bool expr(const Expr* e) const {
        if (!e) return true;
        switch (e->kind) {
            case NK::IntLit: case NK::NumLit: case NK::StrLit: case NK::BoolLit: case NK::AllomorphLit:
            case NK::NameTerm: case NK::Whatever: case NK::SelfTerm: case NK::RegexLit:
                return true;
            case NK::VarExpr: {   // (`my $_`, and a `my &f` a later call would not find)
                auto* v = static_cast<const VarExpr*>(e);
                return !v->declare || (v->name != g_topicName && binder(v->name));
            }
            case NK::InterpStr: return all(static_cast<const InterpStr*>(e)->parts);
            case NK::ListExpr: return all(static_cast<const ListExpr*>(e)->items);
            case NK::ArrayLit: return all(static_cast<const ArrayLit*>(e)->items);
            case NK::HashLit: return all(static_cast<const HashLit*>(e)->items);
            case NK::Range: return expr(static_cast<const RangeExpr*>(e)->from.get()) && expr(static_cast<const RangeExpr*>(e)->to.get());
            case NK::Pair: return expr(static_cast<const PairExpr*>(e)->keyExpr.get()) && expr(static_cast<const PairExpr*>(e)->value.get());
            case NK::ChainExpr: {
                auto* c = static_cast<const ChainExpr*>(e);
                for (auto& op : c->ops) if (!valueOps.count(op)) return false;
                return all(c->operands);
            }
            case NK::Assign: {
                auto* a = static_cast<const Assign*>(e);
                return a->op != ":=" && a->op != "::=" && otherVar(a->target.get()) && expr(a->target.get()) && expr(a->value.get());
            }
            case NK::Binary: {
                auto* b = static_cast<const Binary*>(e);
                return valueOps.count(b->op) && expr(b->lhs.get()) && expr(b->rhs.get());
            }
            case NK::Unary: {
                auto* u = static_cast<const Unary*>(e);
                if (u->op == "++" || u->op == "--") return otherVar(u->operand.get()) && expr(u->operand.get());
                return (u->op == "decont" || (!u->postfix && valueOps.count(u->op))) && expr(u->operand.get());
            }
            case NK::Ternary: {
                auto* t = static_cast<const Ternary*>(e);
                return expr(t->cond.get()) && expr(t->then.get()) && expr(t->els.get());
            }
            case NK::Index: {
                auto* ix = static_cast<const Index*>(e);
                return ix->adverb.find("delete") == std::string::npos && expr(ix->base.get()) && expr(ix->index.get());
            }
            case NK::MethodCall: {
                auto* m = static_cast<const MethodCall*>(e);
                return !m->mutate && !m->hyper && !m->methodExpr && !m->bang && !m->allMode && m->methodQual.empty() &&
                       (otherVar(m->inv.get()) || !g_topicFills.count(m->method)) && !hands(m->args) && expr(m->inv.get()) && all(m->args);
            }
            case NK::Call: {
                auto* c = static_cast<const Call*>(e);
                return I->callKeepsArgs(from, c) && all(c->args);
            }
            case NK::BlockExpr: {
                auto* b = static_cast<const BlockExpr*>(e);
                return !b->isSub && !b->isMethodTerm && !b->isSubmethodTerm && b->phaser.empty() && b->userTraits.empty() &&
                       binders(b->params) && stmts(b->body);
            }
            default: return false;
        }
    }
    bool stmt(const Stmt* s) const {
        if (!s) return true;
        switch (s->kind) {
            case NK::ExprStmt: return expr(static_cast<const ExprStmt*>(s)->e.get());
            case NK::EmptyStmt: case NK::LastStmt: case NK::NextStmt: case NK::RedoStmt: return true;
            case NK::ReturnStmt: return !static_cast<const ReturnStmt*>(s)->isRw && expr(static_cast<const ReturnStmt*>(s)->value.get());
            case NK::Block: return stmts(static_cast<const Block*>(s)->stmts);
            case NK::VarDecl: {
                auto* d = static_cast<const VarDecl*>(s);
                for (auto& n : d->names) if (n == g_topicName || !binder(n)) return false;
                return d->op == "=" && expr(d->init.get());
            }
            case NK::IfStmt: {
                auto* f = static_cast<const IfStmt*>(s);
                for (auto& ps : f->branchParams) if (!ps.empty()) return false;
                for (auto& n : f->branchVars) if (!binder(n)) return false;
                for (auto& br : f->branches) if (!expr(br.first.get()) || !body(br.second)) return false;
                return f->elseParams.empty() && binder(f->thenVar) && binder(f->elseVar) && body(f->elseBlock);
            }
            case NK::WhileStmt: {
                auto* w = static_cast<const WhileStmt*>(s);
                return w->params.empty() && binder(w->var) && expr(w->cond.get()) && body(w->body);
            }
            case NK::ForStmt: {
                auto* f = static_cast<const ForStmt*>(s);
                for (auto t : f->varTraits) if (t) return false;
                for (auto& n : f->vars) if (!binder(n)) return false;
                return !f->rwVars && !f->hyper && f->params.empty() && expr(f->list.get()) && body(f->body);
            }
            case NK::GivenStmt: {
                auto* g = static_cast<const GivenStmt*>(s);
                return g->params.empty() && g->elseParams.empty() && binder(g->var) && binder(g->elseVar) &&
                       expr(g->topic.get()) && body(g->body) && body(g->elseBody);
            }
            case NK::WhenStmt: return expr(static_cast<const WhenStmt*>(s)->cond.get()) && body(static_cast<const WhenStmt*>(s)->body);
            case NK::LoopStmt: {
                auto* l = static_cast<const LoopStmt*>(s);
                return expr(l->init.get()) && expr(l->cond.get()) && expr(l->incr.get()) && body(l->body);
            }
            case NK::RepeatStmt: {
                auto* r = static_cast<const RepeatStmt*>(s);
                return binder(r->var) && expr(r->cond.get()) && body(r->body);
            }
            default: return false;
        }
    }
};
}
static bool onlyReadsTopic(Interpreter* I, Callable& block) { return TopicReads{I, I->callsFrom(block)}.stmts(*block.ci().body); }
// The variables the items of a `for`'s or a `given`'s source are reached from
static void sourceNames(const Expr* e, std::set<std::string>& out) {
    while (e) {
        if (e->kind == NK::VarExpr) { out.insert(static_cast<const VarExpr*>(e)->name); return; }
        if (e->kind == NK::ListExpr) { for (auto& x : static_cast<const ListExpr*>(e)->items) sourceNames(x.get(), out); return; }
        e = e->kind == NK::Index ? static_cast<const Index*>(e)->base.get()
          : e->kind == NK::MethodCall ? static_cast<const MethodCall*>(e)->inv.get()
          : e->kind == NK::Unary ? static_cast<const Unary*>(e)->operand.get() : nullptr;
    }
}
bool bodyReadsTopic(Interpreter* I, const std::vector<StmtPtr>& body, Env* from) {
    const std::set<std::string> none;
    return TopicReads{I, from, &none}.stmts(body);
}
bool bodyReadsTopic(Interpreter* I, const Block* body, const Expr* source, Env* from) {
    std::set<std::string> names;
    sourceNames(source, names);
    return !body || TopicReads{I, from, &names}.stmts(body->stmts);
}
bool topicReadOnly(Interpreter* I, Callable& c) {
    return I && c.ci().isBlock && !c.ci().hadSig && !c.ci().isSigLiteral && c.ci().body && c.ci().placeholders.empty() &&
           (!c.ci().params || c.ci().params->empty()) && !I->blockTakesAtArgs(c) && onlyReadsTopic(I, c);
}

// An argument that can be stored into without running anything a second
// time: a `$` variable, or elements of a variable named by variables and
// literals (`@a[$i]`, `%h<k>[0]`). `keys` collects the subscripts that are
// variables, outermost first (TopicKeys of them at most).
enum { TopicKeys = 4 };
static bool plainVar(const Expr* e) {
    return e->kind == NK::VarExpr && !static_cast<const VarExpr*>(e)->declare && static_cast<const VarExpr*>(e)->name.size() > 1;
}
static bool storablePath(const Expr* e, const VarExpr** keys, int& nk) {
    for (;;) {
        if (e->kind == NK::VarExpr) return plainVar(e);
        if (e->kind != NK::Index) return false;
        auto* ix = static_cast<const Index*>(e);
        if (!ix->base || !ix->index || !ix->adverb.empty() || ix->multiDim || ix->zen || ix->semicolonSub) return false;
        const Expr* k = ix->index.get();
        if (plainVar(k) && static_cast<const VarExpr*>(k)->name[0] == '$') {
            if (nk == TopicKeys) return false;
            keys[nk++] = static_cast<const VarExpr*>(k);
        }
        else if (k->kind != NK::StrLit && k->kind != NK::IntLit) return false;
        e = ix->base.get();
    }
}

// rawTopicArg, at bind time: the argument expression the topic goes back to,
// or null. A value that has no container makes the topic read-only, and so
// does an Array or a Hash variable: the topic is that Array, which takes a
// `.push` or an element and refuses an assignment. Any other argument (a
// call's result, a flattened one) leaves the topic a copy, as it was.
//
// An element is found again by its subscripts, and the block may have moved
// them (`{ $_ = 9; $i++ }(@a[$i])` writes the element $i named when the call
// began): each variable subscript is kept as it is now, under the block's
// frame (ExecContext::topicKeys).
Expr* Interpreter::rawTopicArg(const std::vector<ExprPtr>& argExprs, Value& topic, const Env& frame) {
    if (argExprs.size() != 1 || !argExprs[0]) return nullptr;
    Expr* ae = argExprs[0].get();
    if (ae->kind == NK::VarExpr) {
        auto* ve = static_cast<const VarExpr*>(ae);
        if (ve->declare || ve->name.size() < 2) return nullptr;
        const char sg = ve->name[0], c1 = ve->name[1];
        if (sg == '$' && !(c1 >= '0' && c1 <= '9')) return ae;   // (`$0` is no container)
        if (sg == '$' || ((sg == '@' || sg == '%') && selfContainer(topic))) topic.readonly = topic.immutableBind = true;
        return nullptr;
    }
    if (ae->kind != NK::Index) {
        if (argIsNeverContainer(ae) || (ae->kind == NK::Unary && static_cast<const Unary*>(ae)->op == "decont"))   // (`$x<>`)
            topic.readonly = topic.immutableBind = true;
        return nullptr;
    }
    if (!static_cast<const Index*>(ae)->adverb.empty()) { topic.readonly = topic.immutableBind = true; return nullptr; }   // (`@a[0]:v`)
    const VarExpr* keys[TopicKeys];
    int nk = 0;
    if (!storablePath(ae, keys, nk)) return nullptr;
    for (int i = 0; i < nk; i++) tctx().topicKeys.emplace_back(&frame, eval(const_cast<VarExpr*>(keys[i])));
    return ae;
}

// …and when the call ends: the topic, if the block changed it, stored into
// that argument by an assignment in the caller's scope, so a typed variable
// checks it and a native one converts it. A read-only variable (a parameter
// handed on) refuses in Rakudo's words. `soft`: on the way out of a `die`, a
// `return` or a `next`, where a refusal is not raised.
void Interpreter::rawTopicBack(Env& frame, Expr*& topicArg, const Value& was, const std::shared_ptr<Env>& caller, bool soft) {
    Expr* ae = std::exchange(topicArg, nullptr);
    // this frame's subscripts, and with them any a frame inside it left behind
    auto& tk = tctx().topicKeys;
    size_t first = 0, last = 0;
    if (ae->kind == NK::Index && !tk.empty()) {
        last = tk.size();
        while (last > 0 && tk[last - 1].first != &frame) last--;
        first = last;
        while (first > 0 && tk[first - 1].first == &frame) first--;
    }
    const Value* now = frame.localRaw(g_topicName);   // (the name map, or the pad slot)
    if (now && frame.ex && frame.ex->topicRebound) now = &frame.ex->topicBefore;   // (`$_ := EXPR` in the block: what it held then)
    // (the same bytes are the same value, which is what an untouched topic holds; sameRep judges the rest)
    if (!now || !std::memcmp((const void*)now, (const void*)&was, sizeof(Value)) || now->sameRep(was)) {
        if (last) tk.resize(first);
        return;
    }
    std::vector<Value> keys;
    for (size_t i = first; i < last; i++) keys.push_back(std::move(tk[i].second));
    if (last) tk.resize(first);
    storeTopicBack(*now, ae, caller, soft, keys);
}
void Interpreter::storeTopicBack(const Value& topic, Expr* ae, const std::shared_ptr<Env>& caller, bool soft, std::vector<Value>& keys) {
    static const std::string held("\x01topic");
    ExecContext& t = tctx();
    std::shared_ptr<Env> saved = t.cur;
    // `ARG = <the topic>`, in a scope of its own under the caller's that holds the value
    auto scope = makeSlabShared<Env>();
    scope->parent = caller;
    Value v = topic;
    v.readonly = v.immutableBind = false;
    Assign store;
    store.op = "=";
    // (an untyped topic that was assigned Nil holds Any, and Nil gives the variable its own default)
    if (v.t == VT::Any) store.value = std::make_unique<NameTerm>("Nil");
    else store.value = std::make_unique<VarExpr>(held);
    scope->define(held, std::move(v));
    store.target.reset(ae);   // (borrowed: released below, whatever happens)
    // a subscript the block moved is put back for the length of the store
    std::vector<std::pair<Value*, Value>> moved;
    const VarExpr* kn[TopicKeys];
    int nk = 0;
    if (!keys.empty() && storablePath(ae, kn, nk) && (size_t)nk == keys.size())
        for (int i = 0; i < nk; i++)
            if (Value* cur = caller->find(kn[i]->name); cur && !cur->sameRep(keys[i])) {
                moved.emplace_back(cur, *cur);
                *cur = keys[i];
            }
    struct Lend {
        Assign& a; ExecContext& t; std::shared_ptr<Env>& s; std::vector<std::pair<Value*, Value>>& m;
        ~Lend() { (void)a.target.release(); t.cur = std::move(s); for (auto& p : m) *p.first = std::move(p.second); }
    } lend{store, t, saved, moved};
    t.cur = scope;
    try {
        if (ae->kind == NK::VarExpr)
            if (const Value* cv = caller->find(static_cast<const VarExpr*>(ae)->name); cv && cv->readonly)
                throw RakuError{Value::typeObj("X::AdHoc"), "Cannot assign to an immutable value"};
        evalAssign(&store, true);
    }
    catch (...) { if (!soft) throw; }
}

// planTakes and bindByPlan (CallLanes.h) as calls, for the method lane: inline
// there, they cost every method call that has no plan a few instructions
bool Interpreter::planTakesCall(const BindPlan& bp, const ValueList& args) { return planTakes(bp, args); }
bool Interpreter::laneTakesCall(const BindPlan& bp, Callable& c, const ValueList& args, const std::vector<ExprPtr>* rwArgs, bool judged) {
    return laneTakes(bp, c, args, rwArgs, judged);
}
uint64_t Interpreter::bindByPlanCall(const BindPlan& bp, ValueList& args, std::shared_ptr<Env>& env) {
    return bindByPlan(bp, args, env);
}

}  // namespace rakupp
