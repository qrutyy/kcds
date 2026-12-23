/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef _KCDS_DEBRA_H
#define _KCDS_DEBRA_H

#include <linux/atomic.h>
#include <linux/cache.h>
#include <linux/hash.h>
#include <linux/stddef.h>
#include <linux/types.h>

#include "wq/wq.h"
#include "ht_debra.h"
#include "atomic_ops.h"

#define KCDS_DEBRA_NR_EPOCHS 3

/* kcds_debra_global_rec::state: (observed epoch << 1) | ACTIVE */
#define KCDS_DEBRA_ACTIVE	1ULL
#define kcds_debra_state_epoch(s)	((s) >> 1)
#define kcds_debra_state_active(s)	(!!((s) & KCDS_DEBRA_ACTIVE))
#define kcds_debra_state_make(e)		(((u64)(e) << 1) | KCDS_DEBRA_ACTIVE)

/**
 * How many times announcement of other thread must be checked
 * to view announcement of next thread
 */
 #define KCDS_CHECKS_THRESHOLD 10

/**
 * How many scans have to be done to scan advance global epoch
 */
#define KCDS_INCR_THRESHOLD 100

/*
 * Per-participant record that every participant reads when it tries to
 * advance the epoch, and that only its owner writes. A record takes a cache
 * line of its own: two sharing one would have each owner's entry invalidate
 * the other's line.
 */
struct kcds_debra_global_rec {
	u64 epoch;
} ____cacheline_aligned;

struct kcds_debra_limbo {
	struct kcds_ht_cell *head;
	u32 cnt;
};

struct kcds_debra_local_rec {
	struct kcds_debra_limbo limbo[KCDS_DEBRA_NR_EPOCHS];
	/* index of the bag being filled; rotate-and-reclaim moves it on */
	u32 cur_bag_nr;
	/* participants checked for the current epoch, may pass nr_threads */
	unsigned int next_to_check;
	/* cells in all three limbo lists */
	u32 cells_retired;
	/* leave_qstate calls since another announcement was read */
	u32 operations_since_check;
} ____cacheline_aligned;

/* The limbo bags of every participant. */
struct kcds_debra_limbo_state {
	DECLARE_FLEX_ARRAY(struct kcds_debra_local_rec, rec);
};

struct kcds_debra_state {
	/* the global epoch: written rarely, read by every operation */
	atomic64_t epoch ____cacheline_aligned;

	unsigned int nr_threads;
	struct kcds_debra_global_rec *global;

	struct kcds_debra_limbo_state *limbo_map;

	/* the table this state reclaims for */
	struct kcds_ht *ht;
	const struct kcds_ht_cell_ops *ops;
	void *ctx;
};

static inline struct kcds_ht_bucket *ht_bucket(const struct kcds_ht *ht, u64 key)
{
	return &ht->buckets[hash_64(key, ht->bucket_bits)];
}

/**
 * Internals needed for the reclamation based on DEBRA scheme
 */

void kcds_debra_leave_qstate(struct kcds_debra_state *debra, int tid);
void kcds_debra_enter_qstate(struct kcds_debra_state *debra, int tid);

void kcds_debra_retire_range(struct kcds_debra_state *debra, int tid,
		       struct kcds_ht_cell *first, struct kcds_ht_cell *last);

struct kcds_debra_state *kcds_debra_alloc(struct kcds_ht *ht);
void kcds_debra_destroy(struct kcds_debra_state *debra);
int kcds_debra_tid(const struct kcds_ht *ht);
u64 kcds_debra_epoch(const struct kcds_debra_state *debra);
size_t kcds_debra_mem_usage(const struct kcds_debra_state *debra);

#if IS_ENABLED(CONFIG_KUNIT)
void kcds_ht_kunit_cell_reached(struct kcds_ht_cell *cell);
bool kcds_ht_debra_is_active(const struct kcds_ht *ht, unsigned int tid);
u32 kcds_ht_debra_limbo_cnt(const struct kcds_ht *ht, unsigned int tid);
u32 kcds_ht_debra_limbo_total(const struct kcds_ht *ht);
#else
static inline void kcds_ht_kunit_cell_reached(struct kcds_ht_cell *cell) { }
#endif

#endif
