// CoreLanes.cpp — built-in methods a call reaches without the method chain
//
// `$t.contains('x')`, `@a.shift`, `%h.keys`: the methods programs call most on
// a plain Str, Array or Hash. The general arms answer them, after
// methodCallInner and its five parts have walked past every other kind of
// invocant and every other name: about 3,000 instructions to reach an arm of
// 70. Here each answer is the arm's own, for the plain case only, and it is
// reached two ways:
//
// - from the call site (leanMethodCall): which lane a call may take is decided
//   once, from its name and the argument as written, and the argument is
//   evaluated without the argument list;
// - from methodCallEntry, by name, for every other caller of methodCall.
//
// A lane refuses whatever its arm would not answer the same way in one step:
// a tagged value (an enum, an allomorph, a native), an Array that is lazy,
// packed, typed, shaped or holding containers, an object hash, and any
// program that has added a method to a built-in type (Pristine.h). A refusal
// costs the tests made so far and the call goes on as it always did.
//
// RAKUPP_CORELANE_CHECK=FILE runs the general path too for every lane answer
// that changes nothing, and appends a line to FILE when the two differ.
#include "BuiltinsParts.h"
#include "CoreLanes.h"
#include "InterpreterParts.h"
#include "Pristine.h"

namespace rakupp {

// An argument whose evaluation runs nothing of the program's and can be made
// again: a string literal, or a `$name` / `$!name` as it stands
static bool laneArgShape(const Expr* a) {
    switch (a->kind) {
        case NK::StrLit: return true;
        case NK::InterpStr:
            for (auto& p : static_cast<const InterpStr*>(a)->parts)
                if (p->kind != NK::StrLit) return false;
            return true;
        case NK::VarExpr: {
            auto* v = static_cast<const VarExpr*>(a);
            const std::string& n = v->name;
            if (v->declare || v->nativeStrRead || n.size() < 2 || n[0] != '$') return false;
            const unsigned char c = (unsigned char)n[n[1] == '!' ? 2 : 1];   // (n[2] of "$!" is its terminator)
            return c == '_' || std::isalpha(c) || c >= 0x80;
        }
        default: return false;
    }
}

// The lane a lean call's site may take, from what is written there, noted on
// the node before the call is known to be lean (fatalCheckedMethodCall
// decides both at once): 1, its leanCall. 7 for the four that make an Array of
// an undefined invocant (`%h<k>.push: 1`): leanMethodCall hands such an
// invocant, and no other, to the arms evalMethodCallExpr has for them.
signed char Interpreter::leanWithLane(const MethodCall* mc) {
    const std::string& m = mc->method;
    if (opEq(m, "push") || opEq(m, "append") || opEq(m, "unshift") || opEq(m, "prepend")) return 7;
    const unsigned id = coreLaneOf(m, mc->args.size());
    if (id && (mc->args.empty() || laneArgShape(mc->args[0].get()))) mc->coreLane = (signed char)id;
    return 1;
}

// The answer of lane `id` for this invocant and argument, as the general arm
// gives it; false where that arm does more than is done here
Value Interpreter::coreLane(unsigned id, const Value& inv, const Value* a0, bool& taken) {
    if (!rtQueryPlain(inv) || !pristineBut(Touch::PlainValue | Touch::Reports)) return Value();
    taken = true;   // (each refusal below takes it back: refused())
    auto refused = [&taken] { taken = false; return Value(); };
    switch (id) {
        // methodCallPart3's string arms, both sides read where they are
        case CL_Contains: case CL_StartsWith: case CL_EndsWith: case CL_Index: case CL_Split: {
            if (inv.t != VT::Str || a0->t != VT::Str || !rtQueryPlain(*a0)) return refused();
            const std::string_view s = inv.s.str(), n = a0->s.str();
            if (id == CL_Contains) return Value::boolean(graphemeFind(s, n, 0) != std::string::npos);
            // (the prefix or suffix is whole characters: "a\r\nb" does not start with "a\r")
            if (id == CL_StartsWith)
                return Value::boolean(s.size() >= n.size() && s.compare(0, n.size(), n) == 0 && atGraphemeBoundary(s, n.size()));
            if (id == CL_EndsWith)
                return Value::boolean(s.size() >= n.size() && s.compare(s.size() - n.size(), n.size(), n) == 0 &&
                                      atGraphemeBoundary(s, s.size() - n.size()));
            if (id == CL_Index) {   // (a byte is a character in both: the position is the byte's)
                if (!cowByteIsGraphemeIndex(inv.s) || !cowByteIsGraphemeIndex(a0->s)) return refused();
                const size_t at = s.find(n);
                return at == std::string::npos ? Value::nil() : Value::integer((long long)at);
            }
            // `.split(',')`: the pieces between the needle's occurrences, a Seq
            // (an empty needle splits into characters: the arm's)
            if (n.empty()) return refused();
            Value out = Value::array(); out.isList = true; out.s = "Seq";
            size_t at = 0;
            for (size_t f; (f = graphemeFind(s, n, at)) != std::string::npos; at = f + n.size())
                out.arr()->push_back(Value::str(std::string(s.substr(at, f - at))));
            out.arr()->push_back(Value::str(std::string(s.substr(at))));
            return out;
        }
        // methodCallPart2's `.Num`: a Failure where the text is no number
        case CL_Num: {
            if (inv.t == VT::Num) return Value::number(inv.n);
            if (inv.t == VT::Int && !inv.big()) return Value::number((double)inv.i);
            if (inv.t != VT::Str) return refused();
            Value nv = numifyStrFailure(inv.s.str());
            if (nv.t == VT::Hash && nv.hashKind == "Failure") return nv;
            return Value::number(inv.toNum());
        }
        // (a machine Int's are its digits and a sign: one grapheme each)
        case CL_Chars:
            if (inv.t == VT::Str) return Value::integer(cowGraphemeCount(inv.s));
            if (inv.t == VT::Int && !inv.big()) return Value::integer((long long)std::to_string(inv.i).size());
            return refused();
        // An Array's or a List's count, and a Seq's whose values are all
        // there; a packed native array's from its words (arr() would unpack it)
        case CL_Elems: case CL_End: {
            long long n;
            if (inv.t != VT::Array) return refused();
            if (inv.pk_ == PK::Packed && inv.packedLive()) n = (long long)inv.packed()->w.size();
            else {
                if (!(rtElemsPlain(inv) || (id == CL_Elems && inv.isList && inv.noWords() && inv.arr() && inv.s == "Seq" &&
                                            !inv.ext() && !(inv.shape() && !inv.shape()->empty()))))
                    return refused();
                const ValueList* a = inv.arr();
                raceLen(a, RaceAcc::Read);
                n = (long long)a->size();
            }
            return Value::integer(id == CL_Elems ? n : n - 1);
        }
        // methodCallTail's `.pop` and `.shift` of an Array that has an element
        // to give (an empty one answers a Failure, a hole the default)
        case CL_Shift: case CL_Pop: {
            if (!rtPushPlainTarget(inv) || inv.elemDefault()) return refused();
            ValueList* const ap = inv.arr();   // (once: an array that was packed is asked each time)
            ValueList& a = *ap;
            if (a.empty() || (id == CL_Pop ? a.back() : a.front()).isHole()) return refused();
            Interpreter::ParStripe mutStripe(*this, ap); raceLen(ap, RaceAcc::Write);
            Value out = std::move(id == CL_Pop ? a.back() : a.front());
            if (id == CL_Pop) a.pop_back(); else a.erase(a.begin());
            if (out.t == VT::Array) out.itemized = true;
            return out;
        }
        // methodCallTail's `.keys` of a Hash: a Seq of its keys
        case CL_Keys: {
            if (inv.t != VT::Hash || !inv.hash() || inv.ext()) return refused();
            raceKeys(inv.hash(), RaceAcc::Read);
            Value out = Value::array(); out.isList = true; out.s = "Seq";
            out.arr()->reserve(inv.hash()->size());
            for (auto& kv : *inv.hash()) out.arr()->push_back(hashEntryKey(inv, kv.first, kv.second));
            return out;
        }
        default: return refused();
    }
}

// ---------------------------------------------------------------------------
// The check: the general path's answer beside the lane's
// ---------------------------------------------------------------------------
static const char* const g_laneCheckFile = [] { const char* e = std::getenv("RAKUPP_CORELANE_CHECK"); return e && *e ? e : nullptr; }();
static thread_local bool g_laneOff = false;   // the general path is being asked: no lane answers

static std::string laneShown(Interpreter& I, const Value& v) {
    if (v.t == VT::Hash && v.hashKind == "Failure") {
        auto it = v.hash()->find("message");
        return "Failure: " + (it == v.hash()->end() ? std::string() : it->second.toStr());
    }
    return v.typeName() + (v.t == VT::Array ? "/" + v.s.copyText() + (v.isList ? "L" : "A") : "") + " " +
           I.methodCall(v, "raku", ValueList{}).toStr();
}

static void laneCheck(Interpreter& I, const Value& inv, const std::string& m, const ValueList& args, const Value& got) {
    std::string lane, general;
    g_laneOff = true;
    try { general = laneShown(I, I.methodCall(inv, m, ValueList(args))); }
    catch (RakuError& e) { general = "threw: " + e.message; }
    catch (...) { g_laneOff = false; throw; }
    try { lane = laneShown(I, got); } catch (RakuError& e) { lane = "threw: " + e.message; }
    g_laneOff = false;
    if (lane == general) return;
    if (FILE* f = std::fopen(g_laneCheckFile, "a")) {
        std::fprintf(f, ".%s on %s: lane %s, general %s\n", m.c_str(), inv.typeName().c_str(), lane.c_str(), general.c_str());
        std::fclose(f);
    }
}

// From methodCallEntry: any caller's call of one of the names
Value Interpreter::coreLaneNamed(unsigned id, const Value& inv, const std::string& m, const ValueList& args, bool& taken) {
    if (g_laneOff) return Value();
    Value out = coreLane(id, inv, args.empty() ? nullptr : &args[0], taken);
    if (RAKUPP_UNLIKELY(g_laneCheckFile != nullptr) && taken && id != CL_Shift && id != CL_Pop) laneCheck(*this, inv, m, args, out);
    return out;
}

// From the call site: the argument evaluated here, as evalArgs evaluates a
// literal or a plain variable. A refusal leaves the call to evaluate it again.
Value Interpreter::coreLaneCall(MethodCall* mc, const Value& inv, bool& taken) {
    const unsigned id = (unsigned)mc->coreLane;
    if (RAKUPP_UNLIKELY(g_laneCheckFile != nullptr)) return Value();   // (checked where every call passes: the entry)
    if (mc->args.empty()) {
        // (a Seq is read once, which evalMethodCallExpr sees to; a
        // `my ($a, $b) = @list.pop` keeps the items' containers: keepEndsContainers)
        if (inv.t == VT::Array && ((inv.isList && inv.seqTok()) || ((id == CL_Shift || id == CL_Pop) && tctx().keepListOf == mc)))
            return Value();
        Value out = coreLane(id, inv, nullptr, taken);
        if (id == CL_Keys) seqMint(out, inv);
        return out;
    }
    if (inv.t != VT::Str) return Value();
    const Value a = eval(mc->args[0].get());
    Value out = coreLane(id, inv, &a, taken);
    if (id == CL_Split) seqMint(out, inv);
    return out;
}

}  // namespace rakupp
