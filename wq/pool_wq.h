/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef _KCDS_POOL_WQ_H
#define _KCDS_POOL_WQ_H

#include <linux/cpumask.h>
#include <linux/workqueue.h>

/*
 * A thin layer over cmwq for work that may block (reads of the backing device,
 * GC, flush). Its workers are anonymous and come and go with the load, so a
 * job has no worker id: whatever needs one runs on kcds_shard_wq.
 */

#define kcds_pool_wq workqueue_struct

struct kcds_pool_wq_work;

typedef void (*kcds_pool_wq_func_t)(struct kcds_pool_wq_work *w);

/*
 * Pool work is always a delayed_work underneath: queueing it with a zero delay
 * is the same as queue_work(), so the caller never picks between the two kinds.
 * The delay is a property of a single queueing, the period of the work itself.
 */
struct kcds_pool_wq_work {
	struct delayed_work dwork;
	kcds_pool_wq_func_t func;
	/* the queue it was last queued on: the periodic work re-arms itself there */
	struct kcds_pool_wq *wq;

	unsigned long period;
	bool stopped;
};

/*
 * An unbound queue that keeps making progress under memory pressure.
 *
 * |worker_cnt| is the number of jobs of the queue that run at the same time.
 * <= 0 takes one for every online CPU of |cpumask|, as kcds_shard_wq_create()
 * does, or cmwq's default when |cpumask| is NULL. |cpumask| only sizes the
 * queue: a module cannot set the affinity of a single workqueue.
 *
 * Returns an ERR_PTR on failure, like kcds_shard_wq_create().
 */
__printf(3, 4) struct kcds_pool_wq *
kcds_pool_wq_create(int worker_cnt, const struct cpumask *cpumask, const char *namefmt, ...);

/* Runs the jobs already queued, then frees the queue. */
void kcds_pool_wq_destroy(struct kcds_pool_wq *wq);

/* Waits for every job queued on |wq| so far. */
void kcds_pool_wq_flush(struct kcds_pool_wq *wq);

/* A work that runs once per queueing. Also revives a work that was cancelled. */
void kcds_pool_wq_init_work(struct kcds_pool_wq_work *w, kcds_pool_wq_func_t func);

/*
 * A work that queues itself again |period| jiffies after |func| returns, until
 * kcds_pool_wq_cancel_work(). |func| is one pass and knows nothing of the queue.
 * Runs never overlap: the next count starts when the previous run is over.
 */
void kcds_pool_wq_init_periodic_work(struct kcds_pool_wq_work *w, kcds_pool_wq_func_t func,
				    unsigned long period);

/*
 * Queues |w| to run after |delay| jiffies, 0 is at once. For a periodic work it
 * starts the cycle.
 *
 * false if |w| is already queued and has not started yet.
 */
bool kcds_pool_wq_queue_work(struct kcds_pool_wq *wq, struct kcds_pool_wq_work *w,
			    unsigned long delay);

/*
 * Stops a periodic work for good and waits for a run in progress: when it
 * returns |w| is neither queued nor running, so its owner can be freed.
 * Must not be called from |func| itself. Re-init |w| to use it again.
 */
void kcds_pool_wq_cancel_work(struct kcds_pool_wq_work *w);

#endif /* _KCDS_POOL_WQ_H */
