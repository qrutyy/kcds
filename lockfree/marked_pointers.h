/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef MARKED_POINTERS_H
#define MARKED_POINTERS_H

// TAGS SPECIFIC

#define KCDS_TAG_VALUE(v, tag) ((v) | tag)
#define KCDS_IS_TAGGED(v, tag) ((v) & tag)

// removes the tag from the pointer
#define KCDS_STRIP_TAG(v, tag) (((size_t)v) & ~tag)

// marks the node by switching the last bit to 1 and vice versa
#define KCDS_MARK_NODE(x) KCDS_TAG_VALUE((size_t)(x), 0x1)
// returns bool* if pointer is marked
#define KCDS_HAS_MARK(x) (KCDS_IS_TAGGED(((size_t)x), 0x1) == 0x1)

#endif
