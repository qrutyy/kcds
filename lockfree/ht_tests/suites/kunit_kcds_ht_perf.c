#include <kunit/static_stub.h>
#include <kunit/test.h>
#include <linux/atomic.h>
#include <linux/completion.h>
#include <linux/delay.h>
#include <linux/jiffies.h>
#include <linux/math64.h>
#include <linux/prandom.h>
#include <linux/random.h>
#include <linux/sched/clock.h>
#include <linux/slab.h>
#include <linux/timekeeping.h>
#include <kunit/test.h>

#include "common/kunit.h"
#include "linux/hash.h"
#include "wq/wq.h"

#include "../kcds_kunit_ht.h"

/*
 * Benchmarks of the concurrent index over its whole lifecycle, not a
 * regression test: every case reports its numbers with kunit_info() and
 * fails only when the scenario could not be run.
 *
 * Every participant is an kcds_shard_wq worker bound to its CPU, runs one scenario
 * flat out for a fixed time and times each operation with local_clock(), so
 * the latencies include the few tens of nanoseconds of the clock itself.
 * ns/op is the CPU time of one participant per operation: workers only spin.
 */

#define KCDS_HTB_RUN_MS		1000
#define KCDS_HTB_KEYS		65536	/* keys of the prefilled cases */
#define KCDS_HTB_TABLE		(2 * KCDS_HTB_KEYS)
#define KCDS_HTB_HOT_KEYS	16	/* one bucket of them */
#define KCDS_HTB_CHECK_EVERY	64	/* ops between deadline checks */
#define KCDS_HTB_STOP_MS		30000	/* for the jobs to end, see htb_stop() */

/* stalled-participant cases */
#define KCDS_HTB_STALL_RUN_MS	6000
#define KCDS_HTB_STALL_AFTER_MS	500
#define KCDS_HTB_STALL_MS	3000
#define KCDS_HTB_POOL_SLACK	4096	/* cells above the entries, bounded pool */

/* log-linear latency histogram: 16 sub-buckets per power of two, ~6% error */
#define KCDS_HTB_HIST_SUB_BITS	4
#define KCDS_HTB_HIST_SIZE	(64 << KCDS_HTB_HIST_SUB_BITS)

struct kcds_htb_value {
	refcount_t ref;
	/* the value goes with its last cell, as kcds_de_table's entries do */
	atomic_t cells;
};

struct kcds_htb_cell {
	struct kcds_lf_list_node node;
};

struct kcds_htb_ctx;

enum kcds_htb_op {
	KCDS_HTB_OP_HIT,		/* pin a prefilled key and put the pin back */
	KCDS_HTB_OP_MISS,	/* look up a key that is not there */
	KCDS_HTB_OP_CHURN,	/* insert a new key, put its only pin, remove it */
	KCDS_HTB_OP_HOT,		/* KCDS_HTB_OP_HIT on the keys of a single bucket */
	KCDS_HTB_OP_CNT,
};

struct kcds_htb_job {
	struct kcds_shard_wq_work wq_ctx;
	struct kcds_htb_ctx *ctx;
	struct completion done;
	struct rnd_state rnd;
	unsigned int idx;
	bool stall;		/* the participant the stub stalls */

	u64 ops;
	u64 failed;
	u64 max_ns;
	u32 hist[KCDS_HTB_HIST_SIZE];
};

struct kcds_htb_ctx {
	struct kunit *test;
	struct kcds_shard_wq *wq;
	unsigned int worker_cnt;
	struct kmem_cache *cells;

	struct kcds_ht *ht;
	long max_cells;		/* LONG_MAX: unbounded */
	atomic_long_t cells_live;
#if KCDS_HT_HAS_RECOVERY
	atomic_long_t cells_fallback;
#endif

	enum kcds_htb_op op;
	u64 hot_keys[KCDS_HTB_HOT_KEYS];
	u64 end_ns;

