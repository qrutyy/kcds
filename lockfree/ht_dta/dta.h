#ifndef _KCDS_DTA_H
#define _KCDS_DTA_H

/*
 * Internals shared by the reclamation (dta.c) and the table (ht_dta.c), which
 * reach into each other's lists and records. Not for users of the table: see
 * ht_dta.h.
 */

#include <linux/atomic.h>
#include <linux/build_bug.h>
#include <linux/hash.h>
#include <linux/stddef.h>
#include <linux/types.h>

#include "ht_dta.h"
#include "wq/wq.h"

#define KCDS_DTA_ANCHOR_THRESHOLD	5	/* drop an anchor every N live cells */

/*
 * Cells worth keeping per participant for node_copy(), out of reach of
 * ordinary inserts: enough for a range of a stalled participant that nothing
 * was inserted into. They are a fast path, not a bound.
 *
 * Recovery copies the live cells of the range it freezes, and freezing cannot
 * be undone, so a recovery that cannot copy cannot finish -- and until it
 * does, the participant it answers keeps the reclamation bounds of the whole
 * table where they are. No number of cells covers every range: besides the
 * anchor and the KCDS_DTA_ANCHOR_THRESHOLD cells older than the stalled
 * operation, it holds every cell inserted into it while that operation
 * stalled. Nor do the cells a recovery has spent come back before it is over:
 * the originals it replaced are what the stalled participant may still be
 * standing on. node_copy() must therefore fall back on an allocator the
 * table cannot fill up once the cells kept for it are gone, and may fail only
 * when that allocator does; a recovery it failed is tried again later.
 */
#define KCDS_DTA_SPARE_CELLS		(2 * KCDS_DTA_ANCHOR_THRESHOLD)

/*
 * Cells one pass of a recovery copies at most. A wider range is replaced a
 * pass at a time, and so is one whose copies node_copy() could not serve in
 * full, so that no range is too wide to recover.
 *
 * It bounds the copies of a pass, not its walks: every pass still walks the
 * whole range left frozen, and the bucket up to it, so replacing a range of N
 * cells walks about N * N / (2 * KCDS_DTA_SPARE_LIMIT) of them. A pass that
 * resumes where the last one stopped is a follow-up.
 */
#define KCDS_DTA_SPARE_LIMIT		(4 * KCDS_DTA_SPARE_CELLS)

#define KCDS_DTA_RETIRE_THRESHOLD	3	/* scan the buffer after N retires */
#define KCDS_DTA_RECLAIM_BUDGET		32	/* cells examined by one scan */
#define KCDS_DTA_RECOVERY_THRESHOLD	256	/* suspect a thread after N blocked scans */
/*
 * ... and only once it has held the same timestamp for this long. [DtA]
 * assumes recovery answers a thread failure, "typically very uncommon in real
 * systems"; a scan count alone also fires for a worker that was merely
 * preempted, and every recovery costs a restarted operation and cells that
 * stay out of reach until the recovery is over.
 */
#define KCDS_DTA_RECOVERY_DELAY_MS	1000

/*
 * Low two bits of anchor_and_flags ([DtA] 3, Figure 1):
 *   running:   IDLE=0, STUCK=0
 *   idle:      IDLE=1, STUCK=0
 *   stuck:     IDLE=0, STUCK=1  (suspected by another thread)
 *   recovered: IDLE=1, STUCK=1
 */
#define KCDS_DTA_STUCK_BIT	1ULL
#define KCDS_DTA_IDLE_BIT	2ULL
#define KCDS_DTA_FLAGS_MASK	(KCDS_DTA_IDLE_BIT | KCDS_DTA_STUCK_BIT)

#define kcds_dta_af_ptr(af)	((struct kcds_ht_cell *)((af) & ~KCDS_DTA_FLAGS_MASK))
#define kcds_dta_af_is_idle(af)	(!!((af) & KCDS_DTA_IDLE_BIT))
#define kcds_dta_af_is_stuck(af)	(!!((af) & KCDS_DTA_STUCK_BIT))
#define kcds_dta_af_is_suspected(af)	(!kcds_dta_af_is_idle(af) && kcds_dta_af_is_stuck(af))
#define kcds_dta_af_is_recovered(af)	(kcds_dta_af_is_idle(af) && kcds_dta_af_is_stuck(af))
#define kcds_dta_af_make(ptr, idle, stuck)				\
	((u64)(ptr) | ((idle) ? KCDS_DTA_IDLE_BIT : 0ULL)		\
		    | ((stuck) ? KCDS_DTA_STUCK_BIT : 0ULL))

/*
 * Tags in kcds_ht_cell::next: 0x1 marks the cell deleted (Harris), 0x2
 * marks it frozen ([DtA] 4.2). Both must be stripped before dereferencing.
 */
#define kcds_ht_freeze_node(x)	((struct kcds_ht_cell *)((uintptr_t)(x) | 0x2UL))
#define kcds_ht_is_frozen(x)	(!!((uintptr_t)(x) & 0x2UL))
#define kcds_ht_strip_all(x)	((struct kcds_ht_cell *)((uintptr_t)(x) & ~0x3UL))

