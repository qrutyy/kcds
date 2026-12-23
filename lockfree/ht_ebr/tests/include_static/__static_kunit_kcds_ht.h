/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef _KCDS__STATIC_KUNIT_KCDS_HT_EBR_H
#define _KCDS__STATIC_KUNIT_KCDS_HT_EBR_H

#include <linux/types.h>

#if IS_ENABLED(CONFIG_KUNIT)

struct kcds_ht_cell;
struct kcds_ht;

void kcds_ht_kunit_cell_linking(struct kcds_ht_cell *cell);

/* not functions: hooks that KUnit sets, see ebr.c */
extern void (*g_kcds_ht_kunit_cell_check)(struct kcds_ht_cell *cell);
extern void (*g_kcds_ht_ebr_scanned)(struct kcds_ht *ht, u64 e);

bool kcds_ht_ebr_is_active(const struct kcds_ht *ht, unsigned int tid);
u32 kcds_ht_ebr_limbo_total(const struct kcds_ht *ht);
bool kcds_ht_kunit_reclaim_requests_pending(const struct kcds_ht *ht);
/* ht=ebr only: the limbo lists of one participant */
u32 kcds_ht_ebr_limbo_cnt(const struct kcds_ht *ht, unsigned int tid);

#endif /* CONFIG_KUNIT */
#endif /* _KCDS__STATIC_KUNIT_KCDS_HT_EBR_H */