	atomic_t ready;
	struct completion all_ready;
	struct completion go;
	/* jobs queued and not over, which htb_stop() waits for */
	atomic_t jobs_running;

	/* stalled-participant cases */
	atomic_t stall_armed;
};

static struct kcds_lf_list_node *htb_cell_new(struct kcds_htb_ctx *ctx, bool for_copy)
{
	struct kcds_htb_cell *cell;

	if (atomic_long_inc_return(&ctx->cells_live) > ctx->max_cells) {
		/* node_copy() falls back beyond the pool, as the contract asks */
		if (!KCDS_HT_HAS_RECOVERY || !for_copy) {
			atomic_long_dec(&ctx->cells_live);
			return NULL;
		}
#if KCDS_HT_HAS_RECOVERY
		atomic_long_inc(&ctx->cells_fallback);
#endif
	}

	cell = kmem_cache_zalloc(ctx->cells, GFP_KERNEL);
	if (!cell) {
		atomic_long_dec(&ctx->cells_live);
		return NULL;
	}
	return &cell->node;
}

static struct kcds_lf_list_node *htb_node_alloc(u64 key, void *priv)
{
	struct kcds_htb_ctx *ctx = priv;
	struct kcds_lf_list_node *node;
	struct kcds_htb_value *value;

	node = htb_cell_new(ctx, false);
	if (!node)
		return NULL;

	value = kmalloc(sizeof(*value), GFP_KERNEL);
	if (!value) {
		kmem_cache_free(ctx->cells, node);
		atomic_long_dec(&ctx->cells_live);
		return NULL;
	}
	refcount_set(&value->ref, 1);
	atomic_set(&value->cells, 1);

	node->key = key;
	node->value = value;
	return node;
}

#if KCDS_HT_HAS_RECOVERY
static struct kcds_lf_list_node *htb_node_copy(struct kcds_lf_list_node *src, void *priv)
{
	struct kcds_htb_ctx *ctx = priv;
	struct kcds_lf_list_node *node;

	node = htb_cell_new(ctx, true);
	if (!node)
		return NULL;

	node->key = src->key;
	node->value = src->value;
	atomic_inc(&((struct kcds_htb_value *)node->value)->cells);
	return node;
}
#endif

static void htb_node_dealloc(struct kcds_lf_list_node *node, void *priv)
{
	struct kcds_htb_value *value = node->value;
	struct kcds_htb_ctx *ctx = priv;

	if (value && atomic_dec_and_test(&value->cells))
		kfree(value);

	kmem_cache_free(ctx->cells, node);
	atomic_long_dec(&ctx->cells_live);
}

static bool htb_value_get(struct kcds_lf_list_node *node, void *priv)
{
	return refcount_inc_not_zero(&((struct kcds_htb_value *)node->value)->ref);
}

static bool htb_value_is_dead(struct kcds_lf_list_node *node, void *priv)
{
	return !refcount_read(&((struct kcds_htb_value *)node->value)->ref);
}

static void htb_value_put_new(struct kcds_lf_list_node *node, void *priv)
{
	WARN_ON(!refcount_dec_and_test(&((struct kcds_htb_value *)node->value)->ref));
}

static const struct kcds_lf_list_ops g_kcds_htb_ops = {
	.node_alloc	= htb_node_alloc,
#if KCDS_HT_HAS_RECOVERY
	.node_copy	= htb_node_copy,
#endif
	.node_dealloc	= htb_node_dealloc,
	.value_get	= htb_value_get,
	.value_is_dead	= htb_value_is_dead,
	.value_put_new	= htb_value_put_new,
};

static unsigned int htb_hist_idx(u64 ns)
{
	unsigned int msb;

	if (ns < (1 << KCDS_HTB_HIST_SUB_BITS))
		return ns;

	msb = fls64(ns) - 1;
	return ((msb - KCDS_HTB_HIST_SUB_BITS + 1) << KCDS_HTB_HIST_SUB_BITS) |
	       ((ns >> (msb - KCDS_HTB_HIST_SUB_BITS)) & ((1 << KCDS_HTB_HIST_SUB_BITS) - 1));
}

