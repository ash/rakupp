// SealReport.cpp — `--seal-report`: SPEED-PLAN Part S, phase S0
//
// Measures only. It tells whether a program is sealed (nothing in it can change
// what a name means after the parse), why not, and how many sites sealing would
// settle. Nothing the engine runs reads it. The run-time reaches are the ones
// Pads already watches for (Pads.cpp ShareSweep), taken at the program level and
// widened to what changes a TYPE: augment, the meta-object protocol, wrap.
#include "SealReport.h"
#include "Ast.h"
#include "AstSerial.h"
#include <cctype>
#include <ostream>
#include <set>
#include <unordered_set>

namespace rakupp {
bool isPragmaName(const std::string& name);              // Interpreter.cpp

namespace {
// the pseudo-packages that reach a frame not lexically around the code (Pads.cpp)
bool shareIsDynScopePkg(const std::string& p) {
    return p == "CALLER" || p == "CALLERS" || p == "DYNAMIC" || p == "CLIENT";
}
bool shareChainHasDynScope(const std::string& chain) {
    for (size_t b = 0;;) {
        size_t c = chain.find("::", b);
        if (shareIsDynScopePkg(chain.substr(b, c == std::string::npos ? std::string::npos : c - b))) return true;
        if (c == std::string::npos) return false;
        b = c + 2;
    }
}

const std::string* literalOf(const Expr* e) {
    if (e && e->kind == NK::InterpStr && static_cast<const InterpStr*>(e)->parts.size() == 1)
        e = static_cast<const InterpStr*>(e)->parts[0].get();
    return e && e->kind == NK::StrLit ? &static_cast<const StrLit*>(e)->v : nullptr;
}

// the methods of a chain S3 would fuse first, and the ones a chain is made of
const std::set<std::string> kFuse = {"map", "grep", "first", "head", "sum", "elems", "join", "sort", "classify"};
const std::set<std::string> kChain = {"map", "grep", "first", "head", "tail", "sum", "elems", "join", "sort",
                                      "classify", "categorize", "unique", "squish", "reverse", "min", "max",
                                      "minmax", "flat", "kv", "pairs", "keys", "values", "antipairs", "rotor",
                                      "batch", "skip", "Bool", "so", "list", "List", "Array", "eager", "cache",
                                      "produce", "reduce", "pick", "roll", "words", "lines", "comb", "split",
                                      "Set", "Bag", "Mix", "Hash", "hash", "deepmap", "duckmap", "toggle"};
// meta-object calls that change a type
const std::set<std::string> kMopWrite = {"add_method", "add_multi_method", "add_private_method", "add_attribute",
                                         "compose", "add_parent", "add_role", "add_fallback", "add_trustee",
                                         "set_name", "add_meta_method", "add_stash", "set_rw", "add_enum_value",
                                         "add_submethod", "set_hidden", "set_language_revision"};

// pass 1: what the program declares
struct Decls : AstVisitor {
    std::set<std::string> subs, multis, methods, attrs, types;
    SealReport* r = nullptr;
    void stmt(Stmt& s) override {
        if (s.kind == NK::SubDecl) {
            auto& d = static_cast<SubDecl&>(s);
            if (d.isMethod || d.isSubmethod) { if (!d.name.empty()) methods.insert(d.name); return; }
            if (d.name.empty()) return;
            subs.insert(d.name);
            r->subs++;
            if (d.isMulti) { multis.insert(d.name); r->multis++; }
        }
        else if (s.kind == NK::ClassDecl) {
            auto& c = static_cast<ClassDecl&>(s);
            if (!c.name.empty()) types.insert(c.name);
            if (c.isPackage && !c.isRole && !c.isGrammar && c.attrs.empty() && c.methods.empty()) return;
            r->classes++;
            r->classAttrs += (int)c.attrs.size();
            r->classMethods += (int)c.methods.size();
            for (auto& a : c.attrs) attrs.insert(a.name);
            for (auto& m : c.methods) if (m && !m->name.empty()) methods.insert(m->name);
        }
        else if (s.kind == NK::SubsetDecl) types.insert(static_cast<SubsetDecl&>(s).name);
        else if (s.kind == NK::EnumDecl) types.insert(static_cast<EnumDecl&>(s).name);
    }
};

// pass 2: the breaks, the reaches and the sites
struct Count : AstVisitor {
    SealReport& r;
    const Decls& d;
    std::unordered_set<const Expr*> inner;     // links of a chain already recorded
    int at = 0;                                // the line of the nearest node that has one
    explicit Count(SealReport& rep, const Decls& dd) : r(rep), d(dd) {}

