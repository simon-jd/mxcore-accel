# Host-side targets. Kernel/QEMU builds go through scripts/ (devbox).
CC ?= cc
CFLAGS ?= -O2 -g -Wall -Wextra -Werror -std=c11
HOSTB := build/host

.PHONY: host-test rtl-test clean-host
host-test: $(HOSTB)/test_mxdot_ref $(HOSTB)/mxdot_tool
	$(HOSTB)/test_mxdot_ref
	$(HOSTB)/mxdot_tool tests/host/sample.vec
	scripts/test-check-serial.sh
	scripts/test-guest-kmemleak.sh
	scripts/test-doc-links.sh
	scripts/test-no-host-paths.sh
	scripts/test-fetch-sources.sh
	scripts/test-h1-checks.sh
	scripts/test-judge-run.sh
	scripts/test-check-all.sh
	scripts/test-pins.sh
	scripts/test-build-qemu.sh
	scripts/test-guest-list.sh
	scripts/check-kernel-style.sh

# The RTL backend against our sample vectors and every H1 vector line at the pinned H1 commit.
# The vector list is a plain assignment so that a failing h1-vectors.sh fails the recipe.
RTL_LIB := build/rtl-backend/libmxdot_rtl.so
rtl-test: $(HOSTB)/mxdot_tool $(RTL_LIB)
	vecs="$$(scripts/h1-vectors.sh)" && $(HOSTB)/mxdot_tool --rtl $(RTL_LIB) tests/host/sample.vec $$vecs

$(HOSTB)/test_mxdot_ref: tests/host/test_mxdot_ref.c qemu-device/mxdot_ref.c qemu-device/mxdot_ref.h
	@mkdir -p $(HOSTB)
	$(CC) $(CFLAGS) -Iqemu-device -o $@ tests/host/test_mxdot_ref.c qemu-device/mxdot_ref.c -lm

$(HOSTB)/mxdot_tool: tests/host/mxdot_tool.c qemu-device/mxdot_ref.c qemu-device/mxdot_ref.h rtl-backend/mxdot_rtl.h
	@mkdir -p $(HOSTB)
	$(CC) $(CFLAGS) -Iqemu-device -o $@ tests/host/mxdot_tool.c qemu-device/mxdot_ref.c -ldl

$(HOSTB)/libmxdot_ref.so: qemu-device/mxdot_ref.c qemu-device/mxdot_ref.h tests/host/mxgemm_ref.c
	@mkdir -p $(HOSTB)
	$(CC) $(CFLAGS) -fPIC -shared -o $@ qemu-device/mxdot_ref.c tests/host/mxgemm_ref.c

$(RTL_LIB): rtl-backend/build.sh rtl-backend/mxdot_rtl.cpp rtl-backend/mxdot_rtl.h scripts/pins.sh
	rtl-backend/build.sh

clean-host:
	rm -rf $(HOSTB)