/* The lower bound of a histogram bucket. */
static u64 htb_hist_ns(unsigned int idx)
{
	unsigned int msb;

	if (idx < (1 << KCDS_HTB_HIST_SUB_BITS))
		return idx;

	msb = (idx >> KCDS_HTB_HIST_SUB_BITS) + KCDS_HTB_HIST_SUB_BITS - 1;
	return (u64)((1 << KCDS_HTB_HIST_SUB_BITS) | (idx & ((1 << KCDS_HTB_HIST_SUB_BITS) - 1)))
		<< (msb - KCDS_HTB_HIST_SUB_BITS);
}

static u64 htb_percentile(const u32 *hist, u64 total, unsigned int permille10)
{
	u64 want = div_u64(total * permille10, 10000);
	u64 seen = 0;
	unsigned int i;

	for (i = 0; i < KCDS_HTB_HIST_SIZE; i++) {
		seen += hist[i];
		if (seen > want)
			return htb_hist_ns(i);
	}
	return 0;
}

/* Keys of the prefilled cases are 1..KCDS_HTB_KEYS; churned ones lie far above. */
static u64 htb_churn_key(struct kcds_htb_job *job, u64 n)
{
	return (1ULL << 40) + ((u64)job->idx << 32) + n;
}

static void htb_put(struct kcds_htb_ctx *ctx, struct kcds_htb_value *value, u64 key)
{
	if (refcount_dec_and_test(&value->ref))
		kcds_ht_remove(ctx->ht, key);
}

static bool htb_op_run(struct kcds_htb_job *job, u64 n)
{
	struct kcds_htb_ctx *ctx = job->ctx;
	struct kcds_htb_value *value;
	bool is_new;
	u64 key;

	switch (ctx->op) {
	case KCDS_HTB_OP_HIT:
		key = 1 + prandom_u32_state(&job->rnd) % KCDS_HTB_KEYS;
		break;
	case KCDS_HTB_OP_HOT:
		key = ctx->hot_keys[prandom_u32_state(&job->rnd) % KCDS_HTB_HOT_KEYS];
		break;
	case KCDS_HTB_OP_MISS:
		key = KCDS_HTB_KEYS + 1 + prandom_u32_state(&job->rnd) % KCDS_HTB_KEYS;
		return !kcds_ht_find_value(ctx->ht, key);
	case KCDS_HTB_OP_CHURN:
		key = htb_churn_key(job, n);
		value = kcds_ht_insert_or_inc_ref(ctx->ht, key, &is_new);
		if (!value)
			return false;
		htb_put(ctx, value, key);
		return is_new;
	default:
		return false;
	}

	value = kcds_ht_insert_or_inc_ref(ctx->ht, key, &is_new);
	if (!value)
		return false;
	htb_put(ctx, value, key);
	return !is_new;
}

/*
 * The stalled participant: one lookup in the hot bucket, stalled where
 * kcds_ht_test_stall_hook is called -- on an anchor, or on its first cell.
 */
static void htb_stall_stub(struct kcds_lf_list_node *cell)
{
	struct kunit *test = kunit_get_current_test();
	struct kcds_htb_ctx *ctx;

	if (!test)
		return;
	ctx = test->priv;
	if (atomic_xchg(&ctx->stall_armed, 0))
		kcds_ht_test_op_msleep(KCDS_HTB_STALL_MS);
}

