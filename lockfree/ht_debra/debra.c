// SPDX-License-Identifier: GPL-2.0-or-later

#include <linux/atomic.h>
#include <linux/minmax.h>
#include <linux/overflow.h>
#include <linux/printk.h>
#include <linux/slab.h>
#include <kunit/static_stub.h>

#include "wq/shard_wq.h"
#include "debra.h"
#include "tests/include_static/__static_kunit_kcds_ht.h"

static void debra_rotate_and_reclaim(struct kcds_debra_state *debra,
				     struct kcds_debra_local_rec *loc);


static inline bool debra_local_rec_epoch_matches_global(u64 global_epoch, u64 worker_epoch)
{
	return global_epoch == kcds_debra_state_epoch(worker_epoch);
}


static inline bool debra_can_scan_next_announcement(struct kcds_debra_global_rec *next_worker, u64 global_epoch)
{
	u64 next_worker_epoch = READ_ONCE(next_worker->epoch);
	return global_epoch == kcds_debra_state_epoch(next_worker_epoch) || !kcds_debra_state_active(next_worker_epoch);
}


static inline bool debra_can_advance_global_epoch(struct kcds_debra_local_rec *worker_rec, unsigned int threads)
{
	return worker_rec->next_to_check >= threads && worker_rec->next_to_check >= KCDS_INCR_THRESHOLD;
}


/**
 * Entering a critical region
 */
void kcds_debra_leave_qstate(struct kcds_debra_state *debra, int tid)
{
	/**
	 * First get the current global epoch and compare it with previous announcement.
	 * If they differ then worker should rotate it's current limbo bag and reclaim it,
	 * after that update own announcement
	 */
	u64 global_epoch = atomic64_read(&debra->epoch);
	struct kcds_debra_global_rec *worker_global_rec = &debra->global[tid];
	struct kcds_debra_local_rec *worker_local_rec = &debra->limbo_map->rec[tid];
	u64 worker_epoch = READ_ONCE(worker_global_rec->epoch);

	/**
	 * Memory barrier for scanner side
	 */
	smp_mb();

	if (!debra_local_rec_epoch_matches_global(global_epoch, worker_epoch)) {
		worker_local_rec->operations_since_check = 0;
		worker_local_rec->next_to_check = 0;
		debra_rotate_and_reclaim(debra, worker_local_rec);
	}

	/**
	 * Incrementally scan all other announcements.
	 * If all of them are either quiescent or equal to current epoch,
	 * can try to advance global epoch.
	 */
	if (++worker_local_rec->operations_since_check >= KCDS_CHECKS_THRESHOLD) {
		worker_local_rec->operations_since_check = 0;
		int next_inc_worker = worker_local_rec->next_to_check % debra->nr_threads;

		if (debra_can_scan_next_announcement(&debra->global[next_inc_worker], global_epoch)) {
			worker_local_rec->next_to_check++;
			if (debra_can_advance_global_epoch(worker_local_rec, debra->nr_threads))
				ATOMIC_LCAS(&debra->epoch, global_epoch, global_epoch + 1);
		}
	}

	WRITE_ONCE(debra->global[tid].epoch, kcds_debra_state_make(global_epoch));

	/**
	 * Need a full barrier after announcement to fix the global epoch before grabbing any pointers.
	 */
	smp_mb();
}


/**
 * Leaving critical region
 */
void kcds_debra_enter_qstate(struct kcds_debra_state *debra, int tid)
{
	struct kcds_debra_global_rec *worker_global_rec = &debra->global[tid];

	/**
	 * Barrier to announce worker quiescent and leave critical region
	 */
	smp_store_release(&worker_global_rec->epoch, kcds_debra_state_epoch(READ_ONCE(worker_global_rec->epoch)) << 1);
}


static void debra_retire(struct kcds_debra_state *debra, int tid, struct kcds_lf_list_node *node)
{
	struct kcds_debra_local_rec *loc = &debra->limbo_map->rec[tid];
	struct kcds_debra_limbo *limbo = &loc->limbo[loc->cur_bag_nr];

	node->removed_link = limbo->head;
	limbo->head = node;
	limbo->cnt++;
	loc->cells_retired++;
}


static void debra_free_limbo(struct kcds_debra_state *debra, struct kcds_lf_list_node *node)
{
	struct kcds_lf_list_node *next;
	u32 freed = 0;

	for (; node; node = next) {
		next = node->removed_link;
		debra->ops->node_dealloc(node, debra->ctx);
		freed++;
	}
}


static void debra_rotate_and_reclaim(struct kcds_debra_state *debra, struct kcds_debra_local_rec *loc)
{
	struct kcds_debra_limbo *limbo;
	u32 freed;

	loc->cur_bag_nr = (loc->cur_bag_nr + 1) % 3;
	limbo = loc->limbo + loc->cur_bag_nr;

	freed = limbo->cnt;
	loc->cells_retired -= freed;

	debra_free_limbo(debra, limbo->head);
	limbo->head = NULL;
	limbo->cnt = 0;
}


