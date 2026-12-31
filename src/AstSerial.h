#pragma once
#include "Ast.h"
#include <string>

namespace rakupp {

// Binary (de)serialization of a parsed Program — the basis of the precompiled
// module cache. The tree that comes back is the tree the parser built: every
// field round-trips, including `line` and `label`, which diagnostics depend on.
//
// The mutable per-node CACHES (Binary::simpleOp/specialArm/fastShape/litVal/typedTree,
// Unary::evalPath, Param::whereStatic/whereCode, Index::fastShape/litIdx, NumLit::cacheN/cacheD, Block::hoistNeed, BlockExpr::hoistNeed,
// StrLit::nfcDone) are deliberately not stored. Each has an "undecided"
// sentinel and is rebuilt lazily on first evaluation, so a loaded tree behaves
// identically to a freshly parsed one — it just has not warmed up yet.
//
// Both directions are driven by ONE visitor per node type (see AstSerial.cpp),
// so a field cannot be written but not read, which is the failure mode that
// makes a format like this quietly wrong instead of loudly broken.

// Bumped whenever the encoding or the AST changes shape. A cache entry carrying
// a different version is ignored, never reinterpreted.
inline constexpr uint32_t kAstSerialVersion = 68; // v68: WhateverExpr.src; v67: VarDeclInfo.declInCode; v66: StrLit.numWord; v65: UseStmt.isRequire, .isImport (an embedded module's `require` read back as `use`, #310); v64: MethodCall.lazyTail gone (every map is lazy); v63: SubDecl.precTraits; v62: Node.blockPart, in the line varint; v61: SubDecl.hiddenBt; v60: VarDeclInfo.readSmiley, .readWhereOwn; v59: VarDeclInfo.declSmiley, .declCoerceFrom, .stateInParens, .declMyConstant, .declStubType, .declBare; v58: VarDeclInfo.declHasWhere, .declWhereOwn; v57: SubsetDecl.traits with Expr.inParens (the two v56s of parallel branches, merged); v56: Expr.inParens, in the line varint — or SubsetDecl.traits; v55: MethodCall.allMode, .lazyTail, the curryClosed of Binary, MethodCall and WhateverExpr, the fatalExempt of Call and MethodCall; v54: EnumDecl.isMy, EnumDecl.ofType; v53: VarExpr.bareParam; v52: Param.typeIsSetting; v51: the exportTags of a variable, class, enum and subset; v50: SubsetDecl.isExport; v49: VarExpr.lexResolved, VarDeclInfo.readType; v48: SymbolicRef.globalStash with Binary/Assign.uniSpelled (the two v47s of parallel branches, merged); v47: Binary.uniSpelled, Assign.uniSpelled — or SymbolicRef.globalStash; v46: the declarator pod (.WHY) of attributes and enums, and every #= podTrail; v45: UseStmt.authReq; v44: SubDecl.pkgOfExport; v43: StrLit.wordQuote; v42: BlockExpr.userTraits; v41: BlockExpr.isSubmethodTerm; v40: ClassDecl.isExport; v39: VarExpr.nativeNumRead; v38: VarExpr.nativeStrRead, VarExpr.nativeIntRead; v37: Param.typeMayBeUndeclared; v36: SubDecl.isNodal; v35: NameTerm.pkgSelf; v34: AttrDecl.coerceFrom; v33: SubDecl.deprecated(+With); v32: AttrDecl.doesRoles; v31: Param.typeShown, SubsetDecl.isMy; v30: ForStmt.hyper; v29: AttrDecl.twigilWritten; v28: BlockExpr.phaser; v27: Binary.parenned; v26: GivenStmt.elseOuterTopic (with … elsif sees the outer $_); v25: ClassDecl.bracedBody
// v24: GrammarRuleDecl.lits — literal-value multi rules
// and `is raw` on a plain-name loop parameter, which decide whether a write to
// it is refused and with which message; the plain-name path kept only the name,
// so a cached loop came back with every parameter looking untraited
// v22: Param.captureName — a signature TYPE CAPTURE
// (`::T $x`) keeps its name apart from `type`, which a following constraint
// overwrites (`::T Red::Model:U \type`); without it a cached module's capture
// bound nothing and the body's `T` was undeclared
// v21: BlockExpr.retRw and SubDecl.handles — `sub (…) is rw` as a TERM and
// `method m handles <…>`; both are parser-consumed traits that live nowhere else,
// so a cached module came back without them (the same hole SubDecl.retRw had)
// v20: ClassDecl.isModuleDecl — `module` and `package` answer different metaobjects, and a cached unit that lost the distinction reported the wrong one (the same staleness hole `usesRakuAst` had at P0)

struct AstSerialError { std::string msg; };

// Serialize `prog` into a self-describing byte string (header included).
// `stripLines` writes 0 wherever a node's line would go, so two programs that
// differ ONLY in layout serialize identically. That is FMT-PLAN's semantic
// gate: format, re-parse, compare blobs. The precomp cache leaves it off — it
// wants the real lines, which backtraces read.
std::string serializeAst(const Program& prog, bool stripLines = false);

// Rebuild a Program. Throws AstSerialError if the header does not match this
// build, or the payload is truncated/corrupt — callers treat that as a cache
// miss and parse the source instead.
void deserializeAst(const std::string& blob, Program& out);

// A walk over every node of a tree, driven by the SAME per-node field lists
// the cache is written from: a field that is saved is walked, so a walker
// cannot fall behind Ast.h the way a hand-written one does. `expr` is called
// before a node's children and `exprDone` after them, `stmt` and `stmtDone`
// likewise, and `str` receives every string field of whichever node is open.
// A visitor may change the fields and the children of the node it is handed
// (RatNum.cpp rewrites a division's right operand); it must not replace the
// node itself, which a shared owner may hold.
struct AstVisitor {
    virtual ~AstVisitor() = default;
    virtual void expr(Expr&) {}
    virtual void exprDone(Expr&) {}
    virtual void stmt(Stmt&) {}
    virtual void stmtDone(Stmt&) {}
    virtual void str(const std::string&) {}
};
void walkAst(Program& prog, AstVisitor& v);

} // namespace rakupp
