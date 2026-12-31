// SupplySteps.cpp — Supply combinators as steps over one value at a time
// (SupplySteps.h says why). A step is a Hash: `op`, the first positional
// argument as `arg`, every argument as `args`, the adverbs by name, and its
// own `state`, made fresh for each tap.
//
// Two kinds of step:
//   - the running ones (min, max, minmax, repeated, comb, rotor, snip, do,
//     encode, decode) emit as the values come, as Rakudo's do;
//   - the whole ones (sort, reverse, rotate, collate, grab, tail, split, and a
//     head or skip counted from the end) need the last value before they can
//     say anything, so they keep the values and, when the source is done,
//     hand them to the list-made Supply's own method.

#include "SupplySteps.h"
#include "Interpreter.h"
#include "BuiltinsShared.h"

#include <cmath>

namespace rakupp {

long long supplyByArity(const Value& c) {
    if (c.t != VT::Code || !c.code()) return 1;
    const Callable* k = c.code();
    if (k->ci().isWhateverCode) return k->ci().whateverArity > 1 ? k->ci().whateverArity : 1;
    long long n = 0;
    if (k->ci().params) { for (auto& pp : *k->ci().params) if (!pp.slurpy && !pp.named && !pp.optional) n++; }
    // a block with placeholders may carry an empty parameter list: `{ $^b <=> $^a }`
    if (n == 0) n = (long long)k->placeholderPos();
    return n ? n : 1;
}

namespace {

bool isWholeOp(std::string_view m) {
    return m == "sort" || m == "reverse" || m == "collate" || m == "grab" ||
           m == "tail" || m == "split";
}
bool isRunningOp(std::string_view m) {
    return m == "min" || m == "max" || m == "minmax" || m == "repeated" || m == "comb" ||
           m == "rotor" || m == "snip" || m == "do" || m == "encode" || m == "decode" || m == "rotate";
}
const Value* firstPositional(const ValueList& args) {
    for (auto& a : args) if (!(a.t == VT::Pair && a.namedArg)) return &a;
    return nullptr;
}
Value& stateOf(Value& step) {
    Value& st = (*step.hash())["state"];
    if (!(st.t == VT::Hash && st.hash())) st = Value::makeHash();
    return st;
}
bool has(const Value& h, const char* k) { return h.hash()->count(k) != 0; }
Value get(const Value& h, const char* k) {
    auto it = h.hash()->find(k);
    return it == h.hash()->end() ? Value::nil() : it->second;
}
const ValueList& argsOf(Value& step) {
    static const ValueList none;
    auto it = step.hash()->find("args");
    return it != step.hash()->end() && it->second.arr() ? *it->second.arr() : none;
}
Value listOf(ValueList v) { Value a = Value::array(); a.isList = true; *a.arr() = std::move(v); return a; }
Value arrayOf(ValueList v) { Value a = Value::array(); *a.arr() = std::move(v); return a; }
Value listSupply(ValueList v) {
    Value s = Value::makeHash(); s.hashKind = "Supply";
    Value a = Value::array(); *a.arr() = std::move(v);
    (*s.hash())["values"] = a;
    return s;
}
std::string strMeth(Interpreter& I, const std::string& t, const char* m, ValueList a = {}) {
    return I.methodCall(Value::str(t), m, std::move(a)).toStr();
}
long long charsOf(Interpreter& I, const std::string& t) {
    return I.methodCall(Value::str(t), "chars", ValueList{}).toInt();
}
std::string substrFrom(Interpreter& I, const std::string& t, long long from) {
    if (from <= 0) return t;
    return strMeth(I, t, "substr", ValueList{Value::integer(from)});
}

// ---- min, max, minmax: each new extreme, or each wider range
void extremeStep(Interpreter& I, Value& step, const std::string& op, const Value& v, ValueList& next) {
    Value& st = stateOf(step);
    Value by = get(step, "arg");
    const bool cmpFn = by.t == VT::Code && supplyByArity(by) >= 2;
    // an undefined value is passed over, as by the list methods (but `minmax`
    // compares a Failure, which throws, where `min` and `max` ask if it is defined)
    if (!defined(v) && !(op == "minmax" && v.t == VT::Hash && v.hashKind == "Failure")) return;
    Value key = v;
    if (by.t == VT::Code && !cmpFn) key = I.callCallable(by, ValueList{v});
    auto before = [&](const Value& a, const Value& b) {   // a sorts before b
        if (cmpFn) return I.callCallable(by, ValueList{a, b}).toInt() < 0;
        return valueCmp(a, b) < 0;
    };
    if (op == "minmax") {
        bool changed = !has(st, "has");
        if (changed) {
            for (const char* k : {"mn", "mx"}) (*st.hash())[k] = v;
            for (const char* k : {"mnK", "mxK"}) (*st.hash())[k] = key;
            (*st.hash())["has"] = Value::boolean(true);
        } else {
            if (before(key, get(st, "mnK"))) { (*st.hash())["mn"] = v; (*st.hash())["mnK"] = key; changed = true; }
            if (before(get(st, "mxK"), key)) { (*st.hash())["mx"] = v; (*st.hash())["mxK"] = key; changed = true; }
        }
        if (changed) next.push_back(applyArith("..", get(st, "mn"), get(st, "mx")));
        return;
    }
    bool better = !has(st, "has");
    if (!better) better = op == "max" ? before(get(st, "bestK"), key) : before(key, get(st, "bestK"));
    if (better) {
        (*st.hash())["bestK"] = key;
        (*st.hash())["has"] = Value::boolean(true);
        next.push_back(v);
    }
}

// ---- repeated: a value on its second and every later coming, by :as and :with
void repeatedStep(Interpreter& I, Value& step, const Value& v, ValueList& next) {
    Value& st = stateOf(step);
    Value asFn = get(step, "as"), withFn = get(step, "with");
    Value arg = get(step, "arg");
    if (asFn.t != VT::Code && arg.t == VT::Code) asFn = arg;
    Value key = asFn.t == VT::Code ? I.callCallable(asFn, ValueList{v}) : v;
    if (withFn.t != VT::Code) {
        if (!has(st, "seen")) (*st.hash())["seen"] = Value::makeHash();
        auto& seen = *(*st.hash())["seen"].hash();
        std::string id = whichOf(key);
        if (seen.count(id)) next.push_back(v); else seen[id] = Value::boolean(true);
        return;
    }
    if (!has(st, "keys")) (*st.hash())["keys"] = Value::array();
    ValueList& keys = *(*st.hash())["keys"].arr();
    for (auto& k : keys)
        if (I.callCallable(withFn, ValueList{k, key}).truthy()) { next.push_back(v); return; }
    keys.push_back(key);
}

// ---- comb: the stream is one text; a piece cut in two by the chunks is
//      put together by the next chunk, and a regex never matches across what
//      it has already passed
void combStep(Interpreter& I, Value& step, const Value* in, ValueList& next, bool& complete) {
    Value& st = stateOf(step);
    Value what; bool haveWhat = false, haveLimit = false;
    double limit = 0;
    for (auto& a : argsOf(step)) {
        if (a.t == VT::Pair && a.namedArg) continue;           // :match changes nothing here
        if (!haveWhat) { what = a; haveWhat = true; continue; }
        if (a.t == VT::Whatever || haveLimit) continue;        // `*` and Inf are no limit
        double lv = a.toNum();
        if (std::isinf(lv) && lv > 0) continue;
        limit = lv; haveLimit = true;
    }
    long long count = get(st, "count").toInt();
    auto push = [&](Value p) {
        if (haveLimit && (double)count >= limit) { complete = true; return; }
        next.push_back(std::move(p));
        count++;
        if (haveLimit && (double)count >= limit) complete = true;
    };
    if (haveLimit && limit < 1) { complete = true; return; }
    const bool byCount = haveWhat && (what.t == VT::Int || what.t == VT::Num);
    const long long n = byCount ? what.toInt() : 0;
    const bool byRegex = haveWhat && what.t == VT::Regex;
    const bool byNeedle = haveWhat && what.t == VT::Str && !what.s.empty();
    std::string carry = get(st, "carry").toStr();
    auto pieces = [&](const std::string& t, ValueList a) {
        Value r = I.methodCall(Value::str(t), "comb", std::move(a));
        if (r.t == VT::Array && r.arr()) for (auto& p : *r.arr()) { if (complete) break; push(p); }
    };
    if (!in) {   // the end: an n-character comb gives what is left; the others drop it
        if (byCount && n > 1 && !carry.empty()) push(Value::str(carry));
        (*st.hash())["carry"] = Value::str("");
    } else {
        std::string text = carry + I.strOf(*in);   // (a Failure throws here)
        carry.clear();
        if (byRegex) {
            Value gAdv = Value::pair("g", Value::boolean(true));
            gAdv.namedArg = true;
            Value ms = I.methodCall(Value::str(text), "match", ValueList{what, gAdv});
            ValueList matches;
            if (ms.t == VT::Array && ms.arr()) matches = *ms.arr();
            else if (ms.t == VT::Match) matches.push_back(ms);
            long long endPos = -1;
            for (auto& mm : matches) {
                if (complete) break;
                push(Value::str(I.methodCall(mm, "Str", ValueList{}).toStr()));
                endPos = I.methodCall(mm, "pos", ValueList{}).toInt();
            }
            carry = endPos < 0 ? text : substrFrom(I, text, endPos);
        } else if (byNeedle) {
            pieces(text, ValueList{what});
            Value ri = I.methodCall(Value::str(text), "rindex", ValueList{what});
            long long nlen = charsOf(I, what.toStr());
            std::string tail = defined(ri) ? substrFrom(I, text, ri.toInt() + nlen) : text;
            long long keep = nlen - 1, tlen = charsOf(I, tail);
            carry = keep <= 0 ? std::string() : substrFrom(I, tail, tlen - keep < 0 ? 0 : tlen - keep);
        } else if (byCount && n > 1) {
            long long tlen = charsOf(I, text), whole = (tlen / n) * n;
            pieces(strMeth(I, text, "substr", ValueList{Value::integer(0), Value::integer(whole)}),
                   ValueList{Value::integer(n)});
            carry = substrFrom(I, text, whole);
        } else pieces(text, ValueList{});   // characters
        (*st.hash())["carry"] = Value::str(carry);
    }
    (*st.hash())["count"] = Value::integer(count);
}

// ---- rotor: batches of n, then a gap: skip g values, or keep the last -g
struct RotorSpec { long long n; long long gap; };
std::vector<RotorSpec> rotorSpecs(Interpreter& I, const ValueList& args, bool& partial, bool& ok) {
    std::vector<RotorSpec> specs;
    partial = false; ok = true;
    for (auto& a : args) {
        if (a.t == VT::Pair && a.namedArg) {
            if (a.s == "partial") partial = !a.pairVal() || a.pairVal()->truthy();
            continue;
        }
        if (a.t == VT::Pair) {
            Value k = I.methodCall(a, "key", ValueList{}), v = I.methodCall(a, "value", ValueList{});
            specs.push_back({k.toInt(), v.toInt()});
        } else if (a.t == VT::Int) specs.push_back({a.toInt(), 0});
        else { ok = false; return specs; }
    }
    for (auto& s : specs) if (s.n < 1 || -s.gap >= s.n) ok = false;
    if (specs.empty()) ok = false;
    return specs;
}
void rotorStep(Interpreter& I, Value& step, const Value* in, ValueList& next) {
    Value& st = stateOf(step);
    bool partial, ok;
    auto specs = rotorSpecs(I, argsOf(step), partial, ok);
    if (!has(st, "buf")) (*st.hash())["buf"] = Value::array();
    ValueList& buf = *(*st.hash())["buf"].arr();
    long long idx = get(st, "idx").toInt(), skip = get(st, "skip").toInt();
    if (!in) {
        if (partial && !buf.empty()) next.push_back(arrayOf(buf));
        buf.clear();
        return;
    }
    if (skip > 0) { (*st.hash())["skip"] = Value::integer(skip - 1); return; }
    buf.push_back(*in);
    const RotorSpec& s = specs[(size_t)idx % specs.size()];
    if ((long long)buf.size() < s.n) return;
    next.push_back(arrayOf(buf));   // an Array, as Rakudo's Supply.rotor gives
    if (s.gap < 0) buf.erase(buf.begin(), buf.end() + s.gap);
    else { buf.clear(); skip = s.gap; }
    (*st.hash())["skip"] = Value::integer(skip);
    (*st.hash())["idx"] = Value::integer((idx + 1) % (long long)specs.size());
}

// ---- snip: each test in turn ends the current piece; the value that passes
//      it starts the next one
void snipStep(Interpreter& I, Value& step, const Value* in, ValueList& next) {
    Value& st = stateOf(step);
    if (!has(st, "chunk")) (*st.hash())["chunk"] = Value::array();
    ValueList& chunk = *(*st.hash())["chunk"].arr();
    if (!in) { if (!chunk.empty()) next.push_back(listOf(chunk)); chunk.clear(); return; }
    ValueList tests;
    for (auto& a : argsOf(step)) if (!(a.t == VT::Pair && a.namedArg)) tests.push_back(a);
    size_t ti = (size_t)get(st, "ti").toInt();
    if (ti < tests.size()) {
        const Value& t = tests[ti];
        bool hit;
        if (t.t == VT::Code) hit = predAnswerTruthy(I, I.callCallable(t, ValueList{*in}), *in);
        else if (t.t == VT::Regex) hit = I.regexAccepts(*in, t.s, &t);
        else hit = applyArith("~~", *in, t).truthy();
        if (hit) {
            next.push_back(listOf(chunk));
            chunk.clear();
            (*st.hash())["ti"] = Value::integer((long long)ti + 1);
        }
    }
    chunk.push_back(*in);
}

// ---- decode: the last character of each chunk waits for the next one, so a
//      character in two chunks is not given in halves
void decodeStep(Interpreter& I, Value& step, const Value* in, ValueList& next) {
    Value& st = stateOf(step);
    std::string held = get(st, "held").toStr();
    if (!in) { if (!held.empty()) next.push_back(Value::str(held)); (*st.hash())["held"] = Value::str(""); return; }
    ValueList a = argsOf(step);
    std::string text = held + I.methodCall(*in, "decode", a).toStr();
    Value chs = I.methodCall(Value::str(text), "comb", ValueList{});
    held.clear();
    if (chs.t == VT::Array && chs.arr() && !chs.arr()->empty()) {
        auto& cs = *chs.arr();
        std::string head;
        for (size_t i = 0; i + 1 < cs.size(); i++) head += cs[i].toStr();
        held = cs.back().toStr();
        if (!head.empty()) next.push_back(Value::str(head));
    }
    (*st.hash())["held"] = Value::str(held);
}

} // namespace

bool supplyStepOp(std::string_view m, const ValueList& args) {
    if (isRunningOp(m) || isWholeOp(m)) {
        if (m == "rotor" && args.empty()) return false;   // the list method says what is missing
        return true;
    }
    // counted from the end: head(*-2)
    const Value* a = firstPositional(args);
    return m == "head" && a && a->t == VT::Code;
}

Value makeSupplyStep(std::string_view m, const ValueList& args) {
    Value step = Value::makeHash();
    std::string op(m);
    if (supplyStepOp(m, args) && !isRunningOp(m)) { (*step.hash())["meth"] = Value::str(op); op = "whole"; }
    (*step.hash())["op"] = Value::str(op);
    if (const Value* a = firstPositional(args)) (*step.hash())["arg"] = *a;
    Value all = Value::array(); *all.arr() = args;
    (*step.hash())["args"] = all;
    for (auto& a : args)
        if (a.t == VT::Pair && a.namedArg && a.pairVal() &&
            (a.s == "as" || a.s == "with" || a.s == "chomp" || a.s == "expires" || a.s == "elems" || a.s == "seconds"))
            (*step.hash())[a.s.str()] = *a.pairVal();
    if (op == "squish" && !has(step, "as") && get(step, "arg").t == VT::Code) (*step.hash())["as"] = get(step, "arg");
    (*step.hash())["state"] = Value::makeHash();
    return step;
}

bool supplyStepKnown(std::string_view op) { return op == "whole" || isRunningOp(op); }

void supplyStepValue(Interpreter& I, Value& step, const Value& v, ValueList& next, bool& complete) {
    const std::string op = get(step, "op").toStr();
    if (op == "whole") {
        Value& st = stateOf(step);
        if (!has(st, "buf")) (*st.hash())["buf"] = Value::array();
        (*st.hash())["buf"].arr()->push_back(v);
    }
    else if (op == "min" || op == "max" || op == "minmax") extremeStep(I, step, op, v, next);
    else if (op == "repeated") repeatedStep(I, step, v, next);
    else if (op == "comb") combStep(I, step, &v, next, complete);
    else if (op == "rotor") {
        bool partial, ok;
        rotorSpecs(I, argsOf(step), partial, ok);
        // a spec the steps cannot follow (a list of specs, an overlap as long
        // as a batch) is the list method's to answer, at the end
        if (!ok) {
            (*step.hash())["op"] = Value::str("whole");
            (*step.hash())["meth"] = Value::str("rotor");
            supplyStepValue(I, step, v, next, complete);
            return;
        }
        rotorStep(I, step, &v, next);
    }
    else if (op == "snip") snipStep(I, step, &v, next);
    else if (op == "rotate") {
        // rotate(n): the first n wait for the end, the rest pass at once; a
        // turn the other way needs the last value first, and is the list's
        Value arg = get(step, "arg");
        long long n = arg.t == VT::Nil ? 1 : arg.toInt();
        if (n < 0 || !(arg.t == VT::Nil || arg.t == VT::Int)) {
            (*step.hash())["op"] = Value::str("whole");
            (*step.hash())["meth"] = Value::str("rotate");
            supplyStepValue(I, step, v, next, complete);
            return;
        }
        Value& st = stateOf(step);
        if (!has(st, "held")) (*st.hash())["held"] = Value::array();
        ValueList& held = *(*st.hash())["held"].arr();
        if ((long long)held.size() < n) held.push_back(v); else next.push_back(v);
    }
    else if (op == "do") { I.callCallable(get(step, "arg"), ValueList{v}); next.push_back(v); }
    else if (op == "encode") next.push_back(I.methodCall(v, "encode", argsOf(step)));
    else if (op == "decode") decodeStep(I, step, &v, next);
}

void supplyStepFlush(Interpreter& I, Value& step, ValueList& next) {
    const std::string op = get(step, "op").toStr();
    if (op == "whole") {
        Value& st = stateOf(step);
        ValueList buf = has(st, "buf") ? *(*st.hash())["buf"].arr() : ValueList{};
        (*st.hash())["buf"] = Value::array();
        // the List's method, but for the two a List has not in the Supply's
        // sense (split joins the stream first; grab hands it over whole),
        // which are the list-made Supply's
        const std::string meth = get(step, "meth").toStr();
        if (meth == "grab" && get(step, "arg").t == VT::Code) {   // the whole stream, as $_
            Value r = I.callCallable(get(step, "arg"), ValueList{listOf(std::move(buf))});
            if (r.t == VT::Array) forceLazy(r);   // a map is lazy: every value of it
            for (auto& x : r.t == VT::Array ? *r.arr() : r.flatten()) next.push_back(x);
            return;
        }
        if (meth == "split" || meth == "grab") {
            Value r = I.methodCall(listSupply(std::move(buf)), meth, argsOf(step));
            if (r.t == VT::Hash && r.hash() && r.hash()->count("values") && (*r.hash())["values"].arr())
                for (auto& x : *(*r.hash())["values"].arr()) next.push_back(x);
            return;
        }
        // (tail of nothing emits Any, as the list-made Supply does)
        if (meth == "tail" && buf.empty() && !firstPositional(argsOf(step))) { next.push_back(Value::any()); return; }
        Value r = I.methodCall(listOf(std::move(buf)), meth, argsOf(step));
        if (r.t == VT::Array && r.arr()) {
            r = I.methodCall(r, "eager", ValueList{});
            if (r.t == VT::Array && r.arr()) for (auto& x : *r.arr()) next.push_back(x);
        }
        else if (!(meth == "tail" || meth == "head") || defined(r)) next.push_back(r);
        return;
    }
    bool complete = false;
    if (op == "comb") combStep(I, step, nullptr, next, complete);
    else if (op == "rotor") rotorStep(I, step, nullptr, next);
    else if (op == "snip") snipStep(I, step, nullptr, next);
    else if (op == "decode") decodeStep(I, step, nullptr, next);
    else if (op == "rotate") {   // fewer values than n: the list's turn of what came
        Value& st = stateOf(step);
        if (!has(st, "held")) return;
        Value arg = get(step, "arg");
        Value r = I.methodCall(listOf(*(*st.hash())["held"].arr()), "rotate", ValueList{Value::integer(arg.t == VT::Nil ? 1 : arg.toInt())});
        if (r.t == VT::Array && r.arr()) for (auto& x : *r.arr()) next.push_back(x);
        (*st.hash())["held"] = Value::array();
    }
}

bool supplyListRuns(std::string_view m, const ValueList& args, bool srcQuit) {
    const Value* a = firstPositional(args);
    const bool code = a && a->t == VT::Code;
    if (m == "split") return false;              // (it joins the stream first)
    if (code && (m == "head" || m == "tail")) return srcQuit;   // (a count, asked for once: not a step's code)
    if (m == "do" || m == "grab" || m == "map" || m == "grep" || m == "produce" || m == "reduce") return code;
    if (supplyStepOp(m, args) || m == "unique" || m == "squish" || m == "lines" || m == "words") return true;
    if (m == "first") {                          // (`:end` reads backwards)
        for (auto& x : args) if (x.t == VT::Pair && x.s == "end") return false;
        return code;
    }
    return srcQuit && (m == "head" || m == "skip" || m == "elems" || m == "batch");
}

Value supplyQuitWith(Interpreter& I, ValueList values, const RakuError& e) {
    Value s = listSupply(std::move(values));
    (*s.hash())["quit-reason"] = I.exceptionFor(e);
    (*s.hash())["quit-message"] = Value::str(e.message);
    return s;
}

} // namespace rakupp
