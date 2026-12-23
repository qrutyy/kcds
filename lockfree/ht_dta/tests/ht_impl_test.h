#ifndef _KCDS_HT_IMPL_TEST_H
#define _KCDS_HT_IMPL_TEST_H

/* The DtA table for the shared kcds_ht tests: see ht_tests/kcds_kunit_ht.h. */
#include "lockfree/ht_dta/ht_dta.h"
#include "lockfree/ht_dta/dta.h"
#include "lockfree/ht_dta/tests/include_static/__static_kunit_kcds_ht.h"

#define KCDS_HT_IMPL_NAME		"dta"
#define KCDS_HT_HAS_RECOVERY		1
#define KCDS_HT_OPS_NONPREEMPTIBLE	0

/* a participant stalled past its anchor holds back reclamation until recovered */
#define kcds_ht_test_stall_hook		kcds_ht_kunit_anchor_dropped

/* Cells node_copy() may take on top of the pool, as a real consumer keeps. */
#define KCDS_HT_TEST_RECOVERY_RESERVE	(4 * KCDS_DTA_SPARE_LIMIT)
#define KCDS_HT_TEST_STRESS_RESERVE	KCDS_HT_TEST_RECOVERY_RESERVE
#define KCDS_HT_TEST_TIGHT_RESERVE	KCDS_DTA_SPARE_CELLS

#endif /* _KCDS_HT_IMPL_TEST_H */
