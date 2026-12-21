// ChainKernel.h — SPEED-PLAN S3a: a chain of `.map` / `.grep` over an integer
// Range, read whole where it stands, run as one loop kernel (IntKernel.cpp)
//
//     my @s = (1 .. 200_000).map(* ** 2).grep(* %% 3);
//     my $e = (1 .. 200_000).grep(* %% 2).map(* + 1).sum;
//
// A `.map` and a `.grep` over a Range each call their block once an element,
// on the walk; a `for` over the same Range with the blocks' work in its body
// runs in an integer kernel, 8–10× cheaper (docs/dev/findings/seal-s0-2026-12-21).
// So such a chain is that loop: each stage's own expression, compiled with its
// argument (`$_`, its parameter, or the `*` of a WhateverCode) bound to the
// slot the stage before left its value in; a `.grep` the test around the rest.
// What the chain gives is pushed onto an Array, or added up for a `.sum`.
//
// Only where nothing could tell: the stages are blocks or WhateverCodes
// written at the call, each one expression of arithmetic and comparisons over
// its argument, literals and variables it only reads; the Range is written
// there too, with ends that are machine integers, finite; and what the chain
// gives is read whole at once — its `.sum`, or the right side of an `@x =`
// (a Seq read lazily stays the chain it is). The kernel answers in machine
// integers or not at all: one that declines or bails leaves the chain to run
// the ordinary way, the Range read again (it is a literal or a variable).
#pragma once

#include "Ast.h"

#include <memory>
#include <string>
#include <vector>

namespace rakupp {

struct ChainStage {
    bool grep = false;
    Expr* expr = nullptr;   // the block's one expression, or the WhateverCode's
    std::string param;      // the name it reads its argument by (`$_`, `$x`); empty for a `*`
};

struct ChainPlan {
    std::vector<ChainStage> stages;     // in the order they run on an element
    Expr* range = nullptr;              // the Range (or `^N`) they run over
    bool sum = false;                   // `.sum` of what they give; else the list of it
    std::unique_ptr<ForStmt> key;       // the loop the kernel is kept on (IntKernel's loopSlot); never run
    // `$__chain_acc += $__chain_v` or `@__chain_res.push($__chain_v)`, where
    // `$__chain_v` is the last stage's slot and the other a variable of a
    // scope the run makes for it
    std::unique_ptr<Program> consumer;
};

// Marks every MethodCall that is the right side of an `@x = …` in `prog`
// (MethodCall::eagerList): a chain there is read whole. Run once before the
// program runs; code EVAL or a module brings is not marked, and its chains
// ending in a `.map` or `.grep` stay chains.
void markEagerChains(Program& prog);

// MethodCall::chainPlan's mark for a call that is no such chain
inline void* noChainPlan() { return reinterpret_cast<void*>(uintptr_t(1)); }

}  // namespace rakupp
