// RoleBodyPerClass.cpp — what a role's body does for each class that composes it
//
// Rakudo runs a role's body once per composition, with `::?CLASS` the class:
//
//     role Named { my $name = ::?CLASS.^name; method label { $name } }
//
// Here a body runs once, at the declaration, and the statements that name
// `::?CLASS`, directly or through a name such a statement declares, run again
// for every class. An expression alone (`::?CLASS.HOW does M`) needs no more
// than that (roleClassStatements). A DECLARATION does: each class has its own
// `$name`, so it gets a copy of the role whose methods close over a scope of
// that class (roleForClass), and the statements run there once the class is
// composed (runRolesForClass). The machinery is that of a parametric role's
// generic statements (genericRoleBody), with `::?CLASS` as the parameter.
#include "InterpreterParts.h"
#include <algorithm>
#include <cstring>
#include <functional>

namespace rakupp {

// The statements of `cd`'s body that wait for a class, when one of them
// declares something; else null.
const Interpreter::GenericRoleBody* Interpreter::classRoleBody(const ClassDecl* cd) {
    if (!cd || !cd->isRole) return nullptr;
    auto hit = classRoleBodies_.find(cd);
    if (hit == classRoleBodies_.end()) {
        GenericRoleBody g;
        g.names.insert("::?CLASS");
        scanRoleBody(cd, g, /*byClass=*/true);
        bool declares = !g.groups.empty() || !g.lexicals.empty();
        for (size_t i = 0; i < g.generic.size() && !declares; i++)
            declares = g.generic[i] && cd->body[i]->kind == NK::SubDecl;
        if (declares) {   // then so is every variable of the body: `my $count = 0` counts for one class
            for (auto& st : cd->body) {
                if (!st || st->kind != NK::ExprStmt) continue;
                NameScan ns; ns.stmt(st.get());
                for (auto& d : ns.decls) if (std::strchr("$@%", d[0])) g.names.insert(d);
            }
            scanRoleBody(cd, g, /*byClass=*/true);
        }
        g.any = declares;
        hit = classRoleBodies_.emplace(cd, std::move(g)).first;
    }
    return hit->second.any ? &hit->second : nullptr;
}

// `role` as one class composes it: itself, unless its body, or that of a role
// it does, declares something per class. `done` keeps the copies of one class
// declaration, so a role reached twice (`does A does B`, both doing R) stays
// one role.
std::shared_ptr<ClassInfo> Interpreter::roleForClass(const std::shared_ptr<ClassInfo>& role, RolesForClass& done) {
    if (!role || !role->isRole) return role;
    auto hit = done.roles.find(role.get());
    if (hit != done.roles.end()) return hit->second;
    done.roles[role.get()] = role;
    auto parent = roleForClass(role->parent, done);
    bool changed = parent != role->parent;
    auto extra = role->extraParents, composed = role->composedRoles;
    for (auto* list : {&extra, &composed})
        for (auto& r : *list) {
            auto c = roleForClass(r, done);
            if (c != r) { r = std::move(c); changed = true; }
        }
    const GenericRoleBody* g = classRoleBody(role->decl);
    if (!g && !changed) return role;
    auto copy = std::make_shared<ClassInfo>(*role);
    copy->parent = std::move(parent);
    copy->extraParents = std::move(extra);
    copy->composedRoles = std::move(composed);
    if (g) {
        // the scope the role's own methods close over: its body's, or the one
        // its parameters are bound in
        std::shared_ptr<Env> over = role->declEnv ? role->declEnv : global_;
        for (auto& kv : role->methods) {
            const Callable* c = kv.second.t == VT::Code ? kv.second.code() : nullptr;
            if (c && c->ci().isMultiDispatcher)
                c = c->cold().candidates.empty() ? nullptr : c->cold().candidates.front().code();
            if (c && c->closure && std::any_of(role->decl->methods.begin(), role->decl->methods.end(),
                                               [&](const auto& m) { return &m->body == c->ci().body; })) { over = c->closure; break; }
        }
        auto env = makeSlabShared<Env>();
        env->parent = over;
        env->packageFrame = true;
        env->x().pkgType = copy;
        env->x().pkgPrefix = role->name + "::";
        for (auto& nm : g->lexicals)   // (they exist before their statement has run)
            env->define(nm, nm[0] == '@' ? Value::array() : nm[0] == '%' ? Value::makeHash() : Value::any());
        copy->perClassEnv = copy->declEnv = env;
        done.scopes[over.get()] = env;
        if (role->declEnv) done.scopes[role->declEnv.get()] = env;
    }
    recloseOver(copy.get(), done.scopes);
    return done.roles[role.get()] = copy;
}

// Every method and rule of `c` that closes over a scope of `scopes` closes over
// its replacement instead.
void Interpreter::recloseOver(ClassInfo* c, const std::map<Env*, std::shared_ptr<Env>>& scopes) {
    auto reclose = [&](Value& m) {
        if (m.t != VT::Code || !m.code() || !m.code()->ci().body || m.code()->ci().builtin) return;
        auto s = scopes.find(m.code()->closure.get());
        if (s == scopes.end()) return;
        auto copy = makePayload<Callable>(*m.code());
        copy->closure = s->second;
        m.setCode(std::move(copy));
    };
    for (auto& kv : c->methods) {
        Value& m = kv.second;
        if (m.t != VT::Code || !m.code()) continue;
        if (m.code()->ci().isMultiDispatcher) {
            auto disp = makePayload<Callable>(*m.code());
            for (auto& cand : disp->coldM().candidates) reclose(cand);
            m.setCode(std::move(disp));
        }
        else reclose(m);
    }
    std::vector<std::pair<std::string, std::shared_ptr<Env>>> homes;
    for (auto& kv : c->ruleHome) {
        auto s = scopes.find(kv.second.get());
        if (s != scopes.end()) homes.emplace_back(kv.first, s->second);
    }
    for (auto& h : homes) c->ruleHome[h.first] = std::move(h.second);
}

// The run itself, for every role of `cls` that waits for one: an inner role's
// body before that of the role doing it.
void Interpreter::runRolesForClass(ClassInfo* cls, const std::string& clsName) {
    std::set<ClassInfo*> seen;
    std::function<void(ClassInfo*)> run = [&](ClassInfo* r) {
        if (!r || !r->isRole || !seen.insert(r).second) return;
        run(r->parent.get());
        for (auto& p : r->extraParents) run(p.get());
        for (auto& c : r->composedRoles) run(c.get());
        if (!r->perClassEnv) return;
        roleClassSelf_.push_back(Value::typeObj(clsName));
        r->perClassEnv->selfSlot = &roleClassSelf_.back();   // (what `::?CLASS` reads, in the body's subs too)
        runRoleStatements(r->perClassEnv, r, *classRoleBody(r->decl));
        for (auto& a : r->attrs) applyContainerElemType(a);
    };
    run(cls->parent.get());
    for (auto& p : cls->extraParents) run(p.get());
    for (auto& r : cls->composedRoles) run(r.get());
}

// Which role-body statements act on the consuming class: a plain expression
// statement (a declaration stays where the role's methods can see it) that
// names `::?CLASS`. Rakudo runs the whole body per composition; Air::Component
// and Cromponent mix their meta role in with `::?CLASS.HOW does …`, which run
// once on the ROLE left every class that composes them without its `.^`
// methods (`.^add-cromponent-routes`).
const std::vector<char>& Interpreter::roleClassStatements(const ClassDecl* cd) {
    auto hit = roleClassStmts_.find(cd);
    if (hit != roleClassStmts_.end()) return hit->second;
    std::vector<char> mask(cd->body.size(), 0);
    if (cd->isRole)
        for (size_t i = 0; i < cd->body.size(); i++) {
            const Stmt* st = cd->body[i].get();
            if (!st || st->kind != NK::ExprStmt) continue;
            const Expr* e = static_cast<const ExprStmt*>(st)->e.get();
            const Expr* tgt = e && e->kind == NK::Assign ? static_cast<const Assign*>(e)->target.get() : e;
            if (!tgt || (tgt->kind == NK::VarExpr && static_cast<const VarExpr*>(tgt)->declare)) continue;
            NameScan ns; ns.stmt(st);
            for (auto& r : ns.refs)
                if (r.rfind("::?CLASS", 0) == 0) { mask[i] = 1; break; }
        }
    return roleClassStmts_[cd] = std::move(mask);
}

// …and their run for one class: for every role it composes (and the roles
// those compose), in a scope of its own under the role body's, with `self`
// the class — which is what the `::?CLASS` marker reads in a role. A role
// constructed as itself (`Tabs.new`: here a role is its own pun) is the class,
// and its own statements are among them.
void Interpreter::runRoleClassStatements(ClassInfo* cls, const std::string& clsName) {
    std::vector<ClassInfo*> roles;
    std::set<const ClassDecl*> seen;
    std::function<void(ClassInfo*)> walk = [&](ClassInfo* r) {
        if (!r || !r->isRole) return;
        if (r->decl && !seen.insert(r->decl).second) return;
        roles.push_back(r);
        walk(r->parent.get());
        for (auto& p : r->extraParents) walk(p.get());
        for (auto& c : r->composedRoles) walk(c.get());
    };
    struct Composing { const ClassInfo*& at; const ClassInfo* was; ~Composing() { at = was; } } composing{composing_, composing_};
    if (!cls->isRole) composing_ = cls;
    if (cls->isRole) walk(cls);
    else runRolesForClass(cls, clsName);
    for (auto& r : cls->composedRoles) walk(r.get());
    if (cls->parent) walk(cls->parent.get());
    for (auto& p : cls->extraParents) walk(p.get());
    for (ClassInfo* r : roles) {
        if (!r->decl) continue;
        const std::vector<char>& mask = roleClassStatements(r->decl);
        if (std::find(mask.begin(), mask.end(), 1) == mask.end()) continue;
        const GenericRoleBody* g = genericRoleBody(r->decl);   // those run per parameterization
        const GenericRoleBody* own = r->perClassEnv ? classRoleBody(r->decl) : nullptr;   // …and those ran above
        auto env = makeSlabShared<Env>();
        env->parent = r->declEnv ? r->declEnv : global_;
        roleClassSelf_.push_back(Value::typeObj(clsName));
        env->selfSlot = &roleClassSelf_.back();
        auto saved = tctx().cur;
        tctx().cur = env;
        struct Restore { ExecContext& t; std::shared_ptr<Env> s; std::shared_ptr<Env> e;
            ~Restore() { t.cur = s; e->selfSlot = nullptr; } } restore{tctx(), saved, env};
        for (size_t i = 0; i < mask.size() && i < r->decl->body.size(); i++)
            if (mask[i] && !(g && g->generic[i]) && !(own && own->generic[i]))
                exec(r->decl->body[i].get());
    }
}

} // namespace rakupp