static void htb_job_run(struct kcds_shard_wq_work *wq_ctx)
{
	struct kcds_htb_job *job = container_of(wq_ctx, struct kcds_htb_job, wq_ctx);
	struct kcds_htb_ctx *ctx = job->ctx;
	u64 n = 0;
	u64 t0;
	u64 t1;

	if (atomic_inc_return(&ctx->ready) == ctx->worker_cnt)
		complete(&ctx->all_ready);
	wait_for_completion(&ctx->go);

	if (job->stall) {
		msleep(KCDS_HTB_STALL_AFTER_MS);
		current->kunit_test = ctx->test;
		atomic_set(&ctx->stall_armed, 1);
		kcds_ht_find_value(ctx->ht, ctx->hot_keys[KCDS_HTB_HOT_KEYS - 1]);
		current->kunit_test = NULL;
		goto out;
	}

	for (;;) {
		if (!(n % KCDS_HTB_CHECK_EVERY)) {
			if (ktime_get_ns() >= READ_ONCE(ctx->end_ns))
				break;
			cond_resched();
		}

		t0 = local_clock();
		if (!htb_op_run(job, n))
			job->failed++;
		t1 = local_clock();

		job->hist[htb_hist_idx(t1 - t0)]++;
		if (t1 - t0 > job->max_ns)
			job->max_ns = t1 - t0;
		n++;
	}

	job->ops = n;
out:
	atomic_dec(&ctx->jobs_running);
	complete(&job->done);
}

static int htb_table_create(struct kcds_htb_ctx *ctx, u64 size, long max_cells)
{
	ctx->max_cells = max_cells;
	atomic_long_set(&ctx->cells_live, 0);
#if KCDS_HT_HAS_RECOVERY
	atomic_long_set(&ctx->cells_fallback, 0);
#endif
	ctx->ht = kcds_ht_alloc_and_init(size, ctx, &g_kcds_htb_ops);
	if (IS_ERR(ctx->ht)) {
		int rc = PTR_ERR(ctx->ht);

		ctx->ht = NULL;
		return rc;
	}
	return 0;
}

struct kcds_htb_fill {
	struct kcds_shard_wq_work wq_ctx;
	struct kcds_htb_ctx *ctx;
	struct completion done;
	u64 failed;
};

/* Every prefilled key holds the pin of its insertion for the whole run. */
static void htb_fill_run(struct kcds_shard_wq_work *wq_ctx)
{
	struct kcds_htb_fill *fill = container_of(wq_ctx, struct kcds_htb_fill, wq_ctx);
	struct kcds_htb_ctx *ctx = fill->ctx;
	unsigned int n = 0;
	unsigned int bucket;
	bool is_new;
	u64 key;

	for (key = 1; key <= KCDS_HTB_KEYS; key++) {
		if (!kcds_ht_insert_or_inc_ref(ctx->ht, key, &is_new) || !is_new)
			fill->failed++;
		if (!(key % 1024))
			cond_resched();
	}

	/* the hot bucket is filled up to KCDS_HTB_HOT_KEYS, beyond the keys above */
	bucket = hash_64(1, ctx->ht->bucket_bits);
	for (key = 1; n < KCDS_HTB_HOT_KEYS; key++) {
		if (hash_64(key, ctx->ht->bucket_bits) != bucket)
			continue;
		ctx->hot_keys[n++] = key;
		if (key > KCDS_HTB_KEYS && !kcds_ht_insert_or_inc_ref(ctx->ht, key, &is_new))
			fill->failed++;
	}
	atomic_dec(&ctx->jobs_running);
	complete(&fill->done);
}

static void htb_fill(struct kcds_htb_ctx *ctx)
{
	struct kcds_htb_fill *fill = kunit_kzalloc(ctx->test, sizeof(*fill), GFP_KERNEL);

	KUNIT_ASSERT_NOT_NULL(ctx->test, fill);
	fill->ctx = ctx;
	init_completion(&fill->done);
	kcds_shard_wq_init_work(&fill->wq_ctx, htb_fill_run);
	atomic_inc(&ctx->jobs_running);
	kcds_shard_wq_queue_work_by_id(kcds_shard_wq_worker_id(kcds_shard_wq_map(ctx->wq, NULL,
										  cpumask_nth(0, cpu_online_mask))),
				       &fill->wq_ctx);
	KUNIT_ASSERT_TRUE(ctx->test, wait_for_completion_timeout(&fill->done, 60 * HZ));
	KUNIT_ASSERT_EQ(ctx->test, fill->failed, 0ULL);
}

