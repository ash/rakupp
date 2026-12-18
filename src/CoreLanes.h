// CoreLanes.h — the built-in methods answered without the method chain (CoreLanes.cpp)
#pragma once
#include "Interpreter.h"

namespace rakupp {

enum CoreLane : unsigned char {
    CL_None,
    CL_Contains, CL_StartsWith, CL_EndsWith, CL_Index, CL_Split,   // a Str's, of one Str
    CL_Num, CL_Chars,                                              // a Str's
    CL_Elems, CL_End, CL_Shift, CL_Pop,                            // an Array's
    CL_Keys,                                                       // a Hash's
};

// The lane of a name called with that many arguments, or 0. By the first
// letter, then the whole name: every method call that reaches methodCallEntry
// unanswered asks this, and most names are none of these.
inline unsigned coreLaneOf(const std::string& m, size_t nargs) {
    if (nargs > 1 || m.size() < 3) return CL_None;
    switch (m[0]) {
        case 'c': return nargs ? (opEq(m, "contains") ? CL_Contains : CL_None) : opEq(m, "chars") ? CL_Chars : CL_None;
        case 'e': return nargs ? (opEq(m, "ends-with") ? CL_EndsWith : CL_None) : opEq(m, "end") ? CL_End : opEq(m, "elems") ? CL_Elems : CL_None;
        case 'i': return nargs && opEq(m, "index") ? CL_Index : CL_None;
        case 'k': return !nargs && opEq(m, "keys") ? CL_Keys : CL_None;
        case 'N': return !nargs && opEq(m, "Num") ? CL_Num : CL_None;
        case 'p': return !nargs && opEq(m, "pop") ? CL_Pop : CL_None;
        case 's': return nargs ? (opEq(m, "split") ? CL_Split : opEq(m, "starts-with") ? CL_StartsWith : CL_None)
                               : opEq(m, "shift") ? CL_Shift : CL_None;
        default: return CL_None;
    }
}

}  // namespace rakupp
