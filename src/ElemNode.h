// ElemNode.h — `NAME[$k] = $v` as a node, for code that has the container and
// the key as values and wants the interpreter's own rule for the element
#pragma once
#include "Interpreter.h"

namespace rakupp {

struct ElemNode {
    Assign a;
    Index* ix;
    std::string base;
    ElemNode(const char* name, bool isHash) : base(std::string(1, name[0] ? name[0] : '$') + "\x01" + name) {   // (containerNameOf drops the mark)
        auto var = [](const std::string& n) { return std::make_unique<VarExpr>(n); };
        auto i = std::make_unique<Index>();
        ix = i.get();
        i->isHash = isHash; i->base = var(base); i->index = var("$\x01k");
        a.op = "="; a.target = std::move(i); a.value = var("$\x01v");
        a.simpleSlot = 0;
    }
};
// A scope holding the container (a handle on it: one storage) and the key
struct ElemScope {
    ExecContext& t;
    std::shared_ptr<Env> was;
    Value& home;
    Value* held;
    ElemScope(ExecContext& tc, const ElemNode& n, Value& base, const Value& key) : t(tc), was(tc.cur), home(base) {
        auto env = std::make_shared<Env>();
        env->parent = tc.cur;
        env->define("$\x01k", key);
        env->define(n.base, base);
        held = env->find(n.base);
        t.cur = std::move(env);
    }
    ~ElemScope() {
        if (held->t != home.t) home = *held;   // (a type object that came to be a container)
        t.cur = was;
    }
};

}  // namespace rakupp