struct kcds_htb_result {
	u64 ops, failed, max_ns, p50, p99, p999;
	u64 cpu_ns_op;
	long cells_peak;
	u64 recoveries;
};

/* Gets |threads| jobs ready to start at once, none of them queued yet. */
static void htb_start_prepare(struct kcds_htb_ctx *ctx, unsigned int threads)
{
	atomic_set(&ctx->ready, 0);
	ctx->worker_cnt = threads;
	reinit_completion(&ctx->all_ready);
	reinit_completion(&ctx->go);
}

/*
 * Queues job |i| on the worker of the |i|-th online CPU, where it waits for
 * ctx->go. A job is never on the stack of the test: an assertion that aborts
 * the test leaves it queued, and KUnit frees it only after .exit.
 */
static struct kcds_htb_job *htb_job_queue(struct kcds_htb_ctx *ctx, unsigned int i, bool stall,
					 u64 seed)
{
	struct kcds_htb_job *job = kunit_kzalloc(ctx->test, sizeof(*job), GFP_KERNEL);

	KUNIT_ASSERT_NOT_NULL(ctx->test, job);
	job->ctx = ctx;
	job->idx = i;
	job->stall = stall;
	prandom_seed_state(&job->rnd, seed + i);
	init_completion(&job->done);
	kcds_shard_wq_init_work(&job->wq_ctx, htb_job_run);
	atomic_inc(&ctx->jobs_running);
	kcds_shard_wq_queue_work_by_id(kcds_shard_wq_worker_id(kcds_shard_wq_map(ctx->wq, NULL,
										  cpumask_nth(i, cpu_online_mask))),
				       &job->wq_ctx);
	return job;
}

/*
 * Runs ctx->op on |threads| workers for |run_ms|; |stall| makes the last of
 * them the stalled participant instead.
 */
static void htb_run(struct kcds_htb_ctx *ctx, unsigned int threads, unsigned int run_ms, bool stall,
		    struct kcds_htb_result *res)
{
	unsigned int busy = threads - stall;
	struct kunit *test = ctx->test;
	u64 seed = get_random_u64();
	struct kcds_htb_job **jobs;
	unsigned long deadline;
	unsigned int i;
	u64 total_ns;
	long live;
	u32 *hist;

	jobs = kunit_kcalloc(test, threads, sizeof(*jobs), GFP_KERNEL);
	hist = kunit_kcalloc(test, KCDS_HTB_HIST_SIZE, sizeof(*hist), GFP_KERNEL);
	KUNIT_ASSERT_NOT_NULL(test, jobs);
	KUNIT_ASSERT_NOT_NULL(test, hist);

	htb_start_prepare(ctx, threads);
	for (i = 0; i < threads; i++)
		jobs[i] = htb_job_queue(ctx, i, stall && i == threads - 1, seed);

	KUNIT_ASSERT_TRUE(test, wait_for_completion_timeout(&ctx->all_ready, 10 * HZ));
#if KCDS_HT_HAS_RECOVERY
	res->recoveries = kcds_ht_recovery_cnt(ctx->ht);
#endif
	res->cells_peak = atomic_long_read(&ctx->cells_live);
	WRITE_ONCE(ctx->end_ns, ktime_get_ns() + (u64)run_ms * NSEC_PER_MSEC);
	complete_all(&ctx->go);

