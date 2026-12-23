#ifndef KUNIT_H
#define KUNIT_H

#define KCDS_KTEST(name) (kcds_kunit_test_##name)
#define KCDS_KUNIT_CASE(name) KUNIT_CASE(KCDS_KTEST(name))
#define KCDS_KUNIT_CASE_SLOW(name) KUNIT_CASE_SLOW(KCDS_KTEST(name))
#endif
