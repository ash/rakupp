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
        bp->pos.push_back(BindParam{nullptr, nullptr, -1, LeanNone, false, false, false});   // (planTakes reads no more of it)
        dump();
        return bp.release();
    }
    if (!c.ci().params || !c.ci().padLayout) return nullptr;
    bool optionalSeen = false;
    for (auto& p : *c.ci().params) {
        if (p.sigil != '$' || p.slurpy || p.invocant || p.isRw || p.isRaw || p.subSig || p.litVal ||
            p.whereExpr || p.hadWhere || p.defConstraint == 2 || p.coerce || p.typeCapture ||
            p.typeFromCapture || p.codeSig || !p.captureName.empty() || p.padSlot < 0 ||
            (const void*)p.padOwner != (const void*)c.ci().padLayout.get() ||
            (p.name.size() > 2 && (p.name[1] == '!' || p.name[1] == '.')))
            return nullptr;
        signed char k = leanTypeOf(p.type, false);
        // a type that is no core LeanType: a class, as the scope of the whole
        // program knows it (typeCheckBind's own shortcut); a role or a subset
        // is checked by name, which is bindParams' to do
        if (k < 0) {
            if (!I || I->paramObjKind(p) != 1) return nullptr;   // (a class: coerceViaTypeVar has nothing to do)
            if (((const ClassInfo*)(const void*)p.objAcceptCls)->isRole) return nullptr;
            k = LeanCls;
        }
        if (p.defConstraint == 1 && k == LeanNone) return nullptr;
        BindParam b{&p, nullptr, p.padSlot, k, p.isCopy, false, false};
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
    static const char* const checkName[] = {"", "num", "int", "Num", "Int", "Str", "class"};
    if (topic) return ", a bare block: its argument is `$_`";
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
    env->pad[b.slot] = std::move(v);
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

// planTakes and bindByPlan (CallLanes.h) as calls, for the method lane: inline
// there, they cost every method call that has no plan a few instructions
bool Interpreter::planTakesCall(const BindPlan& bp, const ValueList& args) { return planTakes(bp, args); }
uint64_t Interpreter::bindByPlanCall(const BindPlan& bp, ValueList& args, std::shared_ptr<Env>& env) {
    return bindByPlan(bp, args, env);
}

}  // namespace rakupp
