// Sorting numbers by their bits: a list of machine Ints, of Nums, or of both is
// put in order by one 64-bit key apiece, with no comparison of two Values.
#pragma once
#include "Value.h"

#include <vector>

namespace rakupp {

// The order `cmp` and `<=>` put `xs` in, as indices into it: `order[k]` is the
// element that comes k-th. Equal elements keep the order they had (`desc` too:
// largest first), and -0e0 equals 0e0. A NaN has no place in the order the
// operators give; with `nanLast` it comes after every number, as `.sort` with no
// arguments has it. False, with `order` untouched, for any other list: a big
// Int, an Int beside a Num that a Num does not hold exactly, a NaN without
// `nanLast`, a Rat, an allomorph, an Instant.
bool sortByNumber(const ValueList& xs, std::vector<size_t>& order, bool desc = false, bool nanLast = false);

} // namespace rakupp
