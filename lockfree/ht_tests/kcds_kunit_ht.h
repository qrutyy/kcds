#ifndef _KCDS_KUNIT_HT_H
#define _KCDS_KUNIT_HT_H

#include <kunit/test.h>
#include <linux/atomic.h>
#include <linux/completion.h>
#include <linux/delay.h>
#include <linux/list.h>
#include <linux/preempt.h>
#include <linux/prandom.h>
#include <linux/spinlock.h>
#include <linux/refcount.h>

#include "wq/wq.h"

/*
 * The fixture every kcds_ht implementation is tested with. The tests are
 * compiled against the implementation Kbuild picked (ht=...), which describes
 * itself in its tests/ht_impl_test.h: the headers of the table and of its
 * KUnit hooks, and the KCDS_HT_* switches below.
 *
 * KCDS_HT_IMPL_NAME		"dta", ...: the suites are named after it
 * KCDS_HT_HAS_RECOVERY		the table recovers stalled participants, and
 *				has node_copy(), kcds_ht_insert_node() and
 *				kcds_ht_recovery_cnt() for it
 * KCDS_HT_OPS_NONPREEMPTIBLE	an operation runs with preemption off, hooks
 *				inside it included
 * kcds_ht_test_stall_hook	the hook a traversal calls where a participant
 *				that stalls holds back the most
 * KCDS_HT_IDLE_BUFFERS	(optional) retired cells wait in a buffer per participant
 * KCDS_HT_TEST_QUIET_RECLAIM_OPS	(optional) operations a quiet table needs to give
 *				back what it retired
 * KCDS_HT_TEST_STRESS_RESERVE	cells beyond the pool a roomy stress run gives
 *				node_copy(), and KCDS_HT_TEST_TIGHT_RESERVE a
 *				tight one: 0 without recovery
 */
#include "ht_impl_test.h"

#ifndef KCDS_HT_HAS_RECOVERY
#define KCDS_HT_HAS_RECOVERY 0
#endif
#ifndef KCDS_HT_OPS_NONPREEMPTIBLE
#define KCDS_HT_OPS_NONPREEMPTIBLE 0
#endif

/* operations after which cells retired by a quiet table have been given back */
#ifndef KCDS_HT_TEST_QUIET_RECLAIM_OPS
#define KCDS_HT_TEST_QUIET_RECLAIM_OPS 8
#endif

/*
 * Cells a participant retires wait in a buffer of its own, which another one
 * must ask it to empty if it goes idle; 0 when the table keeps them in common.
 */
#ifndef KCDS_HT_IDLE_BUFFERS
#define KCDS_HT_IDLE_BUFFERS 1
#endif

/*
 * The table reclaims for an operation that ran out of cells, and for a
 * participant that went idle; 0 when it only ever reclaims its own retired
 * cells, from its own operations.
 */
#ifndef KCDS_HT_RECLAIM_ON_DEMAND
#define KCDS_HT_RECLAIM_ON_DEMAND 1
#endif

/* cells a roomy stress run may allocate per job */
#ifndef KCDS_HT_TEST_POOL_PER_JOB
#define KCDS_HT_TEST_POOL_PER_JOB 256
#endif

#define KCDS_HT_TEST_WAIT_MS 60000
#define KCDS_HT_TEST_WQ_CNT 2

/* Chains of the values each key stands for. */
#define KCDS_HT_TEST_KEY_BITS 6
/* keys of the one bucket the stress cases share */
#define KCDS_HT_TEST_STALL_KEYS 24

struct kcds_ht_test_ctx;
struct kcds_ht_test_job;

/*
 * A stub of a hook inside an operation runs with preemption off when the whole
 * operation does. A test that parks a participant there lets it sleep all the
 * same: it stays in its operation, which is all the table can tell of a
 * participant that waits for its CPU.
 */
static inline void kcds_ht_test_op_wait(struct completion *done)
{
	if (KCDS_HT_OPS_NONPREEMPTIBLE)
		preempt_enable();
	wait_for_completion(done);
	if (KCDS_HT_OPS_NONPREEMPTIBLE)
		preempt_disable();
}

static inline void kcds_ht_test_op_msleep(unsigned int ms)
{
	if (KCDS_HT_OPS_NONPREEMPTIBLE)
		preempt_enable();
	msleep(ms);
	if (KCDS_HT_OPS_NONPREEMPTIBLE)
		preempt_disable();
}

typedef void (*kcds_ht_test_job_fn_t)(struct kcds_ht_test_job *job);
#if KCDS_HT_HAS_RECOVERY
typedef bool (*kcds_ht_test_until_fn_t)(struct kcds_ht_test_ctx *ctx);
#endif

