#pragma once
// Pristine.h — how a shortcut says "nothing user-defined can answer instead".
//
// A shortcut answers ahead of the general code and must give the answer that
// code would give. User code can change the general answer through a few
// CHANNELS. Each one that is global to the program is a bit here, armed the
// first time the program uses it and never cleared.
//
// A shortcut asks pristine(): every channel is clear. One that has a reason to
// ignore a channel asks pristineBut(…) with a waiver named below, so the
// reason is on the line. A new channel is added to All and reaches every
// shortcut that did not waive it. (docs/dev/FIXING.md, "A shortcut is a fix
// too"; the audit that counted the hand-written guards is
// docs/dev/findings/LOCAL-FIXES-2026-11-27.md.)
//
// What is NOT here, because it is not global:
//   - the value's own tags (an enum, an allomorph, a native width, a cold
//     block): rtQueryPlain, rtElemsPlain and rtPushPlainTarget in Interpreter.h;
//   - a user class, subset, alias or package named like the core type:
//     Interpreter::coreNameTaken;
//   - a user operator: the per-spelling filters lexShadowPossible and
//     boundInfixPossible, which stay per spelling so that one program's
//     `infix:<tops>` does not slow every `+`.
#include <atomic>
#include <cstdint>

namespace rakupp {

namespace Touch {
enum : uint32_t {
    Ext  = 1,   // a built-in type has a method added or wrapped: augment, ^add_method, ^find_method(…).wrap
    Hows = 2,   // a user metaobject exists
    Race = 4,   // the race detector is on: every container read and write is reported
    All  = Ext | Hows | Race,
    // Not a channel, and not in All: a class was declared under a core type's
    // name, so asking the class table about such a name is worth the lookup.
    // (A filter for call-site tests only; coreNameTaken itself always asks.)
    CoreName = 8,
    // The waivers, and the claim each one makes about the shortcut:
    PlainValue = Hows,   // its invocant is a plain core value, which no user metaobject serves
    Reports    = Race,   // it reports its own reads and writes to the detector, or touches no container
};
}

extern std::atomic<uint32_t> g_userTouched;   // (Interpreter.cpp)

inline void touch(uint32_t channels) {
    if ((g_userTouched.load(std::memory_order_relaxed) & channels) != channels)
        g_userTouched.fetch_or(channels, std::memory_order_relaxed);
}
// Whether any of these channels is armed: for code that is not a shortcut and
// asks about one channel by name.
inline bool touched(uint32_t channels) { return (g_userTouched.load(std::memory_order_relaxed) & channels) != 0; }
inline bool pristineBut(uint32_t waived) { return !touched(Touch::All & ~waived); }
inline bool pristine() { return !touched(Touch::All); }

} // namespace rakupp
