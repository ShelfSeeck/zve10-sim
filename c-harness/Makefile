ARM_CC ?= $(firstword $(wildcard $(abspath ../../.toolchains/arm-linux-gnueabi-bin/arm-linux-gnueabi-gcc)) arm-linux-gnueabi-gcc)
HOST_CC ?= gcc
ZVE10_QEMU_DIR ?= $(firstword $(wildcard $(abspath ../third_party/zve10-qemu)) $(abspath ../../zve10-qemu))
VERIFY_ABI ?= ../scripts/verify_arm_abi.py

OUT_DIR := ../work/bin
HARNESS_HDRS := sim_transport.h sim_wire.h sim_b64.h sim_input.h \
                sim_device_rpc.h sim_capture.h cam_sim.h \
                ui-raster.h ui-gemini-raster.h ui-gemini-backend.h \
                ui-present.h ui-slow-clear.h ui-headless.h

all: $(OUT_DIR)/libuiobserve-sim.so $(OUT_DIR)/libsim-temp-stub.so $(OUT_DIR)/sim-shd $(OUT_DIR)/libmorton_dec.so

$(OUT_DIR):
	mkdir -p $(OUT_DIR)

$(OUT_DIR)/libuiobserve-sim.so: ui-observe-sim.c $(HARNESS_HDRS) | $(OUT_DIR)
	$(ARM_CC) -shared -fPIC -O3 -funroll-loops -fomit-frame-pointer -march=armv7-a -mfloat-abi=soft \
		-Wall -Wextra -Wno-unused-variable -Wno-format-truncation \
		-I. -I$(ZVE10_QEMU_DIR)/source/ui -I$(ZVE10_QEMU_DIR)/source/menu \
		-o $@ ui-observe-sim.c -ldl -lpthread
	python3 $(VERIFY_ABI) $@

$(OUT_DIR)/libsim-temp-stub.so: sim_temp_stub.c | $(OUT_DIR)
	$(ARM_CC) -shared -fPIC -O3 -funroll-loops -fomit-frame-pointer -march=armv7-a -mfloat-abi=soft \
		-Wall -Wextra \
		-o $@ $< -ldl
	python3 $(VERIFY_ABI) $@

$(OUT_DIR)/sim-shd: sim_shd.c | $(OUT_DIR)
	$(ARM_CC) -O2 -march=armv7-a -mfloat-abi=soft \
		-Wall -Wextra \
		-o $@ $<
	python3 $(VERIFY_ABI) $@

$(OUT_DIR)/libmorton_dec.so: morton_dec.c | $(OUT_DIR)
	$(HOST_CC) -shared -fPIC -O3 -march=native -Wall -Wextra -o $@ $<

clean:
	rm -f $(OUT_DIR)/*.so $(OUT_DIR)/sim-shd

.PHONY: all clean