struct kcds_ht_test_value {
	refcount_t ref;
	/*
	 * Cells of the index that point at this value. A table that recycles a
	 * cell behind the ops that made it, or that gives a cell a value of its
	 * own accord, cannot keep this count straight -- and a consumer that
	 * ties anything to the last cell of a value depends on it.
	 */
	atomic_t cell_cnt;
	u64 key;
	struct list_head link;
	/* in the chain of its key while it may still be live, once published */
	struct list_head key_link;
};

struct kcds_ht_test_ctx {
	struct kunit *test;
	struct kcds_shard_wq *wq[KCDS_HT_TEST_WQ_CNT];
	unsigned int worker_cnt;	/* per wq */
	struct kcds_ht *ht;

	atomic_t nodes_live;
	atomic_t nodes_freed;
	/* ops calls about a sentinel, which are the table's own: always 0 */
	atomic_t sentinel_calls;
	int nodes_max;
#if KCDS_HT_HAS_RECOVERY
	/* cells node_copy() may take on top of the pool, as a real consumer keeps */
	int recovery_max;
	atomic_t copy_blocked;
	/* when nonzero, node_copy() is refused only for keys up to this one */
	u64 copy_block_max;
	/*
	 * node_copy() falls back on memory outside the pool once the pool and
	 * its reserve are gone, as a real consumer must: see
	 * KCDS_DTA_SPARE_CELLS. Cells taken that way are counted apart.
	 */
	bool copy_fallback;
	atomic_t fallback_live;
	atomic_t fallback_cnt;
#endif

	spinlock_t values_lock;	/* protects values, live_by_key */
	struct list_head values;
	struct list_head live_by_key[1 << KCDS_HT_TEST_KEY_BITS];
	/*
	 * Values that lost their last cell while still referenced: whatever a
	 * consumer ties to the last cell of a value -- kcds_de_table releases
	 * the entry there -- would have gone from under its holders. Counted
	 * until the table itself is freed, which drops the cells of every
	 * entry still in it.
	 */
	atomic_t released_held;
	bool tearing_down;
	/* the table runs on g_kcds_ht_test_ops_norefs: values are not refcounted */
	bool norefs;

	/* stalled-participant scenario */
	atomic_t park_armed;
	atomic_t park_in_alloc;
	struct completion parked;
	struct completion release;
	u64 park_key;

	/*
	 * The cell a parked traversal stands on, and whether the table has given
	 * it back while the traversal still was to read it.
	 */
	struct kcds_lf_list_node *held_cell;
	bool held_cell_freed;

	/*
	 * Cells the table gave back are kept, marked, until the test is over:
	 * no walk may reach one again, nor any op be asked about one, and the
	 * memory staying valid lets the test count it instead of crashing on it.
	 */
	spinlock_t quarantine_lock;	/* protects quarantine, reusable */
	struct list_head quarantine;
	atomic_t touched_freed;
	/*
	 * Cells given back go to |reusable| instead, and node_alloc() (and
	 * node_copy()) hand them out again with new contents: a walk that still
	 * holds an old address finds another key, value and next pointer there.
	 */
	bool reuse;
	struct list_head reusable;
	atomic_t reused;

	/* preemptible() as seen inside an operation, and by node_alloc(); -1 unseen */
	int op_preemptible;
	int alloc_preemptible;

	/* an insertion parked right before it links its cell */
	atomic_t link_armed;
	struct completion link_parked;
	struct completion link_release;

	/* a second traversal parked on a cell, see kcds_ht_test_cell_reached_stub() */
	atomic_t park2_armed;
	u64 park2_key;
	struct completion parked2;
	struct completion release2;

	/* jobs queued and not finished, which .exit waits for */
	atomic_t jobs_running;

	/* a job that holds its worker, see ht_test_hold_fn() */
	struct completion hold_parked;
	struct completion hold_release;

#if KCDS_HT_HAS_RECOVERY
	/* an operation parked between computing its timestamp and publishing it */
	atomic_t begin_armed;
	unsigned int begin_tid;
	struct completion begin_parked;
	struct completion begin_release;

	/* what a churn waits for, see ht_test_churn_until_fn() */
	kcds_ht_test_until_fn_t churn_until;
	unsigned int watch_tid;

	/* a reclamation parked between the flags and the timestamp of a record */
	atomic_t record_armed;
	unsigned int record_tid;
	struct completion record_parked;
	struct completion record_release;
#endif

	/* concurrent-stall scenario */
	u64 bucket_keys[KCDS_HT_TEST_STALL_KEYS];
	atomic_t stalled_now;
	atomic_t stalls_left;
	atomic_long_t last_stall;
};