	/* sample what the table holds while it runs */
	deadline = jiffies + msecs_to_jiffies(run_ms + KCDS_HTB_STALL_MS + 10000);
	for (i = 0; i < threads; i++) {
		while (!try_wait_for_completion(&jobs[i]->done)) {
			live = atomic_long_read(&ctx->cells_live);
			if (live > res->cells_peak)
				res->cells_peak = live;
			KUNIT_ASSERT_TRUE(test, time_before(jiffies, deadline));
			usleep_range(10000, 11000);
		}
	}

	memset(res, 0, offsetof(struct kcds_htb_result, cells_peak));
	for (i = 0; i < threads; i++) {
		unsigned int b;

		res->ops += jobs[i]->ops;
		res->failed += jobs[i]->failed;
		res->max_ns = max(res->max_ns, jobs[i]->max_ns);
		for (b = 0; b < KCDS_HTB_HIST_SIZE; b++)
			hist[b] += jobs[i]->hist[b];
	}
#if KCDS_HT_HAS_RECOVERY
	res->recoveries = kcds_ht_recovery_cnt(ctx->ht) - res->recoveries;
#endif
	res->p50 = htb_percentile(hist, res->ops, 5000);
	res->p99 = htb_percentile(hist, res->ops, 9900);
	res->p999 = htb_percentile(hist, res->ops, 9990);
	total_ns = (u64)run_ms * NSEC_PER_MSEC * busy;
	res->cpu_ns_op = res->ops ? div64_u64(total_ns, res->ops) : 0;
}

/*
 * Ends whatever a case left running, a failed assertion included, and frees
 * its table. Jobs still waiting for the start are let go with no time left to
 * run, and the table goes only once every job is over and while the workers
 * still run the reclaim requests kcds_ht_free() waits for.
 *
 * Every job ends on its own once it is let go, so a job that does not is
 * stuck in the table. That is reported, and then waited for all the same:
 * the job and this fixture are memory of the test, which the job would go on
 * using. Only the timeout of the test runner ends such a hang.
 */
static void htb_stop(struct kcds_htb_ctx *ctx)
{
	unsigned long deadline = jiffies + msecs_to_jiffies(KCDS_HTB_STOP_MS);

	WRITE_ONCE(ctx->end_ns, 0);
	complete_all(&ctx->go);

	while (atomic_read(&ctx->jobs_running) && time_before(jiffies, deadline))
		usleep_range(1000, 2000);
	KUNIT_EXPECT_EQ_MSG(ctx->test, atomic_read(&ctx->jobs_running), 0,
			    "a job is stuck in the table: waiting for it without a bound");
	while (atomic_read(&ctx->jobs_running))
		usleep_range(10000, 11000);

	kcds_ht_free(ctx->ht);
	ctx->ht = NULL;
}

static void htb_report(struct kunit *test, const char *name, unsigned int threads,
		       unsigned int run_ms, const struct kcds_htb_result *res)
{
	u64 kops = div_u64(res->ops * 1000, run_ms) / 1000;

	kunit_info(test,
		   "HTB %-10s threads=%u kops/s=%llu ns/op=%llu p50=%llu p99=%llu p99.9=%llu max=%llu failed=%llu recoveries=%llu cells_peak=%ld\n",
		   name, threads, kops, res->cpu_ns_op, res->p50, res->p99, res->p999,
		   res->max_ns, res->failed, res->recoveries, res->cells_peak);
}

static void htb_scaling(struct kunit *test, const char *name, enum kcds_htb_op op, bool prefill)
{
	struct kcds_htb_ctx *ctx = test->priv;
	struct kcds_htb_result res;
	unsigned int threads;

	for (threads = 1; threads <= num_online_cpus(); threads *= 2) {
		KUNIT_ASSERT_EQ(test, htb_table_create(ctx, KCDS_HTB_TABLE, LONG_MAX), 0);
		if (prefill)
			htb_fill(ctx);
		ctx->op = op;

		memset(&res, 0, sizeof(res));
		htb_run(ctx, threads, KCDS_HTB_RUN_MS, false, &res);
		htb_report(test, name, threads, KCDS_HTB_RUN_MS, &res);

		htb_stop(ctx);
	}
}

