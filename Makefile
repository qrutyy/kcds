# SPDX-License-Identifier: GPL-2.0-or-later
#
# Builds kcds.ko against the running kernel, or KDIR. Knobs of kcds.mk can be
# given on the command line:
#
#   make KCDS_MODE=lf KCDS_HT=debra
#   make KDIR=~/linux
#
# Run the suites with KUnit enabled in the kernel: insmod kcds.ko

KDIR ?= /lib/modules/$(shell uname -r)/build

all:
	$(MAKE) -C $(KDIR) M=$(CURDIR) modules

clean:
	$(MAKE) -C $(KDIR) M=$(CURDIR) clean

.PHONY: all clean
