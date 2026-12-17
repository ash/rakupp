#pragma once
#include <algorithm>
#include <cstddef>
#include <utility>
#include <vector>

// The order `.sort` puts its items in, for an order that is dear to ask for: a
// block of the program's, or an operator over Values.
//
// `order` holds indices. `wrong(x, y)` says that item x, which stands before
// item y, has to come after it. Equal items keep their order.
//
// std::stable_sort is the wrong tool here. It starts from insertion-sorted runs
// of up to 128 items, which is quick when a compare is an instruction or two;
// 500 items in no order cost it 16,700 compares where this takes 3,900. And
// the pairs a block is asked about are the program's to see: these are the ones
// Rakudo asks about, in its order (a bottom-up merge of runs of 1, 2, 4, …).
// What the block answers need not be consistent. Any answers give some
// permutation, the one Rakudo gives; std::stable_sort promises nothing then.
template <class Wrong>
void mergeOrder(std::vector<size_t>& order, Wrong&& wrong) {
    const size_t n = order.size();
    if (n < 2) return;
    std::vector<size_t> work(n);
    for (size_t width = 1; width < n; width *= 2) {
        for (size_t l = 0; l < n; l += 2 * width) {
            const size_t mid = std::min(l + width, n), end = std::min(l + 2 * width, n);
            size_t i = l, j = mid, k = l;
            while (i < mid && j < end) {
                if (wrong(order[i], order[j])) work[k++] = order[j++];
                else work[k++] = order[i++];
            }
            while (i < mid) work[k++] = order[i++];
            while (j < end) work[k++] = order[j++];
        }
        std::swap(order, work);
    }
}

// The same for an order no code of the program's is asked for, where a list
// that is in order already costs one pass.
template <class Wrong>
void mergeOrderQuiet(std::vector<size_t>& order, Wrong&& wrong) {
    size_t k = 1;
    while (k < order.size() && !wrong(order[k - 1], order[k])) k++;
    if (k < order.size()) mergeOrder(order, wrong);
}
