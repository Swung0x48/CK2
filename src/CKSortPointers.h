#ifndef CKSORTPOINTERS_H
#define CKSORTPOINTERS_H

#include "XUtil.h"

// Ties affect script iteration and behavior scheduling. Use the Win32 CRT
// partition and short sort order independently of the host C library.
template <class T>
void CKSortPointers(T **items, int count, VxSortFunc compare) {
    while (count > 8) {
        const int middle = count / 2;
        if (compare(&items[0], &items[middle]) > 0) XSwap(items[0], items[middle]);
        if (compare(&items[0], &items[count - 1]) > 0) XSwap(items[0], items[count - 1]);
        if (compare(&items[middle], &items[count - 1]) > 0) XSwap(items[middle], items[count - 1]);
        T *pivot = items[middle];
        int left = 1, right = count - 2;
        for (;;) {
            while (left < count && compare(&items[left], &pivot) <= 0) ++left;
            while (right > 0 && compare(&items[right], &pivot) > 0) --right;
            if (left >= right) break;
            XSwap(items[left++], items[right--]);
        }
        // Skip the equal tail and recurse only on the smaller partition.
        int lower = left;
        while (lower && compare(&items[lower - 1], &pivot) == 0) --lower;
        if (lower < count - left) {
            CKSortPointers(items, lower, compare);
            items += left;
            count -= left;
        } else {
            CKSortPointers(items + left, count - left, compare);
            count = lower;
        }
    }
    // Moving the first maximum to the end also permutes equal items.
    while (count > 1) {
        int last = 0;
        for (int i = 1; i < count; ++i)
            if (compare(&items[i], &items[last]) > 0) last = i;
        XSwap(items[last], items[--count]);
    }
}

#endif
