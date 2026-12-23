/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef _KCDS__STATIC_KUNIT_KCDS_HT_DEBRA_H
#define _KCDS__STATIC_KUNIT_KCDS_HT_DEBRA_H

#include <linux/types.h>

#if IS_ENABLED(CONFIG_KUNIT)

struct kcds_lf_list_node;
struct kcds_ht;

void ht_kunit_cell_linking(struct kcds_lf_list_node *cell);

/* not functions: hooks that KUnit sets, see debra.c */
extern void (*g_kcds_ht_kunit_cell_check)(struct kcds_lf_list_node *cell);

bool ht_debra_is_active(const struct kcds_ht *ht, unsigned int tid);
u32 ht_debra_limbo_total(const struct kcds_ht *ht);
bool ht_kunit_reclaim_requests_pending(const struct kcds_ht *ht);
/* the limbo bags of one participant */
u32 ht_debra_limbo_cnt(const struct kcds_ht *ht, unsigned int tid);

#endif /* CONFIG_KUNIT */
#endif /* _KCDS__STATIC_KUNIT_KCDS_HT_DEBRA_H */