#define KCDS_DTA_REC_ALIGN 64

/*
 * Per-thread global record ([DtA] Listing 1): readable and CAS-able by every
 * thread. timestamp and anchor_and_flags form the double-width CAS target.
 *
 * Every operation CASes its own record several times and reads everyone
 * else's, so a record takes a cache line of its own: two records sharing one
 * would have each owner's CASes invalidate the other's line.
 */
struct kcds_dta_global_rec {
	u64 timestamp;
	u64 anchor_and_flags;
	u64 low_timestamp;
} __aligned(KCDS_DTA_REC_ALIGN);

static_assert(offsetof(struct kcds_dta_global_rec, timestamp) == 0);
static_assert(offsetof(struct kcds_dta_global_rec, anchor_and_flags) == 8);
static_assert(sizeof(struct kcds_dta_global_rec) == KCDS_DTA_REC_ALIGN);
/* dta_dwcas() lays the pair out as a little-endian u128 */
static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__);

/*
 * Per-thread local record ([DtA] Listing 1): private to its owner.
 *
 * The retire buffer is a queue: cells are appended at the tail and examined
 * from the head, so one bounded pass always looks at the oldest retirements,
 * the ones whose timestamps are most likely to have come into range. Cells a
 * stuck or recovered thread may still reach wait in |frozen_head| instead of
 * being rescanned on every pass, and rejoin the queue once no thread is.
 */
struct kcds_dta_local_rec {
	struct kcds_ht_cell *retire_head, *retire_tail;
	struct kcds_ht_cell *frozen_head, *frozen_tail;
	u32 retire_cnt;
	u32 frozen_cnt;
	u64 min_timestamp;
	unsigned long min_timestamp_at;
	u32 min_timestamp_tid;
	u32 min_timestamp_cnt;
	/* where kcds_dta_help_recovery() looks for a suspected participant first */
	u32 help_next;
	/* |reclaim_ctx| is queued on this participant's worker */
	atomic_t reclaim_queued;
	/*
	 * A reclamation of this buffer, asked for by a participant that ran
	 * out of cells: the buffer is its owner's alone, so the scan runs on
	 * the owner's worker, between two of its operations.
	 */
	struct kcds_shard_wq_work reclaim_ctx;
};

/* The local records and the state they belong to, which a reclaim request needs. */
struct kcds_dta_local_block {
	struct kcds_dta_state *dta;
	struct kcds_dta_local_rec rec[];
};

struct kcds_dta_state {
	unsigned int nr_threads;
	struct kcds_dta_global_rec *global;
	struct kcds_dta_local_rec *local;

	/*
	 * [DtA] 4.5: a retire timestamp computed concurrently with a thread
	 * being marked stuck or recovered may exceed the recovery timestamp.
	 * Recoveries bracket those transitions so a retire can detect them.
	 */
	atomic_t recovery_active;
	atomic64_t recovery_seq;

	/* completed recoveries, a diagnostic: every one costs a restart */
	atomic64_t recovery_cnt;

	/* reclaim requests queued and not run yet; kcds_ht_free() waits for them */
	atomic_t reclaim_pending;

#if IS_ENABLED(CONFIG_KUNIT)
	/* passes given up on a range frozen for another participant */
	atomic64_t recovery_aborts;
	/* cells the walks of recoveries have stepped on */
	atomic64_t recovery_walked;
#endif

	/* the table this state reclaims for: its buckets and its entry count */
	struct kcds_ht *ht;
	/* the table's tail sentinel, compared against on every step of a walk */
	struct kcds_ht_cell *tail;
	const struct kcds_ht_cell_ops *ops;
	void *ctx;
};

static inline struct kcds_ht_bucket *ht_bucket(const struct kcds_ht *ht, u64 key)
{
	return &ht->buckets[hash_64(key, ht->bucket_bits)];
}

/* dta.c */
u64 kcds_dta_calc_max_ts(const struct kcds_dta_state *dta);
void kcds_dta_begin_op(struct kcds_dta_state *dta, int tid, struct kcds_ht_cell *anchor);
bool kcds_dta_set_anchor(struct kcds_dta_state *dta, int tid, struct kcds_ht_cell *new_anchor);
void kcds_dta_retire_span(struct kcds_dta_state *dta, int tid,
		     struct kcds_ht_cell *first, struct kcds_ht_cell *last);
void kcds_dta_help_recovery(struct kcds_dta_state *dta, int my_tid);
void kcds_dta_request_reclaim(struct kcds_dta_state *dta, int my_tid);
struct kcds_dta_state *kcds_dta_alloc(struct kcds_ht *ht);
void kcds_dta_free(struct kcds_dta_state *dta, bool own_request);
int kcds_ht_tid(const struct kcds_ht *ht);
u32 kcds_ht_op_end(struct kcds_ht *ht, int tid, bool no_cell);
/* both: a walk has stepped onto |cell| */
void kcds_ht_cell_reached(struct kcds_ht_cell *cell);

#endif /* _KCDS_DTA_H */
