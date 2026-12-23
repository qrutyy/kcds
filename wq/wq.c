// SPDX-License-Identifier: GPL-2.0-or-later

#include <linux/cpumask.h>
#include <linux/err.h>
#include <linux/slab.h>

#include "wq/wq.h"

struct kcds_wq *kcds_wq_create(enum kcds_wq_mode mode, const char *name)
{
	struct kcds_wq *wq;
	int rc;

	if (mode != KCDS_WQ_MODE_PINNED && mode != KCDS_WQ_MODE_HYBRID)
		return ERR_PTR(-EINVAL);

	wq = kzalloc(sizeof(*wq), GFP_KERNEL);
	if (!wq)
		return ERR_PTR(-ENOMEM);

	wq->mode = mode;

	if (mode == KCDS_WQ_MODE_PINNED) {
		wq->shard = kcds_shard_wq_create(0, cpu_online_mask, "%s", name);
		if (IS_ERR(wq->shard)) {
			rc = PTR_ERR(wq->shard);
			goto free_wq;
		}
	}

	if (mode == KCDS_WQ_MODE_POOL || mode == KCDS_WQ_MODE_HYBRID) {
		wq->pool = kcds_pool_wq_create(0, cpu_online_mask, "%s", name);
		if (IS_ERR(wq->pool)) {
			rc = PTR_ERR(wq->pool);
			goto destroy_shard;
		}
	}

	return wq;

destroy_shard:
	kcds_shard_wq_destroy(wq->shard);
free_wq:
	kfree(wq);
	return ERR_PTR(rc);
}

void kcds_wq_destroy(struct kcds_wq *wq)
{
	if (IS_ERR_OR_NULL(wq))
		return;

	/* the pool may still queue shard jobs, so it goes first */
	kcds_pool_wq_destroy(wq->pool);
	kcds_shard_wq_destroy(wq->shard);
	kfree(wq);
}
