// Can the native backend register this class as the interpreter would?
// (Codegen::classRegister)
//
// classRegister builds a ClassInfo from an attribute's name, sigil, twigil,
// `is rw`, type, `is required`, pod and default — nothing else. Every other
// attribute trait was dropped on the way into a binary, silently: `has Int $.n
// where * > 0` took -1, `has Int:D $.x` took Int, `has IO::Path() $.f` refused
// the Str it should coerce, `has @.a handles <elems>` answered the object's own
// method, `is default(5)` read (Any), `has @.a[2]` was unshaped and `has %.s
// is Set` an ordinary Hash. A parent that is not one of the program's own
// classes (`class G is Int`) was never found, so `G.new(7)` died. Those
// classes refuse here, and the program bundles with the interpreter.
#include "../Ast.h"
#include <functional>
#include <map>
#include <set>
#include <string>

namespace rakupp {

std::string classRefusal(const ClassDecl* cd, const std::set<std::string>& programClasses) {
    static const std::set<std::string> valueTypes = {
        "Int", "Str", "Num", "Rat", "FatRat", "Complex", "Bool",   // (not Cool, Numeric, Real, Stringy: no value of
        // their own, so a nativeParent answers as the interpreter's does)
        "Array", "List", "Hash", "Map", "Pair", "Range", "Seq", "Slip", "Set", "Bag", "Mix", "SetHash",
        "BagHash", "MixHash", "Buf", "Blob", "Date", "DateTime", "Duration", "Instant", "IO::Path"};
    if (!programClasses.count(cd->parent) && valueTypes.count(cd->parent))
        return "a class whose parent is the core type `" + cd->parent + "`";
    for (const AttrDecl& a : cd->attrs) {
        const std::string what = "the attribute `" + std::string(1, a.sigil) + (a.pub ? "." : "!") + a.name + "`";
        if (a.coerce) return "a coercion type on " + what;
        if (a.whereExpr) return "a `where` constraint on " + what;
        if (a.defConstraint) return "a `:D`/`:U` type on " + what;
        if (!a.containerIs.empty()) return "a container type (`is " + a.containerIs + "`) on " + what;
        if (a.shape) return "a shape on " + what;
        if (!a.handles.empty()) return "`handles` on " + what;
        if (a.defaultTrait) return "`is default` on " + what;
        if (!a.doesRoles.empty()) return "`does` on " + what;
        if (!a.userTraits.empty()) return "a user trait on " + what;
        if (a.objKeyed || a.inlined || a.deprecated || a.readonly || a.built || a.notBuilt)
            return "a trait on " + what;
    }
    // a type declared in the class body is registered nowhere natively: `A::B.new` died
    for (auto& st : cd->body)
        if (st && (st->kind == NK::ClassDecl || st->kind == NK::EnumDecl || st->kind == NK::SubsetDecl))
            return "a type declared inside a class body";
    // (its completion takes the repr from here, or is refused for giving one)
    if (cd->isStubDecl && !cd->repr.empty()) return "a forward declaration with a representation";
    // A native-memory class (`is repr('CStruct')`) keeps its fields in that
    // memory, and the interpreter reads and writes `$!a` there; a compiled
    // method's `$!a` reads the object's own map, which a field written
    // natively never reaches (TWEAK's `$!a = 9` read back 0). Its accessors
    // are the interpreter's, so a class of fields alone compiles.
    if ((cd->repr == "CStruct" || cd->repr == "CPPStruct" || cd->repr == "CUnion") && !cd->methods.empty())
        return "a method of a native-memory (`is repr('" + cd->repr + "')`) class";
    // (a native `is rw` method hands back a copy of the container it returns)
    for (auto& md : cd->methods)
        if (md->retRw) return "an `is rw` method, whose result is a container";
        else if (!md->handles.empty()) return "`handles` on the method `" + md->name + "`";
    return "";
}

} // namespace rakupp

