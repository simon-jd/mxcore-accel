# Host-side targets. Kernel/QEMU builds go through scripts/ (devbox).
CC ?= cc
CFLAGS ?= -O2 -g -Wall -Wextra -Werror -std=c11
HOSTB := build/host

.PHONY: host-test clean-host
host-test: $(HOSTB)/test_mxdot_ref $(HOSTB)/mxdot_tool
	$(HOSTB)/test_mxdot_ref
	$(HOSTB)/mxdot_tool tests/host/sample.vec

$(HOSTB)/test_mxdot_ref: tests/host/test_mxdot_ref.c qemu-device/mxdot_ref.c qemu-device/mxdot_ref.h
	@mkdir -p $(HOSTB)
	$(CC) $(CFLAGS) -Iqemu-device -o $@ tests/host/test_mxdot_ref.c qemu-device/mxdot_ref.c -lm

$(HOSTB)/mxdot_tool: tests/host/mxdot_tool.c qemu-device/mxdot_ref.c qemu-device/mxdot_ref.h
	@mkdir -p $(HOSTB)
	$(CC) $(CFLAGS) -Iqemu-device -o $@ tests/host/mxdot_tool.c qemu-device/mxdot_ref.c

$(HOSTB)/libmxdot_ref.so: qemu-device/mxdot_ref.c qemu-device/mxdot_ref.h tests/host/mxgemm_ref.c
	@mkdir -p $(HOSTB)
	$(CC) $(CFLAGS) -fPIC -shared -o $@ qemu-device/mxdot_ref.c tests/host/mxgemm_ref.c

clean-host:
	rm -rf $(HOSTB)
