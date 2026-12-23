/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef _KCDS_SHARD_WQ_H
#define _KCDS_SHARD_WQ_H

#include <linux/cpumask.h>
#include <linux/kthread.h>

/*
 * Queues of kthread_workers, one worker per CPU of the mask a queue is created
 * with. A worker runs its jobs one at a time, in the order they were queued.
 *
 * On top of kthread_worker, every worker has a module-wide id that SMR use
 * as the participant id, and a worker can be found by its id and from inside itself.
 */

struct kcds_shard_wq_worker;
struct kcds_shard_wq;
struct kcds_shard_wq_work;

typedef void (*kcds_shard_wq_func_t)(struct kcds_shard_wq_work *work);

/* A job: embed it, and find the embedding structure with container_of(). */
struct kcds_shard_wq_work {
	struct kthread_work work;
	kcds_shard_wq_func_t func;
};

void kcds_shard_wq_work_run(struct kthread_work *work);

static inline void kcds_shard_wq_init_work(struct kcds_shard_wq_work *work, kcds_shard_wq_func_t func)
{
	kthread_init_work(&work->work, kcds_shard_wq_work_run);
	work->func = func;
}

/*
 * Module-wide worker id: unique across every kcds_shard_wq and never reused while the
 * module is loaded. All ids are below kcds_shard_wq_worker_id_limit() at the time of the
 * call, so a structure sized by that limit can index per-worker state by id.
 */
unsigned int kcds_shard_wq_worker_id(const struct kcds_shard_wq_worker *worker);
unsigned int kcds_shard_wq_worker_id_limit(void);
/*
 * The running worker of |id|, or NULL once its queue is destroyed. A caller
 * that queues work on it must keep that queue alive until the work has run.
 */
struct kcds_shard_wq_worker *kcds_shard_wq_worker_by_id(unsigned int id);
/*
 * Queues |work| on the worker of |id|, or on the worker the caller runs on.
 * A job already queued and not started yet stays where it is and is not queued
 * again. The job may free itself when it runs.
 *
 * false: there is no such worker (|id| of a destroyed queue, a caller that is
 * not a worker), or the job was already queued.
 */
bool kcds_shard_wq_queue_work_by_id(unsigned int id, struct kcds_shard_wq_work *work);
bool kcds_shard_wq_queue_work_current(struct kcds_shard_wq_work *work);

/* |worker_cnt| <= 0 takes a worker for every online CPU of |cpumask|. */
__printf(3, 4) struct kcds_shard_wq *
kcds_shard_wq_create(int worker_cnt, const struct cpumask *cpumask, const char *namefmt, ...);
/* Runs the jobs already queued, then stops the workers. */
void kcds_shard_wq_destroy(struct kcds_shard_wq *wq);
/* The worker of |cpu|, or of some CPU of |cpumask| (NULL: the queue's own). */
struct kcds_shard_wq_worker *kcds_shard_wq_map(struct kcds_shard_wq *wq, const struct cpumask *cpumask,
			      unsigned int cpu);
/* Waits for every job queued on |wq| so far. */
void kcds_shard_wq_flush(struct kcds_shard_wq *wq);

/* The worker the caller runs on, NULL outside of a worker. */
struct kcds_shard_wq_worker *kcds_shard_wq_current_worker(void);

#endif /* _KCDS_SHARD_WQ_H */
