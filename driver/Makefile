# Out-of-tree build against the devbox kernel build (scripts/build-kernel.sh).
#   make -C driver FLAVOR=kasan|kcsan        -> build/driver-$(FLAVOR)/mxcore_accel.ko
# Run inside the devbox (scripts/build-driver.sh does that).
FLAVOR ?= kasan
ROOT := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/..)
KDIR ?= $(ROOT)/build/linux-$(FLAVOR)
MO_DIR := $(ROOT)/build/driver-$(FLAVOR)

all:
	mkdir -p $(MO_DIR)
	$(MAKE) -C $(KDIR) M=$(ROOT)/driver MO=$(MO_DIR) modules

clean:
	rm -rf $(MO_DIR)

.PHONY: all clean