    void brk(int line, const char* what) { r.breaks.push_back({line > 0 ? line : at, what}); }
    void reach(int line, const char* what) { r.reaches.push_back({line > 0 ? line : at, what}); }

    void text(int line, const std::string& t) {
        for (const char* k : {"CALLER", "DYNAMIC", "callframe", "CLIENT::"})
            if (t.find(k) != std::string::npos) { brk(line, "a regex reaches a caller's frame"); return; }
        for (const char* k : {"EVAL", "::("})
            if (t.find(k) != std::string::npos) { reach(line, "a regex may name things at run time"); return; }
    }
    void var(const VarExpr& v) {
        if (v.viaPseudoPkg && shareIsDynScopePkg(v.d().pseudoPkg)) brk(v.line, "a caller's variable");
        if (v.declare) return;
        const std::string& n = v.name;
        if (n.size() > 1 && n[0] == '&' &&
            (n.find("EVAL") != std::string::npos || n.find("callframe") != std::string::npos))
            brk(v.line, "&EVAL or &callframe as a value");
        if (n.size() < 2) return;
        char tw = n[1];
        if (tw == '*') r.dynamics++;
        else if (tw == '!') r.attrs++;
        else if (tw == '.') r.accessors++;
        else if (tw == '?' || n == "$_" || n == "$/" || n == "$!" || n == "@_" || n == "%_" || std::isdigit((unsigned char)tw))
            r.specials++;
        else if (n.find("::") != std::string::npos || v.pkgSymbol) r.pkgNames++;
        else r.lexicals++;
    }
    void call(const Call& c) {
        const std::string& n = c.name;
        if (nameEvalsCode(n) || (n.compare(0, 6, "CORE::") == 0 && nameEvalsCode(n.substr(6)))) brk(c.line, "EVAL");
        else if (n == "callframe" || n == "__client-lookup") brk(c.line, "callframe or CLIENT::");
        else if (n == "__pseudo-stash") {
            const std::string* a0 = c.args.empty() ? nullptr : literalOf(c.args[0].get());
            if (!a0 || shareChainHasDynScope(*a0)) brk(c.line, "a dynamic-scope pseudo-stash");
            else reach(c.line, "a pseudo-stash hands out the scope");
        }
        else if (n == "__sym-lookup") {
            const std::string* a0 = c.args.empty() ? nullptr : literalOf(c.args[0].get());
            if (!a0) brk(c.line, "a computed name lookup");
            if (c.args.size() > 2) {
                const std::string* a2 = literalOf(c.args[2].get());
                if (a2 && shareChainHasDynScope(*a2)) brk(c.line, "a dynamic-scope pseudo-package");
            }
        }
        else if (n == "__stash__") reach(c.line, "the scope's names are read at run time");
        if (n.empty()) { r.codeCalls++; return; }
        if (n.compare(0, 2, "__") == 0) return;
        if (d.multis.count(n)) { r.userCalls++; r.multiCalls++; }
        else if (d.subs.count(n)) r.userCalls++;
        else r.builtinCalls++;
    }
    // a chain: this call and the calls its source is, outermost first
    static const Expr* source(const Expr* e) {
        if (e->kind == NK::MethodCall) return static_cast<const MethodCall*>(e)->inv.get();
        auto* c = static_cast<const Call*>(e);
        return c->args.empty() ? nullptr : c->args.back().get();
    }
    static const std::string* link(const Expr* e) {
        if (!e) return nullptr;
        if (e->kind == NK::MethodCall) {
            auto* m = static_cast<const MethodCall*>(e);
            if (m->meta || m->methodExpr || m->hyper || m->bang || !m->methodQual.empty()) return nullptr;
            return kChain.count(m->method) ? &m->method : nullptr;
        }
        if (e->kind == NK::Call) {
            auto* c = static_cast<const Call*>(e);
            return !c->callee && kChain.count(c->name) && !c->args.empty() ? &c->name : nullptr;
        }
        return nullptr;
    }
    // what a link's argument is: "" none, "{}" code (a block or a WhateverCode), "(…)" a value
    static bool isCode(const Expr* a) {
        while (a) {
            if (a->kind == NK::BlockExpr || a->kind == NK::Whatever) return true;
            if (a->kind == NK::Binary) a = static_cast<const Binary*>(a)->lhs.get();
            else if (a->kind == NK::MethodCall) a = static_cast<const MethodCall*>(a)->inv.get();
            else if (a->kind == NK::VarExpr) return static_cast<const VarExpr*>(a)->name[0] == '&';
            else return false;
        }
        return false;
    }
    static const char* argMark(const Expr* e) {
        const std::vector<ExprPtr>& args =
            e->kind == NK::MethodCall ? static_cast<const MethodCall*>(e)->args : static_cast<const Call*>(e)->args;
        size_t n = e->kind == NK::MethodCall ? args.size() : args.size() - 1;   // (a call's last one is the source)
        if (n == 0) return "";
        return isCode(args[0].get()) ? "{}" : "(…)";
    }
    void chain(const Expr* e) {
        if (inner.count(e) || !link(e)) return;
        std::vector<const Expr*> links;
        for (const Expr* x = e; x && link(x); x = source(x)) links.push_back(x);
        if (links.size() < 2) return;
        bool core = false, fusable = true;
        std::string s;
        for (auto it = links.rbegin(); it != links.rend(); ++it) {
            const std::string& n = *link(*it);
            if (n == "map" || n == "grep" || n == "first") core = true;
            if (!kFuse.count(n)) fusable = false;
            if (d.methods.count(n)) fusable = false;        // a user class answers this name too
            s += (*it)->kind == NK::Call ? " " + n : "." + n;
            s += argMark(*it);
            inner.insert(*it);
        }
        if (core) r.chains.push_back({e->line > 0 ? e->line : at, s.substr(s[0] == ' ' ? 1 : 0), fusable});
    }