void kcds_debra_retire_range(struct kcds_debra_state *debra, int tid,
		       struct kcds_lf_list_node *first, struct kcds_lf_list_node *last)
{
	struct kcds_lf_list_node *node;
	struct kcds_lf_list_node *next;

	for (node = kcds_ht_strip_mark(first); node != last; node = next) {
		next = kcds_ht_strip_mark(READ_ONCE(node->next));
		debra_retire(debra, tid, node);
	}
}


static int debra_limbo_alloc(struct kcds_debra_state *debra)
{
	struct kcds_debra_limbo_state *limbo;

	limbo = kvzalloc(struct_size(limbo, rec, debra->nr_threads), GFP_KERNEL);
	if (!limbo)
		return -ENOMEM;

	debra->limbo_map = limbo;
	return 0;
}


static void debra_limbo_destroy(struct kcds_debra_state *debra)
{
	struct kcds_debra_limbo_state *limbo = debra->limbo_map;
	unsigned int i, j;

	for (i = 0; i < debra->nr_threads; i++)
		for (j = 0; j < KCDS_DEBRA_NR_EPOCHS; j++)
			debra_free_limbo(debra, limbo->rec[i].limbo[j].head);

	kvfree(limbo);
	debra->limbo_map = NULL;
}


static size_t debra_limbo_mem_usage(const struct kcds_debra_state *debra)
{
	return struct_size(debra->limbo_map, rec, debra->nr_threads);
}


struct kcds_debra_state *kcds_debra_alloc(struct kcds_ht *ht)
{
	struct kcds_debra_state *debra;

	debra = kzalloc_obj(*debra);
	if (!debra)
		return NULL;

	debra->nr_threads = max_t(unsigned int, kcds_shard_wq_worker_id_limit(), 1);
	debra->ht = ht;
	debra->ops = ht->ops;
	debra->ctx = ht->ctx;

	debra->global = kvzalloc_objs(*debra->global, debra->nr_threads);
	if (!debra->global)
		goto err_free;

	if (debra_limbo_alloc(debra))
		goto err_free;

	return debra;

err_free:
	kvfree(debra->global);
	kfree(debra);
	return NULL;
}


void kcds_debra_destroy(struct kcds_debra_state *debra)
{
	debra_limbo_destroy(debra);
	kvfree(debra->global);
	kfree(debra);
}


int kcds_debra_tid(const struct kcds_ht *ht)
{
	struct kcds_shard_wq_worker *worker = kcds_shard_wq_current_worker();
	unsigned int id;

	if (WARN_ON_ONCE(!worker))
		return -1;

	id = kcds_shard_wq_worker_id(worker);
	if (unlikely(id >= ht->debra->nr_threads)) {
		pr_warn_ratelimited("kcds_ht: worker %u is not a participant of a table sized for %u\n",
				    id, ht->debra->nr_threads);
		return -1;
	}

	return id;
}


u64 kcds_debra_epoch(const struct kcds_debra_state *debra)
{
	return atomic64_read(&debra->epoch);
}


size_t kcds_debra_mem_usage(const struct kcds_debra_state *debra)
{
	return sizeof(*debra) + debra->nr_threads * sizeof(*debra->global) +
	       debra_limbo_mem_usage(debra);
}

#if IS_ENABLED(CONFIG_KUNIT)
void (*g_kcds_ht_kunit_cell_check)(struct kcds_lf_list_node *cell);

void ht_kunit_cell_reached(struct kcds_lf_list_node *cell)
{
	void (*check)(struct kcds_lf_list_node *cell) = READ_ONCE(g_kcds_ht_kunit_cell_check);

	if (check)
		check(cell);
	KUNIT_STATIC_STUB_REDIRECT(ht_kunit_cell_reached, cell);
}

bool ht_debra_is_active(const struct kcds_ht *ht, unsigned int tid)
{
	return kcds_debra_state_active(READ_ONCE(ht->debra->global[tid].epoch));
}

u32 ht_debra_limbo_cnt(const struct kcds_ht *ht, unsigned int tid)
{
	return READ_ONCE(ht->debra->limbo_map->rec[tid].cells_retired);
}

u32 ht_debra_limbo_total(const struct kcds_ht *ht)
{
	u32 total = 0;
	unsigned int i;

	for (i = 0; i < ht->debra->nr_threads; i++)
		total += ht_debra_limbo_cnt(ht, i);

	return total;
}

bool ht_kunit_reclaim_requests_pending(const struct kcds_ht *ht)
{
	return false;
}
#endif
