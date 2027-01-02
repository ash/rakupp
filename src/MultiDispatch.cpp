// MultiDispatch.cpp — choosing a multi's candidate, and what a redispatch finds
//
// A call of a multi sub (dispatchMultiSub) or of a multi method
// (dispatchMultiMethod) scores the candidates, or takes the answer the
// dispatch cache has for its argument shape (dispatchCacheLookup), runs the
// winner, and leaves a record of itself on the redispatch stack while it runs:
// callsame, nextsame, callwith, nextwith, samewith, nextcallee and lastcall
// read it (BuiltinsRegister.cpp).
//
// The record is a MultiFrame on this file's own C++ frame: three references
// and the arguments. Every call has one, whatever its candidate's body says,
// because the redispatcher need not be written there. A block the caller
// passed in, or one held in a variable, reaches the running multi's record
// too (as it does in Rakudo).
#include "InterpreterParts.h"
#include "CallLanes.h"
#include "BindPlan.h"

namespace rakupp {

bool bridgedNumericInfix(Interpreter& I, const std::string& op, const Value& l, const Value& r, Value& out);   // InterpreterOperators.cpp
// (InterpreterCore.cpp, beside the scores it compares)
bool candidateBeats(Interpreter& I, const Value& cand, const std::vector<int>& vec, int s, bool candRw,
                    const Value* best, const std::vector<int>& bestVec, int bestScore, bool bestRw);
Value setCoerceOne(const std::string& op, const Value& v);

// A multi dispatch's per-parameter score vectors, leased from a per-thread
// pool and handed back cleared: a vector per dispatch was two or three heap
// blocks per call. A dispatch nested in a `where` or a candidate leases its
// own.
struct ScoreVec {
    static thread_local std::vector<std::vector<int>> pool;
    std::vector<int> v;
    // (leased only by a dispatch that scores: one the cache answers uses neither vector)
    bool lease() { if (!v.capacity() && !pool.empty()) { v = std::move(pool.back()); pool.pop_back(); } return true; }
    ~ScoreVec() { if (v.capacity() && pool.size() < 16) { v.clear(); pool.push_back(std::move(v)); } }
};
thread_local std::vector<std::vector<int>> ScoreVec::pool;

// The candidates a multi dispatch has already run (nextsame / callsame move
// past them): eight inline, which is every real chain, and a vector after.
struct VisitedCands {
    const Value* inl[8]; size_t n = 0; std::vector<const Value*> more;
    bool empty() const { return n == 0; }
    void push_back(const Value* v) { if (n < 8) inl[n] = v; else more.push_back(v); n++; }
    bool contains(const Value* v) const {
        for (size_t k = 0; k < n && k < 8; k++) if (inl[k] == v) return true;
        for (auto* m : more) if (m == v) return true;
        return false;
    }
};

// One dispatch, through all its candidates: the group, what it was called on,
// and the candidates that have had their turn.
struct MultiChain {
    Interpreter& I;
    const Value& code;
    const Value* self;                        // the invocant; null for a sub
    const std::vector<ExprPtr>* rwArgs;
    VisitedCands visited{};
    bool lane = false;                        // nothing is set up for this call (multiSubStep's lane)
    // A method's: the frame of the class chain this group was reached through
    // (invokeMethodChain), whose next method is in line after the group. `up`
    // is that method once the frame may be gone (MultiFrame::nextFn).
    Interpreter::RedispatchCtx* parent = nullptr;
    std::function<Value(ValueList)> up{};
    bool hasParent() const { return parent || up; }
    Value callParent(ValueList as) const { return parent ? parent->next(std::move(as)) : up(std::move(as)); }
    Value run(ValueList as) { return self ? I.multiMethodStep(*this, std::move(as)) : I.multiSubStep(*this, std::move(as)); }
};

// The record of a running candidate (see the top of the file).
struct MultiFrame final : Interpreter::RedispatchCtx {
    MultiChain& ch;
    MultiFrame(MultiChain& c, const ValueList& as) : ch(c) { sameArgs = as; }
    Value next(ValueList na) override { return ch.run(std::move(na)); }
    bool canRestart() const override { return true; }
    Value restart(ValueList na) override {
        return ch.self ? ch.I.invokeMethod(ch.code, *ch.self, std::move(na), ch.rwArgs)
                       : ch.I.callCallable(ch.code, std::move(na), ch.rwArgs);
    }
    // whether `next` would find a candidate, asked with the arguments this
    // frame redispatches with
    bool hasNext() override {
        if (ch.self) return true;
        for (auto& cand : ch.code.code()->cold().candidates)
            if (cand.code() && !cand.code()->ci().isProto && !cand.code()->ci().isProtoBody &&
                !ch.visited.contains(&cand) && ch.I.scoreCandidate(cand, sameArgs) >= 0) return true;
        return false;
    }
    // …and `next` as a routine of its own (nextcallee): it keeps its place in
    // the candidates, so it answers the same each time and after the call ended
    std::function<Value(ValueList)> nextFn() override {
        struct Kept { Value code, self; VisitedCands visited; std::function<Value(ValueList)> up{}; };
        auto k = std::make_shared<Kept>(Kept{ch.code, ch.self ? *ch.self : Value(), ch.visited,
                                             ch.parent ? ch.parent->nextFn() : ch.up});
        return [I = &ch.I, k, isMethod = ch.self != nullptr, rw = ch.rwArgs](ValueList na) -> Value {
            MultiChain c{*I, k->code, isMethod ? &k->self : nullptr, rw, k->visited};
            c.up = k->up;
            return c.run(std::move(na));
        };
    }
    std::function<Value(ValueList)> restartFn() const override {
        return [I = &ch.I, code = ch.code, self = ch.self ? *ch.self : Value(), isMethod = ch.self != nullptr,
                rw = ch.rwArgs](ValueList na) -> Value {
            return isMethod ? I->invokeMethod(code, self, std::move(na), rw) : I->callCallable(code, std::move(na), rw);
        };
    }
};

// The next candidate of a multi sub for `as`: the best one not visited yet
Value Interpreter::multiSubStep(MultiChain& ch, ValueList as) {
    const Value& codeVal = ch.code;
    const std::vector<ExprPtr>* const rwArgs = ch.rwArgs;
    VisitedCands& visited = ch.visited;
    Callable& c = *codeVal.code();
    const Value* best = nullptr; int bestScore = -1; ScoreVec bestS, vecS; std::vector<int>& bestVec = bestS.v; std::vector<int>& vec = vecS.v;
    bool bestRw = false;
    const Value* matched[8]; int nMatched = 0;   // every candidate that fit (ambiguity check)
    // `vec` is hoisted and CLEARED per candidate rather than rebuilt: declared
    // inside the loop, every candidate of every call paid a heap allocation for
    // a handful of ints. `bestVec = vec` copies rather than moves for the same
    // reason — a move steals vec's buffer and the next iteration allocates again.
    // multimeth is 400k calls x 2 candidates, so it is 800k allocations there.
    // `proto f(Int $x) {*}; multi f($) {…}; f 'foo'` — a LITERAL argument
    // the PROTO's own signature refuses never reaches a candidate, even one
    // that would take it (S06-multi/proto.t). Whether the group has such a
    // proto at all is decided once.
    // The PROTO's signature bounds every call — Rakudo binds it before a
    // candidate is tried: too many or too few positionals for it, or a
    // `|c(Int $x)` sub-signature the arguments do not bind, fails there
    // (`proto qa($x) {*}; qa(1, 2)`; `proto f(|c(Int $x)) {*}; f 'foo'`;
    // `proto bar {*}` is `()`). A multi SUB group only — a method proto
    // carries its invocant and an implicit *%_.
    if (visited.empty() && c.ci().protoShapeScan.get() != 0) {
        const Callable* proto = nullptr;
        for (auto& pc : c.cold().candidates)
            if (pc.code() && pc.code()->ci().isProto && !pc.code()->ci().isMethod) { proto = pc.code(); break; }
        if (c.ci().protoShapeScan.get() < 0) c.ci().protoShapeScan = proto ? 1 : 0;
        if (proto) {
            long long minPos = 0, maxPos = 0;
            bool unbounded = false;
            const Param* capSub = nullptr;
            std::string sigt;
            bool anyParam = false;
            if (proto->ci().params) {
                for (auto& p : *proto->ci().params) {
                    if (p.invocant) continue;
                    anyParam = true;
                    if (!sigt.empty()) sigt += ", ";
                    sigt += (p.slurpy && p.sigil != '|' ? "*" : "") + std::string(p.named ? ":" : "") +
                            (p.type.empty() ? std::string() : p.type + " ") +
                            (p.sigil == '|' && (p.name.empty() || p.name[0] != '|') ? "|" : "") + p.name;
                    if (p.named || (p.slurpy && p.sigil == '%')) continue;
                    if (p.slurpy || p.sigil == '|') {
                        if (p.subSig && !capSub) capSub = &p; else unbounded = true;
                        continue;
                    }
                    maxPos++;
                    if (!p.optional && !p.defaultVal && !p.litVal) minPos++;
                }
            }
            if (!anyParam && !proto->ci().hadSig && (!proto->ci().placeholders.empty() || proto->ci().usesArgs)) unbounded = true;
            // …and a NAMED argument the proto has no place for fails there
            // too, whatever a candidate's `*%` would take:
            // `proto f($, :$enc) {*}; f('x', :bogus)` (Rakudo)
            if (proto->ci().params && anyParam) refuseUnknownNamed(proto->ci().params, as);
            if (capSub && (maxPos > 0 || unbounded)) { capSub = nullptr; unbounded = true; }
            if (capSub) {
                // the capture's own signature takes the arguments
                auto tmp = makeSlabShared<Env>(); tmp->parent = tctx().cur;
                ValueList bargs = as;
                { struct SSB { int& d; SSB(int& x) : d(x) { d++; } ~SSB() { d--; } } ssb{tctx().subSigBind};
                  bindParams(*capSub->subSig, bargs, tmp); }
                // …and bindParams leaves the count to its caller
                size_t req = 0, mx = 0, got = 0;
                bool open = false;
                for (auto& ip : *capSub->subSig) {
                    if (ip.named || ip.invocant) continue;
                    if (ip.slurpy || ip.sigil == '|') { open = true; continue; }
                    mx++;
                    if (!ip.optional && !ip.defaultVal && !ip.litVal) req++;
                }
                for (auto& a : as) if (!isNamedArg(a)) got++;
                if (got < req || (!open && got > mx)) {
                    size_t want = got < req ? req : mx;
                    std::string cn = capSub->name;
                    if (!cn.empty() && cn[0] == '|') cn.erase(0, 1);
                    throw RakuError{Value::typeObj("X::AdHoc"),
                        std::string(got < req ? "Too few" : "Too many") + " positionals passed to '" + c.ci().name +
                        "'; expected " + std::to_string(want) + " argument" + (want == 1 ? "" : "s") +
                        " but got " + std::to_string(got) + " in sub-signature" +
                        (cn.empty() ? std::string() : " or parameter " + cn)};
                }
            }
            else if (!unbounded) {
                long long npos = 0;
                for (auto& a : as) if (!isNamedArg(a)) npos++;
                if (npos < minPos || npos > maxPos) {
                    std::string argProf;
                    Value argTypes = Value::array(); argTypes.isList = true;
                    for (auto& a : as) {
                        if (isNamedArg(a)) continue;
                        if (!argProf.empty()) argProf += ", ";
                        argProf += a.typeName();
                        argTypes.arr()->push_back(Value::str(a.typeName()));
                    }
                    throwTypedV("X::TypeCheck::Argument",
                        {{"objname", Value::str(c.ci().name)}, {"signature", Value::str("(" + sigt + ")")},
                         {"arguments", argTypes}, {"protoguilt", Value::boolean(true)}},
                        "Calling " + c.ci().name + "(" + argProf + ") will never work with signature of the proto (" +
                        sigt + ")");
                }
            }
        }
    }
    if (visited.empty() && rwArgs && rwArgs->size() == as.size() && c.ci().protoTypedScan.get() != 0) {
        static const std::set<std::string> kCore = {"Int", "Str", "Num", "Rat", "Complex", "Bool"};
        if (c.ci().protoTypedScan.get() < 0) {
            bool typed = false;
            for (auto& pc : c.cold().candidates)
                if (pc.code() && (pc.code()->ci().isProto || pc.code()->ci().isProtoBody) && pc.code()->ci().params)
                    for (auto& p : *pc.code()->ci().params)
                        if (!p.invocant && !p.named && !p.slurpy && p.sigil == '$' && kCore.count(p.type))
                            typed = true;
            c.ci().protoTypedScan = typed ? 1 : 0;
        }
        if (c.ci().protoTypedScan.get() == 1)
            for (auto& pc : c.cold().candidates) {
                if (!pc.code() || !(pc.code()->ci().isProto || pc.code()->ci().isProtoBody) || !pc.code()->ci().params) continue;
                size_t i = 0; bool bad = false; std::string sigt;
                for (auto& p : *pc.code()->ci().params) {
                    if (p.invocant) continue;
                    if (!sigt.empty()) sigt += ", ";
                    sigt += p.type.empty() ? p.name : p.name.empty() ? p.type : p.type + " " + p.name;
                    if (bad || p.named || p.slurpy) continue;
                    while (i < as.size() && isNamedArg(as[i])) i++;   // (a named argument is no position)
                    if (i >= as.size()) continue;
                    if (p.sigil != '$') { i++; continue; }
                    const Expr* ae = (*rwArgs)[i].get();
                    const Value& av = as[i++];
                    const bool lit = ae && (ae->kind == NK::StrLit || ae->kind == NK::InterpStr ||
                                            ae->kind == NK::IntLit || ae->kind == NK::NumLit);
                    if (lit && kCore.count(p.type) && !p.coerce && !p.whereExpr && !rtTypeMatch(av, p.type)) bad = true;
                }
                if (!bad) break;
                std::string argProf;
                Value argTypes = Value::array(); argTypes.isList = true;
                for (auto& a : as) {
                    if (isNamedArg(a)) continue;
                    if (!argProf.empty()) argProf += ", ";
                    argProf += a.typeName();
                    argTypes.arr()->push_back(Value::str(a.typeName()));
                }
                throwTypedV("X::TypeCheck::Argument",
                    {{"objname", Value::str(c.ci().name)}, {"signature", Value::str("(" + sigt + ")")},
                     {"arguments", argTypes}, {"protoguilt", Value::boolean(true)}},
                    "Calling " + c.ci().name + "(" + argProf + ") will never work with proto signature (" + sigt + ")");
            }
    }
    // the dispatch cache's answer for this argument shape (dispatchCacheLookup)
    uint32_t wherePattern = UINT32_MAX;   // outcomes the where-aware cache evaluated
    const void* cacheHit = nullptr;       // …in this entry
    const Value* cached = visited.empty() && c.dispatchCache.p.load(std::memory_order_relaxed)
        ? dispatchCacheLookup(c, nullptr, as, &wherePattern, true, &cacheHit) : nullptr;
    if (cached) { if (cached != dispatchToBuiltin()) { best = cached; bestScore = 0; } }   // (else: no candidate)
    else if (bestS.lease() && vecS.lease())
    for (auto& cand : c.cold().candidates) {
        if (cand.code() && (cand.code()->ci().isProto || cand.code()->ci().isProtoBody))
            continue; // the proto defines the group; it is not a candidate
        if (visited.contains(&cand)) continue;
        vec.clear();
        WhereAssume wa;
        const bool assumed = wherePattern != UINT32_MAX && dispatchWhereBits(c, &cand, wherePattern, wa, cacheHit);
        int s = scoreCandidate(cand, as, &vec, nullptr, assumed ? &wa : nullptr);
        if (s >= 0 && visited.empty() && rwCandidateRejects(cand, as.size(), rwArgs, &as)) s = -1;
        // a tie goes to the candidate binding a container `is rw`
        bool candRw = s >= 0 && rwArgs && visited.empty() && rwCandidateBinds(cand, rwArgs);
        if (candidateBeats(*this, cand, vec, s, candRw, best, bestVec, bestScore, bestRw))
            { bestScore = s; best = &cand; bestVec = vec; bestRw = candRw; }
        if (s >= 0 && nMatched < 8) matched[nMatched++] = &cand;
    }
    if (!cached && best && visited.empty() && nMatched > 1) throwIfAmbiguous(c, best, matched, nMatched, as);
    if (!cached && best && bestScore >= 0 && wherePattern != UINT32_MAX)
        dispatchCacheRecord(c, wherePattern, best, cacheHit);
    else if (!cached && (!best || bestScore >= 0) && visited.empty() && c.ci().dispatchCacheable != 0)
        dispatchCacheStore(c, nullptr, as, best && bestScore >= 0 ? best : nullptr);   // null: the fallback's
    if (!best || bestScore < 0) {
        // A redispatch (callsame/nextsame) that runs past the last same-class
        // candidate: for a METHOD multi, defer up the inheritance tree to the
        // outer dispatcher (the parent class's method pushed by
        // invokeMethodChain); otherwise → Nil. …except past the last USER
        // candidate of an operator the language has: the built-in is the
        // next candidate there, as it is for a call no user candidate takes
        // (below). `multi infix:<*>(UInt $a, UInt $b) { callsame() mod $m }`
        // — modular arithmetic over the core `*` — got Nil.
        if (!visited.empty()) {
            if (as.size() == 2 && !c.ci().isMethod && c.ci().name.size() > 8 && c.ci().name.back() == '>' &&
                c.ci().name.rfind("infix:<", 0) == 0) {
                if (Value bv; bridgedNumericInfix(*this, c.ci().name.substr(7, c.ci().name.size() - 8), as[0], as[1], bv))
                    return bv;
                try { return applyArith(c.ci().name.substr(7, c.ci().name.size() - 8), as[0], as[1]); }
                catch (RakuError& e) {
                    if (e.message.rfind("Unsupported operator", 0) != 0) throw;
                }
            }
            return Value::nil();
        }
        // no candidate takes the Junction itself — autothread over it
        // (recursively, so `mstest(1&2 | 3)` threads down to the leaves), an
        // all/none one before an any/one, whatever its position
        for (int pass = 0; pass < 2; pass++)
        for (size_t ai = 0; ai < as.size(); ai++) {
            if (!isJunction(as[ai]) || (pass == 0) != (as[ai].enumName() == "all" || as[ai].enumName() == "none")) continue;
            Value out = Value::array(); out.setEnumName(as[ai].enumName());
            for (auto& e : *as[ai].arr()) {
                ValueList a2 = as; a2[ai] = e;
                out.arr()->push_back(callCallable(codeVal, a2, rwArgs));
            }
            return out;
        }
        // A user `multi infix:<+>(Color, Color)` EXTENDS the operator, it does
        // not replace it: when no user candidate fits, the built-in one still
        // has to answer. That matters for the by-name call form
        // (`::('&infix:<' ~ $op ~ '>')($a, $b)` — how Color's own arithmetic
        // helper reaches +/-/*//), which finds only the user's candidates.
        // …but only an operator the language HAS: for a user-only one
        // (`multi infix:<qq>(Int, Int)` called with Strs) the built-in
        // path finds nothing and would hand the call straight back to
        // this dispatcher, round and round — it is X::Multi::NoMatch.
        if (as.size() == 2 && c.ci().name.size() > 8 && c.ci().name.back() == '>' &&
            c.ci().name.rfind("infix:<", 0) == 0) {
            // (`infix:<×>`'s built-in is `*`: uniOpWritten)
            const std::string bop = uniOpFold(c.ci().name.substr(7, c.ci().name.size() - 8));
            if (Value bv; bridgedNumericInfix(*this, bop, as[0], as[1], bv)) return bv;   // `V + 3`: V.Numeric
            try { return applyArith(bop, as[0], as[1]); }
            catch (RakuError& e) {
                if (e.message.rfind("Unsupported operator", 0) != 0) throw;
                // no built-in either: on to the no-candidate error below
            }
        }
        // …and so does the ONE-argument form every built-in infix has
        // (`&infix:<->(10)` is 10, `&infix:<(|)>(1)` is Set(1)). A probe
        // on two Ints, which reach no user code, tells a built-in operator
        // from a user-only one, for which this stays X::Multi::NoMatch.
        if (as.size() == 1 && c.ci().name.size() > 8 && c.ci().name.back() == '>' &&
            c.ci().name.rfind("infix:<", 0) == 0) {
            const std::string bop = uniOpFold(c.ci().name.substr(7, c.ci().name.size() - 8));
            bool known = true;
            try { applyArith(bop, Value::integer(1), Value::integer(1)); }
            catch (RakuError& e) { if (e.message.rfind("Unsupported operator", 0) == 0) known = false; }
            Value r;
            if (known && isSetOpStr(bop) && !isSetPredicateStr(bop)) return setCoerceOne(bop, as[0]);
            if (known && infixOneArgForm(bop, as[0], r)) return r;
        }
        // Same rule for a plain named routine: `multi sub is-prime(Complex:D)`
        // ADDS a candidate to the built-in &is-prime, it does not hide it.
        // Rakudo keeps CORE's candidates in the same dispatch, so a call the
        // user's candidates do not take still reaches the built-in — which is
        // how Math::NumberTheory's Gaussian-integer candidates call the
        // integer one (`is-prime($p.re.abs.Int)`) from inside themselves.
        if (!c.ci().isMethod && !c.ci().name.empty())
            if (const BuiltinFn* bf = builtinPtr(c.ci().name)) return (*bf)(*this, as);
        // Name the ARGUMENTS that found no candidate. The parens were empty
        // whatever was passed, so the one fact the reader needs to see — what
        // the call actually offered — was the one thing the message dropped.
        std::string argProf;
        for (auto& a : as) {
            if (isNamedArg(a)) continue;
            if (!argProf.empty()) argProf += ", ";
            argProf += a.typeName();
        }
        // `proto sub foo(Str) {*}; foo 42` — the PROTO's signature already
        // refuses the literal: Rakudo's compile-time X::TypeCheck::Argument,
        // with the blame on the proto
        if (rwArgs && rwArgs->size() == as.size())
            for (auto& pc : c.cold().candidates) {
                if (!pc.code() || !(pc.code()->ci().isProto || pc.code()->ci().isProtoBody) || !pc.code()->ci().params) continue;
                static const std::set<std::string> kCore = {"Int", "Str", "Num", "Rat", "Complex", "Bool"};
                size_t i = 0; bool bad = false; std::string sigt;
                for (auto& p : *pc.code()->ci().params) {
                    if (p.invocant) continue;
                    if (!sigt.empty()) sigt += ", ";
                    sigt += p.type.empty() ? p.name : p.name.empty() ? p.type : p.type + " " + p.name;
                    if (bad || p.named || p.slurpy) continue;
                    while (i < as.size() && isNamedArg(as[i])) i++;   // (a named argument is no position)
                    if (i >= as.size()) continue;
                    if (p.sigil != '$') { i++; continue; }
                    const Expr* ae = (*rwArgs)[i].get();
                    const Value& av = as[i++];
                    const bool lit = ae && (ae->kind == NK::StrLit || ae->kind == NK::InterpStr ||
                                            ae->kind == NK::IntLit || ae->kind == NK::NumLit);
                    if (lit && kCore.count(p.type) && !p.coerce && !p.whereExpr && !rtTypeMatch(av, p.type)) bad = true;
                }
                if (!bad) break;
                Value argTypes = Value::array(); argTypes.isList = true;
                for (auto& a : as) if (!isNamedArg(a)) argTypes.arr()->push_back(Value::str(a.typeName()));
                throwTypedV("X::TypeCheck::Argument",
                    {{"objname", Value::str(c.ci().name)}, {"signature", Value::str("(" + sigt + ")")},
                     {"arguments", argTypes}, {"protoguilt", Value::boolean(true)}},
                    "Calling " + c.ci().name + "(" + argProf + ") will never work with proto signature (" + sigt + ")");
            }
        throwMultiNoMatch(codeVal, as);
    }
    visited.push_back(best);
    MultiFrame frame(ch, as);
    RedispatchPush pushed(frame);
    // A candidate a plain routine's lane takes goes straight to it, past what
    // callCallable and callCallableRaw would look for: nothing is set up for
    // this call (`lane`, which holds for its first candidate only), it has no
    // wrapper and no role mixed in, and its plan takes the arguments.
    if (ch.lane) {
        ch.lane = false;
        Callable& b = *best->code();
        if (const BindPlan* bp = plainSubShape(b) ? b.ci().bindPlan.get() : nullptr;
            bp && !b.mixins.p && b.cold().wrappers.empty() && laneTakesCall(*bp, b, as, rwArgs, /*judged=*/true))
            return callPlainSub(*best, b, as, /*ownFrame=*/true, rwArgs);
    }
    return callCallable(*best, std::move(as), rwArgs, /*ownFrame=*/true, /*arityCheck=*/false, /*whereVerified=*/true);
}

Value Interpreter::dispatchMultiSub(const Value& codeVal, ValueList args, const std::vector<ExprPtr>* rwArgs, bool lane) {
    MultiChain ch{*this, codeVal, nullptr, rwArgs};
    // A `proto` with a real body wraps the whole dispatch: it runs first, and the
    // `{*}` inside it is where the candidates are chosen (S06). Only when there is
    // something to redispatch TO — a bodied proto that is the group's only member
    // is just a sub.
    if (const Value* pb = protoBodyOf(*codeVal.code()))
        return callProtoBody(*pb, [&ch](ValueList as) -> Value { return ch.run(std::move(as)); }, std::move(args), rwArgs);
    ch.lane = lane;
    return multiSubStep(ch, std::move(args));
}

// Which candidate takes a call of this shape, for a caller that compiles the
// call instead of making it (IntKernel.cpp): the winner, scored as a dispatch
// scores it, for every pattern the outcomes of the candidates' `where`s and
// literals can make — one pattern, the empty one, where they have none. False
// where a dispatch may depend on more than that, or runs a proto's body.
bool Interpreter::multiPickByShape(Callable& c, const ValueList& as, MultiTests& out) {
    out = MultiTests{};
    if (!c.ci().isMultiDispatcher || !c.cold().wrappers.empty() || !dispatchByShape(c) || protoBodyOf(c)) return false;
    // the candidates that fit when every test passes, and where each one's tests start
    struct Fit { const Value* cand; size_t off, n; };
    std::vector<Fit> fits;
    for (auto& cand : c.cold().candidates) {
        if (!cand.code()) return false;
        // (a proto's own signature bounds the call: only one that takes anything)
        if (cand.code()->ci().isProto) {
            for (auto& p : *cand.code()->ci().params) if (!p.slurpy || p.sigil == '%') return false;
            continue;
        }
        for (auto& p : *cand.code()->ci().params) if (p.invocant) return false;
        WhereAssume all; all.bits = ~uint64_t(0);
        if (scoreCandidate(cand, as, nullptr, nullptr, &all) < 0) continue;
        const size_t off = out.tests.size();
        size_t i = 0;
        for (auto& p : *cand.code()->ci().params) {
            if (p.named || p.slurpy) continue;
            if (p.whereExpr || p.litVal) out.tests.push_back({&cand, &p, i});
            i++;
        }
        fits.push_back({&cand, off, out.tests.size() - off});
    }
    if (out.tests.size() > 6 || fits.size() > 8) return false;   // (as the dispatch cache's where-aware entries)
    ScoreVec bestS, vecS;
    std::vector<int>& bestVec = bestS.v; std::vector<int>& vec = vecS.v;
    for (uint32_t bits = 0; bits < (1u << out.tests.size()); bits++) {
        const Value* best = nullptr;
        int bestScore = -1, nMatched = 0;
        const Value* matched[8];
        for (auto& f : fits) {
            WhereAssume wa; wa.bits = (bits >> f.off) & ((1u << f.n) - 1);
            vec.clear();
            const int s = scoreCandidate(*f.cand, as, &vec, nullptr, &wa);
            if (candidateBeats(*this, *f.cand, vec, s, false, best, bestVec, bestScore, false)) { bestScore = s; best = f.cand; bestVec = vec; }
            if (s >= 0) matched[nMatched++] = f.cand;
        }
        if (nMatched > 1) {
            try { throwIfAmbiguous(c, best, matched, nMatched, as); }
            catch (const RakuError&) { best = nullptr; out.died = true; }
        }
        out.win.push_back(best);
    }
    return true;
}

// …and of a multi method
Value Interpreter::multiMethodStep(MultiChain& ch, ValueList as) {
    const Value& codeVal = ch.code;
    const Value& self = *ch.self;
    const std::vector<ExprPtr>* const rwArgs = ch.rwArgs;
    VisitedCands& visited = ch.visited;
    Callable& c = *codeVal.code();
    const Value* best = nullptr; int bestScore = -1; ScoreVec bestS, vecS; std::vector<int>& bestVec = bestS.v; std::vector<int>& vec = vecS.v;
    const Value* matched[8]; int nMatched = 0;   // every candidate that fit (ambiguity check)
    // `vec` is hoisted and CLEARED per candidate rather than rebuilt: declared
    // inside the loop, every candidate of every call paid a heap allocation for
    // a handful of ints. `bestVec = vec` copies rather than moves for the same
    // reason — a move steals vec's buffer and the next iteration allocates again.
    // multimeth is 400k calls x 2 candidates, so it is 800k allocations there.
    // the dispatch cache's answer for this argument shape (dispatchCacheLookup)
    uint32_t wherePattern = UINT32_MAX;   // outcomes the where-aware cache evaluated
    const void* cacheHit = nullptr;       // …in this entry
    const Value* cached = visited.empty() && c.dispatchCache.p.load(std::memory_order_relaxed)
        ? dispatchCacheLookup(c, &self, as, &wherePattern, false, &cacheHit) : nullptr;
    if (cached) { best = cached; bestScore = 0; }
    else if (bestS.lease() && vecS.lease())
    for (auto& cand : c.cold().candidates) {
        if (cand.code() && (cand.code()->ci().isProto || cand.code()->ci().isProtoBody))
            continue; // the proto defines the group; it is not a candidate
        if (visited.contains(&cand)) continue;
        vec.clear();
        WhereAssume wa;
        const bool assumed = wherePattern != UINT32_MAX && dispatchWhereBits(c, &cand, wherePattern, wa, cacheHit);
        int s = scoreCandidate(cand, as, &vec, &self, assumed ? &wa : nullptr);
        if (s >= 0 && visited.empty() && rwCandidateRejects(cand, as.size(), rwArgs)) s = -1;
        // the invocant's definedness smiley (`D:U:` / `::?CLASS:D:`): a
        // constrained invocant REJECTS on mismatch and outranks an
        // unconstrained candidate on match — this is how a proto splits
        // its type-object and instance behaviours (JSON::Class everywhere)
        // The invocant is a parameter too, so it takes the FRONT slot of the
        // comparison vector rather than a bonus on the sum — otherwise a
        // candidate that dominates on a positional would win over the one
        // whose `:D` invocant actually matched.
        int invocantSlot = 0;
        if (s >= 0 && cand.code() && cand.code()->ci().params)
            for (auto& ip : *cand.code()->ci().params) {
                if (!ip.invocant) continue;
                if (ip.defConstraint) {
                    bool selfDef = isDefined(self);
                    if ((ip.defConstraint == 1 && !selfDef) ||
                        (ip.defConstraint == 2 && selfDef)) { s = -1; break; }
                    s += 1000; invocantSlot = 1;
                }
                // …and its TYPE: a candidate whose invocant type the object
                // is not is out, and a narrower one than Mu/Any outranks
                // it — Red's `(Red::Model:D:)` column accessor over the
                // `(Mu:D:)` placeholder a specialised model also carries
                if (!ip.type.empty() && ip.type != "Mu" && ip.type != "Any" && !ip.typeCapture) {
                    if (!typeMatchesInScope(self, ip.type, ip.typeIsSetting ? nullptr : cand.code()->closure.get())) { s = -1; break; }
                    invocantSlot += 2;
                }
                break;
            }
        vec.insert(vec.begin(), invocantSlot);
        if (candidateBeats(*this, cand, vec, s, false, best, bestVec, bestScore, false))
            { bestScore = s; best = &cand; bestVec = vec; }
        if (s >= 0 && nMatched < 8) matched[nMatched++] = &cand;
    }
    if (!cached && best && visited.empty() && nMatched > 1) throwIfAmbiguous(c, best, matched, nMatched, as);
    if (!cached && best && bestScore >= 0 && wherePattern != UINT32_MAX)
        dispatchCacheRecord(c, wherePattern, best, cacheHit);
    else if (!cached && best && bestScore >= 0 && visited.empty() && c.ci().dispatchCacheable != 0)
        dispatchCacheStore(c, &self, as, best);
    if (!best || bestScore < 0) {
        if (!visited.empty()) {                     // ran past the last same-class candidate
            if (ch.hasParent()) return ch.callParent(as);   // defer up the inheritance tree
            // a user `multi method new` joins Mu's own candidates: past
            // the last of them, callwith(|%rest) builds the object
            if (c.ci().name == "new") return methodCall(self, "new", as, nullptr, /*skipOwn=*/true);
            // …where a PARENT's generated accessor is the next candidate:
            // `multi method config(::?CLASS:D:) { nextsame }` over a
            // parent's `has $.config` (LibXML) reads the attribute
            if (as.empty() && self.t == VT::Object && self.obj() && self.obj()->cls) {
                ClassInfo* oc = self.obj()->cls.get();
                const ClassAttr* ca = nullptr;
                if (oc->parent) ca = oc->parent->findAttr(c.ci().name);
                for (auto& p : oc->extraParents) if (!ca && p && !p->isRole) ca = p->findAttr(c.ci().name);
                if (ca && ca->pub) {
                    auto it = self.obj()->attrs.find(c.ci().name);
                    if (it != self.obj()->attrs.end()) return deproxy(it->second);
                }
            }
            return Value::nil();
        }
        // No same-class candidate fits. In Rakudo a multi method's
        // candidate set spans the MRO, so a PARENT's candidates for the
        // same name are still in play: `class Kid is Base` where only
        // Base declares the `($size = 1)` positional form still answers
        // a bare `.generate` (Statistics::Distributions leans on this).
        {
            bool anyJunction = false;
            for (auto& a : as) if (isJunction(a)) { anyJunction = true; break; }
            if (ch.hasParent() && !anyJunction) {
                // Mark the frame while we walk up it. `class F does R` composes
                // R's candidates into F, so F's group and R's group overlap: the
                // ancestor's dispatcher would find this very frame still on the
                // stack and defer straight back down, forever. Rakudo reports
                // X::Multi::NoMatch here, and now so do we.
                struct Mark {
                    RedispatchCtx* f;
                    explicit Mark(RedispatchCtx* p) : f(p) { if (f) f->chainDeferred = true; }
                    ~Mark() { if (f) f->chainDeferred = false; }
                } mark{ch.parent};
                return ch.callParent(as);
            }
            // …and a dispatcher CALLED DIRECTLY has no chain behind it —
            // `$obj.&m()` with `&m = Kid.^find_method('foo')`, which is how
            // Cro::RPC::JSON calls an actor's method — so it asks the
            // parent of the class it belongs to, whose candidates are
            // Kid's too in Rakudo
            if (!ch.hasParent() && !anyJunction && visited.empty()) {
                ClassInfo* k = self.t == VT::Object && self.obj() ? self.obj()->cls.get() : nullptr;
                if (!k && self.t == VT::Type) {
                    auto it = classes_.find(self.s);
                    if (it != classes_.end()) k = it->second.get();
                }
                for (; k; k = k->parent.get()) {
                    auto own = k->methods.find(c.ci().name);
                    if (own == k->methods.end() || own->second.code() != &c) continue;
                    if (Value* up = k->parent ? k->parent->findMethod(c.ci().name) : nullptr)
                        if (up->t == VT::Code && up->code() && up->code() != &c)
                            return invokeMethod(*up, self, as, rwArgs);
                    break;
                }
            }
        }
        // …and Mu's `new(*%attrinit)` is one of `new`'s candidates: a
        // samewith whose arguments no user candidate takes builds the
        // object (Dan's Series re-enters `new` with a Hash index)
        // (…unless the class wrote its own `proto method new`, which
        // REPLACES Mu's: then nothing matching is X::Multi::NoMatch)
        if (c.ci().name == "new" && self.t == VT::Type) {
            bool allNamed = true, ownProto = false;
            for (auto& a : as) if (!(a.t == VT::Pair && a.namedArg)) { allNamed = false; break; }
            for (auto& pc : c.cold().candidates)
                if (pc.code() && (pc.code()->ci().isProto || pc.code()->ci().isProtoBody)) { ownProto = true; break; }
            if (allNamed && !ownProto) return methodCall(self, "new", as, nullptr, /*skipOwn=*/true);
        }
        // no candidate takes the Junction itself — autothread over it
        for (size_t ai = 0; ai < as.size(); ai++) {
            if (!isJunction(as[ai])) continue;
            Value out = Value::array(); out.setEnumName(as[ai].enumName());
            for (auto& e : *as[ai].arr()) {
                ValueList a2 = as; a2[ai] = e;
                out.arr()->push_back(invokeMethod(codeVal, self, a2, rwArgs));
            }
            return out;
        }
        // A multi METHOD whose candidates all decline still has the
        // BUILTIN behind it — `multi method gist(::?CLASS:D:)` on a TYPE
        // OBJECT falls back to Mu's gist ('(TypeName)'), exactly as a
        // user ACCEPTS falls back to Mu.ACCEPTS. Only for names the
        // dispatcher below can actually answer; anything else keeps the
        // honest X::Multi::NoMatch.
        if (self.t == VT::Type) {
            // Mu's own answers for a type object, computed without
            // re-entering dispatch (which would find the same multi)
            std::string shortName = self.s.copyText();
            size_t colons = shortName.rfind("::");
            if (colons != std::string::npos) shortName = shortName.substr(colons + 2);
            if (c.ci().name == "gist" || c.ci().name == "raku" || c.ci().name == "perl")
                return Value::str("(" + shortName + ")");
            if (c.ci().name == "Str") return Value::str("");
            if (c.ci().name == "Bool") return Value::boolean(false);
        }
        // …and an INSTANCE meets Any's own candidates: `.gist` when no
        // user `gist` takes no arguments, and AT-POS on a one-item
        // "list" — itself at 0, an X::OutOfRange Failure past it
        if (self.t == VT::Object) {
            size_t npos = 0;
            for (auto& a : as) if (!isNamedArg(a)) npos++;
            if (c.ci().name == "gist" && npos == 0) return Value::str(gistOf(self, /*skipUser=*/true));
            if (c.ci().name == "AT-POS" && npos == 1 && (as[0].t == VT::Int || as[0].t == VT::Bool)) {
                const long long i = as[0].toInt();
                if (i == 0) return self;
                Value f = rakuppNewFailure();
                (*f.hash())["exception"] = makeTypedEx("X::OutOfRange",
                    {{"what", Value::str("Index")}, {"got", as[0]}, {"range", Value::str("0..0")}},
                    "Index out of range. Is: " + std::to_string(i) + ", should be in 0..0");
                (*f.hash())["message"] = Value::str("Index out of range. Is: " + std::to_string(i) +
                                                    ", should be in 0..0");
                return f;
            }
        }
        // …and a PUBLIC ATTRIBUTE's accessor stands behind a multi of
        // its name the same way. Red adds `multi method id(Mu:U:)` for
        // the class-level column expression, which took the name from
        // the `has $.id` accessor; a row's `.id` must still read it.
        // (…but a multi WRITTEN in the class body means no accessor was
        // ever generated: `has $.foo; multi method foo(Str)` leaves
        // `.foo` with no candidate at all)
        bool declaredHere = false;
        if (self.t == VT::Object && self.obj() && self.obj()->cls &&
            self.obj()->cls->decl)
            for (auto& md : self.obj()->cls->decl->methods)
                if (md && md->name == c.ci().name) { declaredHere = true; break; }
        if (!declaredHere && self.t == VT::Object && self.obj() && self.obj()->cls && as.empty()) {
            const std::string* slot = nullptr;
            std::string slotBuf;
            if (self.obj()->cls->findAccessorAttr(c.ci().name, slot, slotBuf)) {
                auto it = self.obj()->attrs.find(*slot);
                if (it != self.obj()->attrs.end()) return deproxy(it->second);
            }
        }
        throwMethodNoMatch(codeVal, self, as);
    }
    visited.push_back(best);
    MultiFrame frame(ch, as);
    RedispatchPush pushed(frame);
    return invokeMethod(*best, self, std::move(as), rwArgs, /*ownFrame=*/true, /*selfBack=*/nullptr,
                        /*skipWrappers=*/false, /*whereVerified=*/true);
}

Value Interpreter::dispatchMultiMethod(const Value& code, const Value& inv, ValueList args, const std::vector<ExprPtr>* rwArgs) {
    const Value codeVal = code, self = inv;   // (the table and the variable they came from may change under the call)
    MultiChain ch{*this, codeVal, &self, rwArgs};
    // Reached through invokeMethodChain (a parent class also defines this
    // method), that frame is on top of the stack now: when our same-class
    // candidates are exhausted, nextsame/callsame defers up the inheritance
    // tree through it instead of returning Nil.
    // …a frame for THIS method: one left on top by the method whose body is
    // running (`method t { ?self }` boolifying through a `multi method Bool`)
    // is not ours, and deferring up it called `t` again on the parent (#269)
    if (!redispatchStack().empty())
        if (RedispatchCtx* top = redispatchStack().back(); top->fromChain && !top->lastcall && !top->chainDeferred &&
            (!top->chainName || *top->chainName == codeVal.code()->ci().name)) {
            ch.parent = top;
        }
    if (const Value* pb = protoBodyOf(*codeVal.code()))
        return callProtoBodyMethod(*pb, self, [&ch](ValueList as) -> Value { return ch.run(std::move(as)); }, std::move(args), rwArgs);
    return multiMethodStep(ch, std::move(args));
}

}  // namespace rakupp
