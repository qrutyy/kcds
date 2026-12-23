#ifndef _KCDS_HT_IMPL_TEST_H
#define _KCDS_HT_IMPL_TEST_H

/* The DEBRA table (debra) for the shared kcds_ht tests: see ht_tests/kcds_kunit_ht.h. */
#include "lockfree/ht_debra/ht_debra.h"
#include "lockfree/ht_debra/debra.h"
#include "lockfree/ht_debra/tests/include_static/__static_kunit_kcds_ht.h"

#define KCDS_HT_IMPL_NAME		"debra"
#define KCDS_HT_HAS_RECOVERY		0
#define KCDS_HT_OPS_NONPREEMPTIBLE	0

/*
 * Reclamation runs only in the retirer's own operations, when the epoch has
 * moved: never at the end of an operation that ran out of cells, and never on
 * behalf of a participant that went idle.
 */
#define KCDS_HT_RECLAIM_ON_DEMAND	0

/*
 * A cell waits three rotations, each costing max(nr_threads, INCR) operations,
 * so a stress run holds an order of magnitude more cells than an ebr one.
 */
#define KCDS_HT_TEST_POOL_PER_JOB	2048

/* a participant stalled in its region holds back every cell retired from then on */
#define kcds_ht_test_stall_hook		kcds_ht_kunit_cell_reached

/*
 * The epoch moves once every max(nr_threads, KCDS_INCR_THRESHOLD) checks, and a
 * cell waits three rotations, so a quiet table needs that many operations four
 * times over. nr_threads is the participant limit of the table, not a constant.
 */
struct kcds_ht_test_ctx;
long kcds_ht_test_quiet_ops(const struct kcds_ht_test_ctx *ctx);

#define KCDS_HT_TEST_QUIET_RECLAIM_OPS	kcds_ht_test_quiet_ops(ctx)

#define KCDS_HT_TEST_STRESS_RESERVE	0
#define KCDS_HT_TEST_TIGHT_RESERVE	0

#endif /* _KCDS_HT_IMPL_TEST_H */