namespace rakupp {

// Is `$.name` in a method a call that something may answer other than the
// attribute's own accessor? `$.name` is `self.name`: a subclass's `method
// name`, its own `has $.name`, a role's method or the class's own method of
// that name answer it, as the interpreter's call asks. Only when the program
// declares `name` once — the one accessor — is it the attribute read. (A name
// that is a method alone is a call: `method g { $.f }`.)
bool accessorMayBeOverridden(const std::map<std::string, ClassDecl*>& classes, const std::string& name) {
    int seen = 0;
    bool attr = false;
    for (auto& [cn, cd] : classes) {
        (void)cn;
        if (!cd) continue;
        for (auto& a : cd->attrs) if (a.pub && a.name == name) { seen++; attr = true; }
        for (auto& m : cd->methods) if (m && m->name == name) seen++;
        if (seen > 1) return true;
    }
    return !attr;
}

// The attribute a method of `cls` names as `var`, as the runtime (rtAttrGet and
// the rest) takes it: the name, or "@name" where another sigil of `cls` has it
// too (attrStoreKey). Codegen's attrArgs passes the class beside it: `$!x` is
// the one `cls` declares, and an object of a subclass that declares its own
// keeps the two apart. The binary knew the name alone, and A's method wrote B's
// `$!x`. `$.x` is what the accessor answers, the most derived one: no class.
std::string attrKeyIn(const std::map<std::string, ClassDecl*>& classes, const std::string& cls, const std::string& var) {
    std::string key = var.substr(2);
    if (auto it = classes.find(cls); it != classes.end() && it->second && var[0] != '$') {
        bool other = false, own = false;
        for (auto& a : it->second->attrs) if (a.name == key) (a.sigil == var[0] ? own : other) = true;
        if (own && other) key = var[0] + key;
    }
    return key;
}

// The declaration of the `$` attribute a method of `cls` names as `$!x` or
// `$.x`, where that class makes it
const AttrDecl* scalarAttr(const std::map<std::string, ClassDecl*>& classes, const std::string& cls, const std::string& var) {
    if (var.size() < 3 || var[0] != '$' || (var[1] != '!' && var[1] != '.')) return nullptr;
    if (auto it = classes.find(cls); it != classes.end() && it->second)
        for (auto& a : it->second->attrs) if (a.sigil == '$' && var.compare(2, std::string::npos, a.name) == 0) return &a;
    return nullptr;
}
// …one that holds a Str whatever is appended to it
bool strAttr(const AttrDecl* a) { return a && (a->type == "str" || (a->type == "Str" && !a->whereExpr && !a->coerce)); }

// The type of `$!x` where a method of `cls` names a native attribute that `cls`
// declares: what an operator leaves there is checked (rtNatAttrOp)
std::string nativeAttrType(const std::map<std::string, ClassDecl*>& classes, const std::string& cls, const std::string& var) {
    static const std::set<std::string> kNative = {"int", "int8", "int16", "int32", "int64", "uint", "uint8", "uint16", "uint32",
                                                  "uint64", "byte", "atomicint", "num", "num32", "num64", "str"};
    const AttrDecl* const d = scalarAttr(classes, cls, var);
    return d && kNative.count(d->type) ? d->type : "";
}

// `$obj.n OP= v` and `$obj.n++` where `n` may be a typed attribute: `op`, C++
// working on the slot `__l`, run by rtAttrAccOp, which checks what it leaves.
// `place` is the target's own `RT.accessorRef(OBJ, NAME)`. Empty where the
// program's classes declare such an attribute and none of them types it; a
// name they do not have may be a module's, and is asked about where it runs.
std::string accessorOp(const std::map<std::string, ClassDecl*>& classes, const Expr* t, const std::string& place, char how, const std::string& op) {
    static const std::string head = "RT.accessorRef(";
    if (t->kind != NK::MethodCall || place.compare(0, head.size(), head) != 0) return "";
    auto* mc = static_cast<const MethodCall*>(t);
    bool declared = false, asks = mc->methodExpr != nullptr;
    for (auto& [cn, cd] : classes)
        if (cd) for (auto& a : cd->attrs)
            if (a.name == mc->method) {
                declared = true;
                asks = asks || (a.sigil == '$' && (a.whereExpr || a.defConstraint || a.coerce || !(a.type.empty() || a.type == "Any" || a.type == "Mu")));
            }
    if (declared && !asks) return "";
    return "rtAttrAccOp(RT, " + place.substr(head.size(), place.size() - head.size() - 1) + ", '" + how + "', [&](Value& __l) { " + op + " })";
}
// …an `op=` of one; `rhs` is what `=` would store, for a short-circuit
std::string accessorAssign(const std::map<std::string, ClassDecl*>& classes, const Expr* t, const std::string& place, const std::string& op, const std::string& rhs, std::string (*cesc)(const std::string&)) {
    const std::string test = op == "//" ? "!rtDefinedQ(RT, __l)" : op == "||" ? "!RT.boolify(__l)" : op == "&&" ? "RT.boolify(__l)" : "";
    if (!test.empty()) return accessorOp(classes, t, place, '=', "if (" + test + ") __l = " + rhs + ";");
    if (op == "~") return accessorOp(classes, t, place, '~', "rtCatAssign(__l, " + rhs + ");");
    if (op == ",") return accessorOp(classes, t, place, 'o', "rtCommaAssign(__l, " + rhs + ");");
    return accessorOp(classes, t, place, 'o', "applyArithInto(" + cesc(op) + ", __l, " + rhs + ");");
}
// …the step of one: the new value, or the old one for a postfix whose value is read
std::string accessorStepOf(const std::map<std::string, ClassDecl*>& classes, const Unary* u, const std::string& place, bool old) {
    const std::string step = "rtStep(__l, " + std::string(u->op == "++" ? "true" : "false") + ", [&]() -> Interpreter& { return RT; });";
    const std::string s = accessorOp(classes, u->operand.get(), place, 'o', (old ? "_o = __l; __l = " : "__l = ") + step);
    return s.empty() || !old ? s : "([&]()->Value{ Value _o; " + s + "; return rtStepOld(std::move(_o)); }())";
}

// Is `name` a field of a native-memory class of this program? `$s.name = v`
// is the interpreter's own store (rtAccessorAssign), but `$s.name += 1` and
// `$s.name++` take a reference to the accessor's slot in the object's map,
// which the field in C memory never sees: the binary answered the old value.
// Such a target goes to the interpreter, which reads and stores the field.
bool nativeMemoryField(const std::map<std::string, ClassDecl*>& classes, const std::string& name) {
    for (auto& [cn, cd] : classes) {
        (void)cn;
        if (!cd || (cd->repr != "CStruct" && cd->repr != "CPPStruct" && cd->repr != "CUnion")) continue;
        for (auto& a : cd->attrs) if (a.name == name || name.empty()) return true;   // (no name: one computed where it runs)
    }
    return false;
}

// Does an ancestor of `cd` declare a method named `m`? `unknown` is set when
// the ancestry leaves the set of classes this program declares — a built-in
// parent, or one that came from a module — because there we cannot prove it
// does not.
bool ancestorDeclares(const ClassDecl* cd, const std::string& m, const std::map<std::string, ClassDecl*>& classes,
                      bool& unknown) {
    std::set<const ClassDecl*> seen;   // (breaks a declaration cycle)
    std::function<bool(const ClassDecl*)> up = [&](const ClassDecl* c) {
        if (!seen.insert(c).second) return false;
        std::vector<std::string> ps;
        if (!c->parent.empty()) ps.push_back(c->parent);
        for (auto& p : c->extraParents) ps.push_back(p);
        for (auto& pn : ps) {
            auto it = classes.find(pn);
            if (it == classes.end() || !it->second) { unknown = true; continue; }
            // a submethod is NOT inherited, so it is never the candidate a child's
            // failed dispatch would fall through to
            for (auto& mp : it->second->methods)
                if (mp->name == m && !mp->isSubmethod) return true;
            if (up(it->second)) return true;
        }
        return false;
    };
    return up(cd);
}

bool multiDefers(const std::vector<SubDecl*>& cands);   // MultiOrder.cpp

// A method that defers (`callsame`, `nextsame`, …) where no class of the
// program above it has the method: what comes next is the core's own (`.gist`,
// `.new`, a grammar's `<ws>`). The interpreter finds that one from the frame of
// the running method, and native code has none, so it died "callsame is not in
// the dynamic scope of a dispatcher". With the method in a program class above,
// the dispatch that chose this one is there to defer along.
std::string coreDeferRefusal(const ClassDecl* cd, const std::map<std::string, ClassDecl*>& classes) {
    for (auto& m : cd->methods) {
        bool unknown = false;
        if (m && multiDefers({m.get()}) && !ancestorDeclares(cd, m->name, classes, unknown))
            return "the method `" + m->name + "`, which defers (`callsame`, `nextsame`, …) to a built-in one";
    }
    return "";
}

} // namespace rakupp
