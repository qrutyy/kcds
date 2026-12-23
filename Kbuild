# SPDX-License-Identifier: GPL-2.0-or-later
#
# Kbuild of kcds.ko, the module the KUnit suites of kcds run in. See kcds.mk
# for the knobs: make KCDS_MODE=lf KCDS_HT=debra

obj-m := kcds.o

ccflags-y := -std=gnu18 -O2
ccflags-y += -Wall -Wextra -Wformat
ccflags-y += -Wno-missing-field-initializers -Wno-unused-parameter
ccflags-y += -Werror=format-security -Werror=implicit-function-declaration

KCDS_DIR := .
include $(src)/kcds.mk

kcds-y := kcds_module.o $(kcds-objs)
