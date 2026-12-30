// CoreLanes.h — the built-in methods answered without the method chain (CoreLanes.cpp)
#pragma once
#include "Interpreter.h"

namespace rakupp {

enum CoreLane : unsigned char {
    CL_None,
    CL_Contains, CL_StartsWith, CL_EndsWith, CL_Index, CL_Split,     // a Str's, of one Str
    CL_Substr,                                                       // …of one or two Ints
    CL_Trim, CL_TrimLeading, CL_TrimTrailing, CL_Words, CL_Lines,    // a Str's
    CL_Num, CL_Chars, CL_Int, CL_Numeric,                            // a Str's or a number's
    CL_Sqrt, CL_Floor, CL_Ceiling, CL_Round,                         // a number's
    CL_Elems, CL_End, CL_Sum, CL_Min, CL_Max, CL_Join,               // an Array's or a List's
    CL_Shift, CL_Pop, CL_Head, CL_Tail, CL_First,                    // …handing out an element
    CL_Push, CL_Append, CL_Unshift, CL_Prepend,                      // an Array's, of one value
    CL_Keys, CL_Kv, CL_Pairs,                                        // a Hash's (and an Array's .keys)
};

// The lane of a name called with that many arguments, or 0. By the first
// letter, then the whole name: every method call that reaches methodCallEntry
// unanswered asks this, and most names are none of these.
inline unsigned coreLaneOf(const std::string& m, size_t nargs) {
    if (nargs > 2 || m.size() < 2) return CL_None;
    if (nargs == 2) return m[0] == 's' && opEq(m, "substr") ? CL_Substr : CL_None;
    if (nargs)
        switch (m[0]) {
            case 'a': return opEq(m, "append") ? CL_Append : CL_None;
            case 'c': return opEq(m, "contains") ? CL_Contains : CL_None;
            case 'e': return opEq(m, "ends-with") ? CL_EndsWith : CL_None;
            case 'i': return opEq(m, "index") ? CL_Index : CL_None;
            case 'j': return opEq(m, "join") ? CL_Join : CL_None;
            case 'p': return opEq(m, "push") ? CL_Push : opEq(m, "prepend") ? CL_Prepend : CL_None;
            case 's': return opEq(m, "split") ? CL_Split : opEq(m, "substr") ? CL_Substr : opEq(m, "starts-with") ? CL_StartsWith : CL_None;
            case 'u': return opEq(m, "unshift") ? CL_Unshift : CL_None;
            default: return CL_None;
        }
    switch (m[0]) {
        case 'c': return opEq(m, "chars") ? CL_Chars : opEq(m, "ceiling") ? CL_Ceiling : CL_None;
        case 'e': return opEq(m, "end") ? CL_End : opEq(m, "elems") ? CL_Elems : CL_None;
        case 'f': return opEq(m, "first") ? CL_First : opEq(m, "floor") ? CL_Floor : CL_None;
        case 'h': return opEq(m, "head") ? CL_Head : CL_None;
        case 'I': return opEq(m, "Int") ? CL_Int : CL_None;
        case 'j': return opEq(m, "join") ? CL_Join : CL_None;
        case 'k': return opEq(m, "keys") ? CL_Keys : opEq(m, "kv") ? CL_Kv : CL_None;
        case 'l': return opEq(m, "lines") ? CL_Lines : CL_None;
        case 'm': return opEq(m, "max") ? CL_Max : opEq(m, "min") ? CL_Min : CL_None;
        case 'N': return opEq(m, "Num") ? CL_Num : opEq(m, "Numeric") ? CL_Numeric : CL_None;
        case 'p': return opEq(m, "pop") ? CL_Pop : opEq(m, "pairs") ? CL_Pairs : CL_None;
        case 'r': return opEq(m, "round") ? CL_Round : CL_None;
        case 's': return opEq(m, "sum") ? CL_Sum : opEq(m, "sqrt") ? CL_Sqrt : opEq(m, "shift") ? CL_Shift : CL_None;
        case 't': return opEq(m, "tail") ? CL_Tail : opEq(m, "trim") ? CL_Trim : opEq(m, "trim-leading") ? CL_TrimLeading
                       : opEq(m, "trim-trailing") ? CL_TrimTrailing : CL_None;
        case 'w': return opEq(m, "words") ? CL_Words : CL_None;
        default: return CL_None;
    }
}

// What the lanes and the general arms both run (CoreLanes.cpp, MethodCallPart3.cpp, MethodCallTail.cpp):
// the bytes of `s` left when Unicode White_Space is trimmed from either end…
void trimBounds(std::string_view s, bool lead, bool trail, size_t& a, size_t& b);
// …its words, at most `limit` of them (-1: all), and its lines by every logical newline…
void strWords(std::string_view s, long long limit, ValueList& out);
void strLines(const std::string& s, bool chomp, long long limit, ValueList& out);
// …and a `.sum`, `.min`, `.max`, `[+]` or `[*]` ('s', '<', '>', '+', '*') of
// a list whose elements are all plain Ints or all plain Nums (nullopt of any other)
std::optional<Value> numericFold(const Value& list, char how, bool reduction = false);
// Whether a lazy list has been read to its end: its elements are then all there (MethodCallTail.cpp)
bool lazyReadOut(const Value& lst);

}  // namespace rakupp