static void KCDS_KTEST(htb_hit)(struct kunit *test)
{
	htb_scaling(test, "hit", KCDS_HTB_OP_HIT, true);
}

static void KCDS_KTEST(htb_miss)(struct kunit *test)
{
	htb_scaling(test, "miss", KCDS_HTB_OP_MISS, true);
}

static void KCDS_KTEST(htb_churn)(struct kunit *test)
{
	htb_scaling(test, "churn", KCDS_HTB_OP_CHURN, true);
}

static void KCDS_KTEST(htb_hot_bucket)(struct kunit *test)
{
	htb_scaling(test, "hot", KCDS_HTB_OP_HOT, true);
}

/*
 * One participant stalls inside a traversal for KCDS_HTB_STALL_MS, longer than
 * DtA waits before it suspects one, while every other one churns. Reclamation
 * is held until the stall is over, or until the recovery in a table that has
 * one, so the cells retired meanwhile pile up: unbounded, the peak is what the
 * stall costs in memory, and with a bounded pool insertions fail once it is dry.
 */
static void htb_stalled(struct kunit *test, const char *name, long max_cells)
{
	unsigned int threads = num_online_cpus();
	struct kcds_htb_ctx *ctx = test->priv;
	struct kcds_htb_result res;

	KUNIT_ASSERT_GE(test, threads, 2U);
	KUNIT_ASSERT_EQ(test, htb_table_create(ctx, KCDS_HTB_TABLE, max_cells), 0);
	htb_fill(ctx);
	ctx->op = KCDS_HTB_OP_CHURN;

	kunit_activate_static_stub(test, kcds_ht_test_stall_hook, htb_stall_stub);
	memset(&res, 0, sizeof(res));
	htb_run(ctx, threads, KCDS_HTB_STALL_RUN_MS, true, &res);
	kunit_deactivate_static_stub(test, kcds_ht_test_stall_hook);

	htb_report(test, name, threads - 1, KCDS_HTB_STALL_RUN_MS, &res);
	kunit_info(test, "HTB %-10s table_bytes=%zu\n", name,
		   kcds_ht_mem_usage(ctx->ht, sizeof(struct kcds_htb_cell)));
#if KCDS_HT_HAS_RECOVERY
	kunit_info(test, "HTB %-10s cells_from_fallback=%ld\n", name,
		   atomic_long_read(&ctx->cells_fallback));
	KUNIT_EXPECT_GT(test, res.recoveries, 0ULL);
#endif

	htb_stop(ctx);
}

static void KCDS_KTEST(htb_stalled_unbounded)(struct kunit *test)
{
	htb_stalled(test, "stall", LONG_MAX);
}

static void KCDS_KTEST(htb_stalled_full_pool)(struct kunit *test)
{
	htb_stalled(test, "stall-pool", KCDS_HTB_KEYS + KCDS_HTB_POOL_SLACK);
}

/* The memory of a table of KCDS_HTB_KEYS entries, sizes of this fixture's cells. */
static void KCDS_KTEST(htb_memory)(struct kunit *test)
{
	struct kcds_htb_ctx *ctx = test->priv;
	size_t table;

	KUNIT_ASSERT_EQ(test, htb_table_create(ctx, KCDS_HTB_TABLE, LONG_MAX), 0);
	htb_fill(ctx);

	table = kcds_ht_mem_usage(ctx->ht, sizeof(struct kcds_htb_cell));
	kunit_info(test,
		   "HTB memory participants=%u entries=%u buckets=%llu table_bytes=%zu cells=%ld cell_bytes=%zu per_entry=%zu\n",
		   kcds_shard_wq_worker_id_limit(), KCDS_HTB_KEYS, ctx->ht->bucket_cnt, table,
		   atomic_long_read(&ctx->cells_live),
		   sizeof(struct kcds_htb_cell),
		   (table + atomic_long_read(&ctx->cells_live) * sizeof(struct kcds_htb_cell)) /
		   KCDS_HTB_KEYS);

	htb_stop(ctx);
}

