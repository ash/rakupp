// An assignment answers its CONTAINER, read when it is used: from `my $n = 1`,
// `($n += 2) * ($n += 2)` is 5 * 5. The interpreter reads such an operand again
// through its target once the later operands have run (rereadAssigned in
// InterpreterCore.cpp); these build the same thing for the C++ backend. Free
// functions, kept apart from Codegen.cpp, which is at its size ceiling
// (tools/source-helpers/budget.txt).
#include "../Ast.h"
#include "../AsciiCtype.h"
#include "../CodegenElem.h"
#include <functional>
#include <set>
#include <string>
#include <vector>

namespace rakupp {

Expr* assignRereadTarget(Expr* e);   // InterpreterCore.cpp: the target, or null

// A method that takes values out of a Seq and neither answers the Seq itself
// nor hands it to the program: `$t.words.elems` reads a Seq nobody else can, so
// the call that made it gives it no read-once mark (rtCallMethodTemp). Not
// `cache`, `list`, `Seq`, `eager`, `flat`, `item`: what they answer may be it.
bool codegenOnlyReads(const std::string& m) {
    static const std::set<std::string> names = {
        "elems", "end", "sum", "min", "max", "join", "head", "tail", "first", "sort", "map", "grep",
        "reverse", "unique", "squish", "keys", "values", "kv", "pairs", "antipairs", "skip", "pick", "roll",
        "reduce", "classify", "categorize", "Set", "Bag", "Mix", "Hash", "Array", "Bool", "Str", "gist", "Int", "Numeric"};
    return names.count(m) > 0;
}

// `$x = …` / `$x op= …` / `$x .= m`: an operand that answers a container
bool assignOperand(const Expr* e) {
    if (e->kind == NK::Assign) {
        auto* a = static_cast<const Assign*>(e);
        return a->op != ":=" && a->op != "::=";
    }
    return e->kind == NK::MethodCall && static_cast<const MethodCall*>(e)->mutate;
}

// An infix that takes both operands eagerly, with an assignment on the left.
// The short-circuits, the thunky `xx` and `ff`, the smartmatch and container
// identity keep their own handling.
bool rereadInfix(const std::string& op, const Expr* lhs) {
    static const std::set<std::string> kEager = {
        "+", "-", "*", "/", "%", "**", "div", "mod", "gcd", "lcm", "~", "x",
        "==", "!=", "<", ">", "<=", ">=", "<=>", "cmp", "leg", "eq", "ne", "lt", "gt", "le", "ge",
        "max", "min", "eqv", "===", "before", "after",
        "+&", "+|", "+^", "+<", "+>", "~&", "~|", "~^"};
    return kEager.count(op) && assignOperand(lhs);
}

// `var = <target read again>`, unless the value is a native's (no container)
static std::string rereadInto(const std::string& var, Expr* e, const std::function<std::string(Expr*)>& read) {
    Expr* t = assignRereadTarget(e);
    return t ? " if (!" + var + ".natBits()) " + var + " = (" + read(t) + ");" : "";
}

// `L op R` with an assignment L: L into a local, R into another, L read again
// through its target, then `applied` — the operator over `__rl` and `__rr`.
// The two locals also fix the order, which C++ leaves open between arguments.
std::string rereadOperands(Expr* lhs, const std::string& lc, const std::string& rc,
                           const std::function<std::string(Expr*)>& read, const std::string& applied) {
    return "([&]()->Value{ Value __rl = (" + lc + "); Value __rr = (" + rc + ");" +
           rereadInto("__rl", lhs, read) + " return " + applied + "; }())";
}

// `code` builds a list from `items` in order: a ValueList when `vl`, else a
// Value holding the array. Each item before the last that is an assignment is
// read again where it sits, once every item has run. A slip moves the positions
// after it, so nothing from the first slip on is touched.
std::string rereadItems(const std::vector<ExprPtr>& items, const std::string& code, bool vl,
                        const std::function<std::string(Expr*)>& read) {
    std::string fix;
    for (size_t i = 0; i + 1 < items.size(); i++) {
        Expr* e = items[i].get();
        if (e->kind == NK::Unary && static_cast<Unary*>(e)->op == "|") break;
        if (!assignOperand(e) || !assignRereadTarget(e)) continue;
        const std::string k = std::to_string(i);
        fix += vl ? rereadInto("__l[" + k + "]", e, read)
                  : " if (__l.arr() && __l.arr()->size() > " + k + ")" + rereadInto("(*__l.arr())[" + k + "]", e, read);
    }
    if (fix.empty()) return code;
    return std::string("([&]()->") + (vl ? "ValueList" : "Value") + "{ auto __l = " + code + ";" + fix + " return __l; }())";
}

// An array composer `[a, b]` composes each item as it is evaluated. When an
// item before the last is an assignment, every item's code is held in a local
// in `pre` (which runs before the composing) and the held assignments are read
// again once the last has run; the composer then takes the locals.
std::string rereadHold(const std::vector<ExprPtr>& items, size_t i, const std::string& code, std::string& pre,
                       const std::function<std::string(Expr*)>& read) {
    bool needed = false;
    for (size_t k = 0; k + 1 < items.size(); k++)
        if (assignOperand(items[k].get()) && assignRereadTarget(items[k].get())) needed = true;
    if (!needed) return code;
    const std::string h = "__h" + std::to_string(i);
    pre += " Value " + h + " = (" + code + ");";
    if (i + 1 == items.size())
        for (size_t k = 0; k + 1 < items.size(); k++)
            if (assignOperand(items[k].get())) pre += rereadInto("__h" + std::to_string(k), items[k].get(), read);
    return h;
}

// What running an argument's code can do: 0 nothing (a literal), 1 copy a
// variable, 2 anything (it calls). A variable alone is 0: it is passed by
// reference, and read once every argument has run.
static int argumentRuns(const std::string& c) {
    static const std::set<std::string> kLiteral = {"integer", "number", "str", "boolean", "any", "nil", "whatever"};
    int runs = 0, names = 0;
    bool braced = false;
    for (size_t i = 0; i < c.size();) {
        const char ch = c[i];
        if (ch == '"' || ch == '\'') {
            for (i++; i < c.size() && c[i] != ch; i++) if (c[i] == '\\') i++;
            i++;
        } else if (ascii::isalpha((unsigned char)ch) || ch == '_') {
            size_t j = i;
            while (j < c.size() && (ascii::isalnum((unsigned char)c[j]) || c[j] == '_')) j++;
            const std::string w = c.substr(i, j - i);
            if (j < c.size() && c[j] == '(') {
                if (!kLiteral.count(w) || i < 7 || c.compare(i - 7, 7, "Value::")) return 2;
            } else if (w != "Value" && w != "ValueList" && w != "true" && w != "false") names++;
            i = j;
        } else if (ascii::isdigit((unsigned char)ch)) {
            while (i < c.size() && (ascii::isalnum((unsigned char)c[i]) || c[i] == '.')) i++;
        } else {
            if (ch == '[' || ch == ';' || ch == '=' || ch == '+' || (ch == '(' && (!i || !ascii::isalnum((unsigned char)c[i - 1])))) return 2;
            if (ch == '{') braced = true;
            i++;
        }
    }
    if (names && braced) runs = 1;
    return runs;
}

// C++ leaves the order of a call's arguments open. Clang runs them as written,
// and so does GCC on arm64; GCC on x86-64 runs them from the last to the first,
// and `@q.shift - @q.shift` compiled there took its operands the wrong way
// round. A braced list has an order, so where the order can show, the arguments
// go into one (RtInOrder, Interpreter.h) and from there to the call.
std::string inOrder(const std::string& call, const std::vector<std::string>& args) {
    int acting = 0, seen = 0;
    for (auto& a : args) { const int r = argumentRuns(a); acting += r == 2; seen += r > 0; }
    const bool ordered = acting && seen > 1;
    std::string out, params, list;
    for (char ch : call) {
        const size_t k = (size_t)ch;
        if (k < 1 || k > args.size()) { out += ch; continue; }
        const std::string p = "__o" + std::to_string(k);
        out += ordered ? "RT_FWD(" + p + ")" : args[k - 1];
    }
    if (!ordered) return out;
    for (size_t k = 1; k <= args.size(); k++) {
        params += (k > 1 ? ", auto&& __o" : "auto&& __o") + std::to_string(k);
        list += (k > 1 ? ", " : "") + args[k - 1];
    }
    return "RtInOrder{" + list + "}([&](" + params + ") -> decltype(auto) { return " + out + "; })";
}

std::string inOrder(const std::string& fn, size_t n, const std::function<std::string(size_t)>& arg, const std::string& boxed) {
    if (n > 8) return fn + "(" + boxed + ")";   // (byte 9 is a tab, no place for an argument)
    std::string call = fn + "(";
    std::vector<std::string> args;
    for (size_t i = 0; i < n; i++) { args.push_back(arg(i)); call += (i ? ", " : "") + std::string(1, (char)(i + 1)); }
    return inOrder(call + ")", args);
}

}  // namespace rakupp
