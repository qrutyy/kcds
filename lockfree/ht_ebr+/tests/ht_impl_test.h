#ifndef _KCDS_HT_IMPL_TEST_H
#define _KCDS_HT_IMPL_TEST_H

/* The EBR table (ebr+) for the shared kcds_ht tests: see ht_tests/kcds_kunit_ht.h. */
#include "lockfree/ht_ebr/ht_ebr.h"
#include "lockfree/ht_ebr/ebr.h"
#include "lockfree/ht_ebr/tests/include_static/__static_kunit_kcds_ht.h"

#define KCDS_HT_IMPL_NAME		"ebr+"
#define KCDS_HT_HAS_RECOVERY		0
#define KCDS_HT_OPS_NONPREEMPTIBLE	0
/* the limbo lists are the table's, not a participant's: no buffer is left behind */
#define KCDS_HT_IDLE_BUFFERS		0

/* a participant stalled in its region holds back every cell retired from then on */
#define kcds_ht_test_stall_hook		kcds_ht_kunit_cell_reached

/* the epoch moves once per KCDS_EBR_ADVANCE_FREQ operations, and cells wait two */
#define KCDS_HT_TEST_QUIET_RECLAIM_OPS		(4 * KCDS_EBR_ADVANCE_FREQ)

#define KCDS_HT_TEST_STRESS_RESERVE	0
#define KCDS_HT_TEST_TIGHT_RESERVE	0

#endif /* _KCDS_HT_IMPL_TEST_H */