/*
 * The teardown of a case that failed an assertion after queuing its first
 * job, with the job waiting for a start that never comes.
 */
static void KCDS_KTEST(htb_stop_before_go)(struct kunit *test)
{
	unsigned long deadline = jiffies + msecs_to_jiffies(KCDS_HTB_STOP_MS);
	struct kcds_htb_ctx *ctx = test->priv;

	KUNIT_ASSERT_GE(test, num_online_cpus(), 2U);
	KUNIT_ASSERT_EQ(test, htb_table_create(ctx, KCDS_HTB_TABLE, LONG_MAX), 0);
	ctx->op = KCDS_HTB_OP_CHURN;

	/* Arrange: the first of two jobs waits for the start */
	htb_start_prepare(ctx, 2);
	htb_job_queue(ctx, 0, false, 0);
	while (!atomic_read(&ctx->ready) && time_before(jiffies, deadline))
		usleep_range(1000, 2000);
	KUNIT_ASSERT_EQ(test, atomic_read(&ctx->ready), 1);

	/* Act */
	htb_stop(ctx);

	/* Assert: the job is over, and the table and its cells are gone */
	KUNIT_EXPECT_EQ(test, atomic_read(&ctx->jobs_running), 0);
	KUNIT_EXPECT_NULL(test, ctx->ht);
	KUNIT_EXPECT_EQ(test, atomic_long_read(&ctx->cells_live), 0L);
}

static int htb_init(struct kunit *test)
{
	struct kcds_htb_ctx *ctx;

	ctx = kunit_kzalloc(test, sizeof(*ctx), GFP_KERNEL);
	if (!ctx)
		return -ENOMEM;
	ctx->test = test;
	/* .exit lets every job go, whether the case got to queue any or not */
	init_completion(&ctx->all_ready);
	init_completion(&ctx->go);

	ctx->cells = kmem_cache_create("kcds_htb_cell", sizeof(struct kcds_htb_cell), 0, 0, NULL);
	if (!ctx->cells)
		return -ENOMEM;

	/* one worker per online CPU, created before any table */
	ctx->wq = kcds_shard_wq_create(0, cpu_online_mask, "kunit-htb");
	if (IS_ERR(ctx->wq)) {
		int rc = PTR_ERR(ctx->wq);

		ctx->wq = NULL;
		kmem_cache_destroy(ctx->cells);
		return rc;
	}

	test->priv = ctx;
	return 0;
}

static void htb_exit(struct kunit *test)
{
	struct kcds_htb_ctx *ctx = test->priv;

	if (!ctx)
		return;

	htb_stop(ctx);
	kcds_shard_wq_destroy(ctx->wq);
	kmem_cache_destroy(ctx->cells);
}

static struct kunit_case __cases[] = {
	KCDS_KUNIT_CASE(htb_memory),
	KCDS_KUNIT_CASE(htb_stop_before_go),
	KCDS_KUNIT_CASE_SLOW(htb_hit),
	KCDS_KUNIT_CASE_SLOW(htb_miss),
	KCDS_KUNIT_CASE_SLOW(htb_hot_bucket),
	KCDS_KUNIT_CASE_SLOW(htb_churn),
	KCDS_KUNIT_CASE_SLOW(htb_stalled_unbounded),
	KCDS_KUNIT_CASE_SLOW(htb_stalled_full_pool),
	{}
};

static struct kunit_suite __suite = {
	.name		= "kcds_ht_" KCDS_HT_IMPL_NAME "_perf",
	.init		= htb_init,
	.exit		= htb_exit,
	.test_cases	= __cases,
};

kunit_test_suites(&__suite);
