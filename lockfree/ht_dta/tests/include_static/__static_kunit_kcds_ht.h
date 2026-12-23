#ifndef _KCDS__STATIC_KUNIT_KCDS_HT_H
#define _KCDS__STATIC_KUNIT_KCDS_HT_H

#include <linux/types.h>

struct kcds_ht_cell;

/* Not static in any build: dta.c defines it, ht_dta.c calls it. */
void kcds_ht_kunit_cell_reached(struct kcds_ht_cell *cell);

#if IS_ENABLED(CONFIG_KUNIT)

/* These functions are static outside KUnit builds. */
void kcds_ht_kunit_anchor_dropped(struct kcds_ht_cell *anchor);
void kcds_ht_kunit_cell_linking(struct kcds_ht_cell *cell);
void kcds_ht_kunit_record_flags_read(unsigned int tid);
void kcds_ht_kunit_begin_computed(unsigned int tid);

/* not a function: a hook that KUnit sets, see dta.c */
extern void (*g_kcds_ht_kunit_cell_check)(struct kcds_ht_cell *cell);

struct kcds_ht;

bool kcds_ht_kunit_participant_holds_anchor(const struct kcds_ht *ht, unsigned int tid);
bool kcds_ht_kunit_participant_is_suspected(const struct kcds_ht *ht, unsigned int tid);
u64 kcds_ht_kunit_recovery_aborts(const struct kcds_ht *ht);
u64 kcds_ht_kunit_recovery_walked(const struct kcds_ht *ht);
bool kcds_ht_kunit_reclaim_requests_pending(const struct kcds_ht *ht);

#endif /* CONFIG_KUNIT */
#endif /* _KCDS__STATIC_KUNIT_KCDS_HT_H */