struct kcds_ht_test_job {
	struct kcds_shard_wq_work wq_ctx;
	struct kcds_ht_test_ctx *ctx;
	kcds_ht_test_job_fn_t fn;
	struct completion done;
	u64 key;
	unsigned int iterations;
	void *value;
	long result;
	long wrong;
	bool stub_visible;
#if KCDS_HT_HAS_RECOVERY
	unsigned int deadline_ms;
	/* kcds_ht_insert_node(): the caller's cell */
	struct kcds_lf_list_node *node;
#endif
	/* keys of the randomized cases, seeded per job from the seed of the case */
	struct rnd_state rnd;
};

extern const struct kcds_lf_list_ops g_kcds_ht_test_ops_norefs;

struct kcds_lf_list_node *kcds_ht_test_node_alloc(u64 key, void *priv);
void kcds_ht_test_node_dealloc(struct kcds_lf_list_node *node, void *priv);
struct kcds_shard_wq_worker *kcds_ht_test_worker(struct kcds_ht_test_ctx *ctx, unsigned int wq_idx,
				      unsigned int worker);
struct kcds_ht_test_job *kcds_ht_test_job_new(struct kunit *test);
void kcds_ht_test_job_start_on(struct kcds_ht_test_ctx *ctx, struct kcds_ht_test_job *job,
			      struct kcds_shard_wq_worker *worker, kcds_ht_test_job_fn_t fn);
void kcds_ht_test_job_start(struct kcds_ht_test_ctx *ctx, struct kcds_ht_test_job *job,
			   unsigned int wq_idx, unsigned int worker,
			   kcds_ht_test_job_fn_t fn);
bool kcds_ht_test_job_wait(struct kcds_ht_test_job *job);
void kcds_ht_test_run(struct kcds_ht_test_ctx *ctx, struct kcds_ht_test_job *job,
		     kcds_ht_test_job_fn_t fn);
void kcds_ht_test_insert_fn(struct kcds_ht_test_job *job);
void kcds_ht_test_find_fn(struct kcds_ht_test_job *job);
void kcds_ht_test_remove_fn(struct kcds_ht_test_job *job);
void *kcds_ht_test_insert(struct kcds_ht_test_ctx *ctx, u64 key, bool *is_new);
void *kcds_ht_test_find(struct kcds_ht_test_ctx *ctx, u64 key);
bool kcds_ht_test_remove(struct kcds_ht_test_ctx *ctx, u64 key);
bool kcds_ht_test_release_key(struct kcds_ht_test_ctx *ctx, u64 key);
void kcds_ht_test_bucket_keys(struct kcds_ht_test_ctx *ctx, u64 *keys, unsigned int cnt);
void kcds_ht_test_cell_reached_stub(struct kcds_lf_list_node *cell);
void kcds_ht_test_cell_linking_stub(struct kcds_lf_list_node *cell);
void kcds_ht_test_park_lookup(struct kcds_ht_test_ctx *ctx, struct kcds_ht_test_job *job,
			     u64 park_key, u64 key);
struct kcds_ht_test_value *kcds_ht_test_insert_eventually(struct kcds_ht_test_ctx *ctx, u64 key);
unsigned int kcds_ht_test_value_published(struct kcds_ht_test_ctx *ctx,
					 struct kcds_ht_test_value *value);
unsigned int kcds_ht_test_values_held(struct kcds_ht_test_ctx *ctx);
u64 kcds_ht_test_seed_get(struct kunit *test);
int kcds_ht_test_create_table_ops(struct kcds_ht_test_ctx *ctx, u64 size, int cells,
				 const struct kcds_lf_list_ops *ops);
int kcds_ht_test_create_table(struct kcds_ht_test_ctx *ctx, u64 size, int cells);
int kcds_ht_test_create_table_reserve(struct kcds_ht_test_ctx *ctx, u64 size, int cells,
				     int reserve);
bool kcds_ht_test_join(struct kcds_ht_test_ctx *ctx);
int kcds_ht_test_init(struct kunit *test);
void kcds_ht_test_exit(struct kunit *test);

/*
 * Provided by the implementation, in its tests/ht_impl_test.c: parks |job| on
 * worker 1 of wq 0 in the middle of an operation on |key|, where it holds back
 * every cell retired from then on, and lets it go again. Whatever the parked
 * operation needs from the pool it has in hand before it parks.
 */
void kcds_ht_test_stall_participant(struct kcds_ht_test_ctx *ctx, struct kcds_ht_test_job *job,
				   u64 key);
void kcds_ht_test_resume_participant(struct kcds_ht_test_ctx *ctx, struct kcds_ht_test_job *job);

#endif /* _KCDS_KUNIT_HT_H */
