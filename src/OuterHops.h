#pragma once
#include "Ast.h"

// `OUTER::` counts scopes, and the parser builds some statements out of more
// scopes, or fewer, than Raku gives them. `EXPR for LIST` runs EXPR where the
// statement stands, where Raku has a scope around it that holds `$_`;
// `(EXPR with X)` is a `do` around a block, where Raku has no scope at all.
// These functions correct the count of the lookups inside, as the parser
// builds the statement.
namespace rakupp::outerhops {

// Set where the parser makes such a lookup. Until then a tree has none, and
// the functions below return at once.
extern thread_local bool seen;

// `EXPR for LIST` as a statement, with its body in place.
void forModifier(ForStmt& fs);

// A `do` block the parser put around ONE statement. `bodyToo`: it made that
// statement's block as well, from an expression that has none in Raku.
void doWrapper(BlockExpr& be, bool bodyToo = false);

} // namespace rakupp::outerhops
