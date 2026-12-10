// EvalUses.cpp — the modules a program names only inside a literal EVAL
//
// `EVAL 'use M; …'` loads M when the string runs. A compiled binary carries the
// modules the program `use`s, and looked for this one on a disk that need not
// have it, so the graph (collectModuleGraph) takes these names as well.
#include "Ast.h"
#include "AstSerial.h"
#include "Lexer.h"
#include "Parser.h"
#include <string>
#include <vector>

namespace rakupp {
bool isPragmaName(const std::string& name);   // Interpreter.cpp

namespace {
// Every literal `EVAL '…'` and `'…'.EVAL` (a double-quoted literal is an
// InterpStr of one part), and every module a `use`, `need` or `require` names
struct Names : AstVisitor {
    std::vector<std::string> texts, modules;
    static const std::string* literal(const Expr* e) {
        if (e && e->kind == NK::InterpStr && static_cast<const InterpStr*>(e)->parts.size() == 1)
            e = static_cast<const InterpStr*>(e)->parts[0].get();
        return e && e->kind == NK::StrLit ? &static_cast<const StrLit*>(e)->v : nullptr;
    }
    void expr(Expr& e) override {
        const std::string* t = nullptr;
        if (e.kind == NK::Call && static_cast<Call&>(e).name == "EVAL" && !static_cast<Call&>(e).args.empty())
            t = literal(static_cast<Call&>(e).args[0].get());
        else if (e.kind == NK::MethodCall && static_cast<MethodCall&>(e).method == "EVAL")
            t = literal(static_cast<MethodCall&>(e).inv.get());
        if (t) texts.push_back(*t);
    }
    void stmt(Stmt& s) override {
        if (s.kind != NK::UseStmt) return;
        auto& u = static_cast<UseStmt&>(s);
        if (!u.isNo && !u.module.empty() && u.fromLang.empty()) modules.push_back(u.module);
    }
};
} // namespace

// Only a module found now is added to `out`: such an EVAL is also how code asks
// whether a module is there at all, so a missing one is neither reported by the
// build nor fetched for it.
void collectEvalUseNames(const Program& prog, const std::vector<std::string>& searchPath,
                         std::vector<std::string>& out) {
    Names evals;
    walkAst(const_cast<Program&>(prog), evals);   // (reads only)
    for (auto& text : evals.texts) {
        Names in;
        try {
            Lexer lx(text);
            Parser parser(lx.tokenize());
            parser.libPaths_ = searchPath;
            parser.src_ = &text;
            Program p = parser.parseProgram();
            walkAst(p, in);
        } catch (ParseError&) {   // (the EVAL reports it)
        }
        std::string path, src;
        for (auto& m : in.modules)
            if (!isPragmaName(m) && rakuppFindModuleSource(m, searchPath, path, src, prog.langRev >= 2)) out.push_back(m);
    }
}

} // namespace rakupp