    void expr(Expr& e) override {
        if (e.line > 0) at = e.line;
        switch (e.kind) {
            case NK::StrLit: {
                const std::string& v = static_cast<StrLit&>(e).v;
                if (v == "EVAL" || v == "EVALFILE") reach(e.line, "EVAL named by a string");
                break;
            }
            case NK::VarExpr: var(static_cast<VarExpr&>(e)); break;
            case NK::Call: call(static_cast<Call&>(e)); chain(&e); break;
            case NK::MethodCall: {
                auto& m = static_cast<MethodCall&>(e);
                if (m.method == kHyperInvoke) break;
                r.methods++;
                if (nameEvalsCode(m.method)) brk(m.line, "EVAL");
                if (m.methodExpr) reach(m.line, "a method named at run time");
                if (m.meta) {
                    r.metas++;
                    if (kMopWrite.count(m.method)) brk(m.line, "the meta-object protocol changes a type");
                    break;
                }
                if (m.method == "wrap" || m.method == "unwrap") brk(m.line, "a routine wrapped at run time");
                if (m.method == "new_type") brk(m.line, "a type made at run time");
                if (m.bang) r.privates++;
                if (m.inv && m.inv->kind == NK::SelfTerm) {
                    r.onSelf++;
                    if (d.attrs.count(m.method) && m.args.empty()) r.accessors++;
                }
                if (d.methods.count(m.method)) r.userNamed++;
                chain(&e);
                break;
            }
            case NK::Binary: {
                const std::string& op = static_cast<Binary&>(e).op;
                if (op == "does" || op == "but") reach(e.line, "a role mixed into a value at run time");
                break;
            }
            case NK::Unary: {
                auto& u = static_cast<Unary&>(e);
                if (u.op == "require" && !(u.operand && u.operand->kind == NK::NameTerm))
                    brk(e.line, "require of a computed name");
                break;
            }
            case NK::SymbolicRef: {
                auto& sr = static_cast<SymbolicRef&>(e);
                if (shareIsDynScopePkg(sr.pkg)) brk(e.line, "a caller's variable by name");
                else if (!(sr.nameExpr && sr.nameExpr->kind == NK::StrLit && sr.segs.empty()))
                    brk(e.line, "a symbol named at run time");
                break;
            }
            case NK::NameTerm: {
                const std::string& n = static_cast<NameTerm&>(e).name;
                if (n == "callframe" || n == "&callframe") brk(e.line, "callframe");
                else if (nameEvalsCode(n)) brk(e.line, "EVAL");
                else if (!n.empty() && std::isupper((unsigned char)n[0])) {
                    if (d.types.count(n)) r.userTypes++; else r.builtinTypes++;
                }
                break;
            }
            case NK::RegexLit: text(e.line, static_cast<RegexLit&>(e).pattern); break;
            case NK::SubstLit: { auto& s = static_cast<SubstLit&>(e); text(e.line, s.pattern); text(e.line, s.repl); break; }
            default: break;
        }
    }
    void stmt(Stmt& s) override {
        if (s.line > 0) at = s.line;
        switch (s.kind) {
            case NK::ClassDecl: {
                auto& c = static_cast<ClassDecl&>(s);
                if (c.isAugment) brk(s.line, "augment");
                if (c.nameExpr) brk(s.line, "a type named at run time");
                break;
            }
            case NK::SubDecl:
                if (static_cast<SubDecl&>(s).nameExpr) brk(s.line, "a routine named at run time");
                break;
            case NK::UseStmt: {
                auto& u = static_cast<UseStmt&>(s);
                if (u.isRequire && u.fileExpr) brk(s.line, "require of a computed file");
                if (!u.isNo && !u.isImport && !u.module.empty() && u.fromLang.empty() && !isPragmaName(u.module) &&
                    u.module.compare(0, 6, "MONKEY") != 0)
                    r.modules.push_back(u.module);
                break;
            }
            default: break;
        }
    }
};

// S1: which names a sealed unit declares only at its top level, and the nodes
// that name them
struct TopNames : AstVisitor {
    std::unordered_set<const Stmt*> top;
    std::set<std::string> topDecl, elsewhere;
    std::vector<Call*> calls;
    std::vector<NameTerm*> terms;
    void params(const std::vector<Param>& ps) {
        for (auto& p : ps) {
            if (!p.name.empty() && p.name[0] == '&') elsewhere.insert(p.name);
            if (!p.captureName.empty()) elsewhere.insert(p.captureName);
            if (!p.type.empty() && p.type.compare(0, 2, "::") == 0) elsewhere.insert(p.type.substr(2));
        }
    }
    void decl(const std::string& n, bool atTop) { (atTop ? topDecl : elsewhere).insert(n); }
    void stmt(Stmt& s) override {
        const bool atTop = top.count(&s) != 0;
        if (s.kind == NK::SubDecl) {
            auto& d = static_cast<SubDecl&>(s);
            params(d.params);
            for (auto& alt : d.altParams) params(alt);
            if (d.isMethod || d.isSubmethod || d.name.empty()) return;
            decl("&" + d.name, atTop && !d.nameExpr);
        }
        else if (s.kind == NK::ClassDecl) {
            auto& c = static_cast<ClassDecl&>(s);
            params(c.roleParams);
            if (!c.name.empty())
                decl(c.name, atTop && !c.isAugment && !c.nameExpr && !c.isAnonDecl && !c.isPackage &&
                                 c.name.find("::") == std::string::npos);
        }
        else if (s.kind == NK::SubsetDecl) elsewhere.insert(static_cast<SubsetDecl&>(s).name);
        else if (s.kind == NK::EnumDecl) elsewhere.insert(static_cast<EnumDecl&>(s).name);
    }
    void expr(Expr& e) override {
        if (e.kind == NK::Call) {
            auto& c = static_cast<Call&>(e);
            if (!c.callee && !c.dotAmp && !c.name.empty() && c.name.find("::") == std::string::npos) calls.push_back(&c);
        }
        else if (e.kind == NK::NameTerm) {
            auto& t = static_cast<NameTerm&>(e);
            if (!t.pkgSelf && t.ofType.empty() && !t.defConstraint && t.name.find("::") == std::string::npos)
                terms.push_back(&t);
        }
        else if (e.kind == NK::VarExpr) {
            auto& v = static_cast<VarExpr&>(e);
            if (v.declare && !v.name.empty() && (v.name[0] == '&' || std::isupper((unsigned char)v.name[0])))
                elsewhere.insert(v.name);
        }
        else if (e.kind == NK::BlockExpr) params(static_cast<BlockExpr&>(e).params);
    }
};

// what unseals a program for S1: every break, and a scope handed out or read by name
bool unsealedFor(const SealReport& r) {
    if (!r.breaks.empty()) return true;
    for (auto& x : r.reaches)
        if (x.what.find("stash") != std::string::npos || x.what.find("scope's names") != std::string::npos) return true;
    return false;
}

} // namespace

int markSealedNames(Program& prog, bool mark) {
    SealReport r = sealReport(prog);
    if (unsealedFor(r)) return -1;
    TopNames t;
    for (auto& s : prog.stmts) if (s) t.top.insert(s.get());
    walkAst(prog, t);
    for (auto& n : prog.declaredTermNames) t.elsewhere.insert(n);
    auto ok = [&](const std::string& n) { return t.topDecl.count(n) && !t.elsewhere.count(n); };
    int marked = 0;
    for (Call* c : t.calls)
        if (ok("&" + c->name)) { if (mark) c->sealedName = true; marked++; }
    for (NameTerm* nt : t.terms)
        if (ok(nt->name)) { if (mark) nt->sealedName = true; marked++; }
    return marked;
}

SealReport sealReport(Program& prog) {
    SealReport r;
    Decls d;
    d.r = &r;
    walkAst(prog, d);
    Count c(r, d);
    walkAst(prog, c);
    return r;
}

void printSealReport(const SealReport& r, std::ostream& out) {
    out << "sealed: " << (r.sealed() ? "yes" : "no") << "\n";
    for (auto& b : r.breaks) out << "break: " << b.line << " " << b.what << "\n";
    for (auto& b : r.reaches) out << "reach: " << b.line << " " << b.what << "\n";
    for (auto& m : r.modules) out << "uses: " << m << "\n";
    out << "declares: " << r.classes << " classes, " << r.classAttrs << " attributes, " << r.classMethods
        << " methods, " << r.subs << " subs (" << r.multis << " multi)\n";
    out << "names: " << r.lexicals << " lexical, " << r.dynamics << " dynamic, " << r.attrs << " attribute, "
        << r.pkgNames << " package, " << r.specials << " special\n";
    out << "calls: " << r.userCalls << " to user subs (" << r.multiCalls << " to multis), " << r.builtinCalls
        << " to built-ins, " << r.codeCalls << " to a code value\n";
    out << "methods: " << r.methods << " calls, " << r.userNamed << " to a name a user type declares, " << r.onSelf
        << " on self, " << r.accessors << " accessors, " << r.privates << " private, " << r.metas << " meta\n";
    out << "types: " << r.userTypes << " user, " << r.builtinTypes << " built-in\n";
    int fus = 0;
    for (auto& c : r.chains) fus += c.fusable;
    out << "chains: " << r.chains.size() << " (" << fus << " fusable)\n";
    for (auto& c : r.chains) out << "chain: " << c.line << " " << c.links << (c.fusable ? "" : " (not fusable)") << "\n";
}

} // namespace rakupp
