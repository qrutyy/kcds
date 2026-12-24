# SPDX-License-Identifier: GPL-2.0-or-later
#
# kcds.mk: Kbuild fragment of kcds. Include it from the Kbuild of a module
# and link the result:
#
#   KCDS_DIR := kcds                       # where kcds lives, relative to this Kbuild
#   include $(src)/$(KCDS_DIR)/kcds.mk
#   mymod-objs += $(kcds-objs)             # ccflags-y is extended by the fragment
#
# Knobs, given before the include or on the command line:
#
#   KCDS_DIR    kcds directory relative to the including Kbuild (default: .)
#   KCDS_MODE   lf   lock-free structures (default)
#               sy   lock-based structures
#   KCDS_HT     lock-free hash table, only for KCDS_MODE=lf:
#                 dta    DtA, reclamation with recovery of stalled participants
#                 ebr    EBR, limbo lists of every participant its own
#                 ebr+   EBR, three limbo lists shared by the whole table
#                 debra  DEBRA, incremental scans and per-worker limbo lists
#   KCDS_TESTS  y    build the KUnit suites when the kernel has KUnit (default)
#               n    never build them
#
# Sources including kcds headers use paths from the kcds root, for example
# "lockfree/skiplist.h"; the one hash table picked by KCDS_HT is reachable
# through the header named by the KCDS_HT_IMPL_H macro.

KCDS_DIR   ?= .
KCDS_MODE  ?= lf
KCDS_HT    ?= dta
KCDS_TESTS ?= y

kcds-root := $(KCDS_DIR)

ccflags-y += -I$(src)/$(kcds-root)

# ---------------------------------------------------------------------------
# Lock-free structures
# ---------------------------------------------------------------------------

ifeq ($(KCDS_MODE), lf)

kcds-dir := $(kcds-root)/lockfree
kcds-ht-dir := $(kcds-dir)/ht_$(KCDS_HT)

ifeq ($(KCDS_HT), dta)
kcds-ht-hdr := $(kcds-ht-dir)/ht_dta.h
kcds-ht-impl := $(addprefix $(kcds-ht-dir)/, dta.o ht_dta.o)
kcds-ht-tests := $(kcds-ht-dir)/tests/suites/kunit_kcds_dta_reg.o

else ifeq ($(KCDS_HT), ebr)
kcds-ht-hdr := $(kcds-ht-dir)/ht_ebr.h
kcds-ht-impl := $(addprefix $(kcds-ht-dir)/, ebr.o ht_ebr.o ebr_local.o)
kcds-ht-tests := $(kcds-ht-dir)/tests/suites/kunit_kcds_ebr_reg.o

else ifeq ($(KCDS_HT), ebr+)
# The table and the epochs are the ones of ebr, only the limbo lists differ.
kcds-ebr-dir := $(kcds-dir)/ht_ebr
kcds-ht-hdr := $(kcds-ebr-dir)/ht_ebr.h
kcds-ht-impl := $(addprefix $(kcds-ebr-dir)/, ebr.o ht_ebr.o) $(kcds-ht-dir)/ebr_global.o
kcds-ht-tests := $(kcds-ebr-dir)/tests/suites/kunit_kcds_ebr_reg.o
ccflags-y += -DKCDS_HT_EBR_GLOBAL

else ifeq ($(KCDS_HT), debra)
kcds-ht-hdr := $(kcds-ht-dir)/ht_debra.h
kcds-ht-impl := $(addprefix $(kcds-ht-dir)/, debra.o ht_debra.o)
kcds-ht-tests := $(kcds-ht-dir)/tests/suites/kunit_kcds_debra_reg.o

else
$(error Invalid KCDS_HT "$(KCDS_HT)": use dta, ebr, ebr+ or debra)
endif

# The workers the participants of the hash table run on: kwq, a git submodule.
KWQ_DIR := $(kcds-root)/wq
include $(src)/$(KWQ_DIR)/kwq.mk

# The suites every implementation runs, compiled against the one picked
# through its tests/ht_impl_test.h, and the cases of its own mechanism.
kcds-tests := $(kcds-dir)/ht_tests/kcds_kunit_ht.o
kcds-tests += $(addprefix $(kcds-dir)/ht_tests/suites/, \
		kunit_kcds_ht_reg.o kunit_kcds_ht_stress.o kunit_kcds_ht_perf.o)
kcds-tests += $(kcds-ht-dir)/tests/ht_impl_test.o $(kcds-ht-tests)

kcds-objs := $(kcds-dir)/lf_list.o $(kwq-objs) $(kcds-ht-impl)
ccflags-y += -DKCDS_HT_IMPL_H='"$(patsubst $(kcds-root)/%,%,$(kcds-ht-hdr))"'
ccflags-y += -I$(src)/$(kcds-ht-dir)/tests

# ---------------------------------------------------------------------------
# Lock-based structures
# ---------------------------------------------------------------------------

else ifeq ($(KCDS_MODE), sy)

kcds-dir := $(kcds-root)/blocking
kcds-objs := $(kcds-dir)/hashtable.o
kcds-tests :=

else
$(error Invalid KCDS_MODE "$(KCDS_MODE)": use lf or sy)
endif

# ---------------------------------------------------------------------------
# What both modes share: the ordered structures, KUnit suites
# ---------------------------------------------------------------------------

kcds-objs += $(addprefix $(kcds-dir)/, btree_utils.o skiplist.o rbtree.o)
ccflags-y += -I$(src)/$(kcds-dir)

ifneq ($(CONFIG_KUNIT),)
ifneq ($(KCDS_TESTS), n)
kcds-objs += $(kcds-tests)
endif
endif
