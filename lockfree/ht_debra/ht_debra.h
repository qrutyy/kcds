/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef _KCDS_HT_DEBRA_H
#define _KCDS_HT_DEBRA_H

#include <linux/atomic.h>
#include <linux/limits.h>
#include <linux/types.h>

#include "ht_utils.h"

/**
 * Definitions needed for hashtable with reclamation based on DEBRA
 */

struct kcds_ht;
struct kcds_lf_list;

struct kcds_lf_list_node {
	/* low bit: deleted (Harris) */
	struct kcds_lf_list_node *next;
	/* limbo list link, see ebr_local.c and ebr_global.c */
	struct kcds_lf_list_node *removed_link;
	/* set once when the cell is created, never changed */
	u64 key;
	void *value;
};

typedef struct kcds_lf_list_node *(*kcds_lf_list_node_alloc_op_t)(u64 key, void *ctx);
typedef struct kcds_lf_list_node *(*kcds_lf_list_node_copy_op_t)(struct kcds_lf_list_node *src,
							       void *ctx);
typedef void (*kcds_lf_list_node_dealloc_op_t)(struct kcds_lf_list_node *node, void *ctx);
typedef bool (*kcds_lf_list_value_get_op_t)(struct kcds_lf_list_node *node, void *ctx);
typedef bool (*kcds_lf_list_value_is_dead_op_t)(struct kcds_lf_list_node *node, void *ctx);
typedef void (*kcds_lf_list_value_put_new_op_t)(struct kcds_lf_list_node *node, void *ctx);

struct kcds_lf_list_ops {
	/*
	 * A cell for a new value. Never called with a reserved key: the
	 * sentinels are part of the table and never come from here.
	 *
	 * Retired cells wait in limbo until two epochs have passed. A
	 * participant turned away here advances the epoch as far as it can and
	 * frees what that lets it free: with ht=ebr its own limbo lists only,
	 * and it also asks every other participant with cells in limbo to do
	 * the same, on its own worker; with ht=ebr+ the shared lists, whoever
	 * retired the cells. A bounded pool must carry the entries and the
	 * cells retired during the last two epochs, plus whatever a stalled
	 * participant keeps from reclamation.
	 */
	kcds_lf_list_node_alloc_op_t node_alloc;
	/* Unused by this table: kept so that both tables take the same ops. */
	kcds_lf_list_node_copy_op_t node_copy;
	/*
	 * Gives back a cell; the value is not its to release. A cell of
	 * node_alloc() that an insertion gives back unpublished had its value
	 * made with an initial reference for the caller that never gets it:
	 * with value_put_new, the table drops that reference first.
	 */
	kcds_lf_list_node_dealloc_op_t node_dealloc;
	/*
	 * The value's references: all three, or none when values are not
	 * refcounted. value_get() takes one unless none is left, and a value
	 * that has run out never gets one back; value_is_dead() tells that it
	 * has run out. value_put_new() drops the initial reference of a value
	 * nobody else has seen, the last one it has.
	 */
	kcds_lf_list_value_get_op_t value_get;
	kcds_lf_list_value_is_dead_op_t value_is_dead;
	kcds_lf_list_value_put_new_op_t value_put_new;
};

/*
 * A bucket is its head sentinel and nothing else: the table keeps everything
 * the buckets have in common, the tail sentinel included.
 */
struct kcds_lf_list {
	struct kcds_lf_list_node head;
};

struct kcds_debra_state;

struct kcds_ht {
	/* |bucket_cnt| buckets */
	struct kcds_lf_list *buckets;
	/* where every bucket ends; never linked behind or marked */
	struct kcds_lf_list_node tail;

	const struct kcds_lf_list_ops *ops;
	void *ctx;

	struct kcds_debra_state *debra;

	u64 bucket_cnt;
	u64 bucket_bits;

	atomic64_t entry_cnt;
	u64 max_entry_cnt;
};

/*
 * The cell linked after |cell|, deleted tag stripped. For walking a table no
 * operation runs on any more, such as right before kcds_ht_free().
 */
static inline struct kcds_lf_list_node *kcds_ht_cell_next(const struct kcds_lf_list_node *cell)
{
	return (struct kcds_lf_list_node *)((uintptr_t)READ_ONCE(cell->next) & ~0x1UL);
}

static inline u64 kcds_ht_entry_cnt(const struct kcds_ht *ht)
{
	return atomic64_read(&ht->entry_cnt);
}

static inline bool kcds_ht_is_full(const struct kcds_ht *ht)
{
	return kcds_ht_entry_cnt(ht) >= ht->max_entry_cnt;
}

/* The global epoch, a diagnostic: how far reclamation has got. */
u64 kcds_ht_epoch(const struct kcds_ht *ht);

#endif /* _KCDS_HT_DEBRA_H */
