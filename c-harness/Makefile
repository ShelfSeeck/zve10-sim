ARM_CC ?= $(firstword $(wildcard $(abspath ../../.toolchains/arm-linux-gnueabi-bin/arm-linux-gnueabi-gcc)) arm-linux-gnueabi-gcc)
AARCH64_CC ?= $(firstword $(wildcard $(abspath ../../.toolchains/aarch64-linux-gnu-bin/aarch64-linux-gnu-gcc)) aarch64-linux-gnu-gcc)
HOST_CC ?= gcc
ZVE10_QEMU_DIR ?= $(firstword $(wildcard $(abspath ../third_party/zve10-qemu)) $(abspath ../../zve10-qemu))
VERIFY_ABI ?= ../scripts/verify_arm_abi.py
VERIFY_GUEST_ABI ?= ../scripts/verify_guest_abi.py

OUT_ROOT := ../work/bin
TEST_BIN := $(OUT_ROOT)/test_c_harness

COMMON_HDRS := common/sim_wire.h common/sim_b64.h common/sim_device_rpc.h
GEN1_HDRS   := $(COMMON_HDRS) \
               gen1_astra/gen1_profile_schema.h \
               gen1_astra/sim_transport.h gen1_astra/sim_cam_stack.h \
               gen1_astra/sim_input.h gen1_astra/sim_capture.h gen1_astra/cam_sim.h \
               gen1_astra/ui-raster.h gen1_astra/ui-gemini-raster.h \
               gen1_astra/ui-gemini-backend.h gen1_astra/ui-present.h \
               gen1_astra/ui-slow-clear.h gen1_astra/ui-headless.h
GEN2_HDRS   := $(COMMON_HDRS) gen2_bionz_xr/sim_gen2_bridge.h
GEN3_HDRS   := $(COMMON_HDRS) gen3_bionz_xr2/sim_gen3_bridge.h
MODEL_PROFILES := ../targets/zve10/harness/model_profile.h \
                  ../targets/a7m3/harness/model_profile.h \
                  ../targets/a7c/harness/model_profile.h

GEN1_MODELS := zve10 a7m3 a7c
GEN2_MODELS := a7m4 a7c2 a7cr fx30
GEN3_MODELS := a7m5 a7v

HOST_ASAN_CFLAGS := -O2 -g -fsanitize=address,undefined -Wall -Wextra -Werror
.DEFAULT_GOAL := all

# Legacy default (MODEL unset): build ZV-E10 outputs directly into ../work/bin/
ifeq ($(strip $(MODEL)),)
OUT_DIR := $(OUT_ROOT)

all: $(OUT_DIR)/libuiobserve-sim.so $(OUT_DIR)/libsim-temp-stub.so $(OUT_DIR)/sim-shd $(OUT_DIR)/libmorton_dec.so

$(OUT_DIR)/libuiobserve-sim.so: ui-observe-sim.c gen1_astra/ui-observe-gen1.c $(GEN1_HDRS) ../targets/zve10/harness/model_profile.h
	@command -v $(ARM_CC) >/dev/null 2>&1 || { echo "[ERROR] Missing ARMv7 cross-compiler '$(ARM_CC)'. Install or set ARM_CC=/path/to/arm-linux-gnueabi-gcc." >&2; exit 1; }
	@test -d "$(ZVE10_QEMU_DIR)/source/ui" || { echo "[ERROR] Missing upstream headers at '$(ZVE10_QEMU_DIR)/source/ui'. Run 'git submodule update --init' or set ZVE10_QEMU_DIR=/path/to/zve10-qemu." >&2; exit 1; }
	@mkdir -p $(OUT_DIR)
	$(ARM_CC) -shared -fPIC -O3 -funroll-loops -fomit-frame-pointer -march=armv7-a -mfloat-abi=soft \
		-Wall -Wextra -Wno-unused-variable -Wno-format-truncation \
		-I. -Igen1_astra -Icommon -I$(ZVE10_QEMU_DIR)/source/ui -I$(ZVE10_QEMU_DIR)/source/menu \
		-o $@ ui-observe-sim.c -ldl -lpthread
	python3 $(VERIFY_ABI) $@

$(OUT_DIR)/libsim-temp-stub.so: common/sim_temp_stub.c
	@command -v $(ARM_CC) >/dev/null 2>&1 || { echo "[ERROR] Missing ARMv7 cross-compiler '$(ARM_CC)'. Install or set ARM_CC=/path/to/arm-linux-gnueabi-gcc." >&2; exit 1; }
	@mkdir -p $(OUT_DIR)
	$(ARM_CC) -shared -fPIC -O3 -funroll-loops -fomit-frame-pointer -march=armv7-a -mfloat-abi=soft \
		-Wall -Wextra \
		-o $@ $< -ldl
	python3 $(VERIFY_ABI) $@

$(OUT_DIR)/sim-shd: common/sim_shd.c
	@command -v $(ARM_CC) >/dev/null 2>&1 || { echo "[ERROR] Missing ARMv7 cross-compiler '$(ARM_CC)'. Install or set ARM_CC=/path/to/arm-linux-gnueabi-gcc." >&2; exit 1; }
	@mkdir -p $(OUT_DIR)
	$(ARM_CC) -O2 -march=armv7-a -mfloat-abi=soft \
		-Wall -Wextra \
		-o $@ $<
	python3 $(VERIFY_ABI) $@

else
OUT_DIR := $(OUT_ROOT)/$(MODEL)

ifneq ($(filter $(MODEL),$(GEN1_MODELS)),)
MODEL_PROFILE := ../targets/$(MODEL)/harness/model_profile.h
MODEL_PROFILE_INC := ../../targets/$(MODEL)/harness/model_profile.h
MODEL_UPSTREAM_DIR ?= $(firstword $(wildcard $(abspath ../external/upstreams/$(MODEL)-qemu)) $(wildcard $(abspath ../third_party/$(MODEL)-qemu)) $(wildcard $(abspath ../../$(MODEL)-qemu)) $(ZVE10_QEMU_DIR))

all: $(OUT_DIR)/libuiobserve-sim.so $(OUT_DIR)/libsim-temp-stub.so $(OUT_DIR)/sim-shd $(OUT_ROOT)/libmorton_dec.so

$(OUT_DIR)/libuiobserve-sim.so: gen1_astra/ui-observe-gen1.c $(GEN1_HDRS) $(MODEL_PROFILE)
	@command -v $(ARM_CC) >/dev/null 2>&1 || { echo "[ERROR] Missing ARMv7 cross-compiler '$(ARM_CC)'. Install or set ARM_CC=/path/to/arm-linux-gnueabi-gcc." >&2; exit 1; }
	@test -d "$(MODEL_UPSTREAM_DIR)/source/ui" || { echo "[ERROR] Missing upstream headers at '$(MODEL_UPSTREAM_DIR)/source/ui'. Fetch upstream or set ZVE10_QEMU_DIR=/path/to/zve10-qemu." >&2; exit 1; }
	@mkdir -p $(OUT_DIR)
	$(ARM_CC) -shared -fPIC -O3 -funroll-loops -fomit-frame-pointer -march=armv7-a -mfloat-abi=soft \
		-Wall -Wextra -Wno-unused-variable -Wno-format-truncation \
		-DSIM_GEN1_PROFILE_HEADER='"$(MODEL_PROFILE_INC)"' \
		-I. -Igen1_astra -Icommon -I$(MODEL_UPSTREAM_DIR)/source/ui -I$(MODEL_UPSTREAM_DIR)/source/menu \
		-o $@ gen1_astra/ui-observe-gen1.c -ldl -lpthread
	python3 $(VERIFY_GUEST_ABI) --arch armv7 --max-glibc 2.11 $@

$(OUT_DIR)/libsim-temp-stub.so: common/sim_temp_stub.c
	@command -v $(ARM_CC) >/dev/null 2>&1 || { echo "[ERROR] Missing ARMv7 cross-compiler '$(ARM_CC)'. Install or set ARM_CC=/path/to/arm-linux-gnueabi-gcc." >&2; exit 1; }
	@mkdir -p $(OUT_DIR)
	$(ARM_CC) -shared -fPIC -O3 -funroll-loops -fomit-frame-pointer -march=armv7-a -mfloat-abi=soft \
		-Wall -Wextra \
		-o $@ $< -ldl
	python3 $(VERIFY_GUEST_ABI) --arch armv7 --max-glibc 2.11 $@

$(OUT_DIR)/sim-shd: common/sim_shd.c
	@command -v $(ARM_CC) >/dev/null 2>&1 || { echo "[ERROR] Missing ARMv7 cross-compiler '$(ARM_CC)'. Install or set ARM_CC=/path/to/arm-linux-gnueabi-gcc." >&2; exit 1; }
	@mkdir -p $(OUT_DIR)
	$(ARM_CC) -O2 -march=armv7-a -mfloat-abi=soft \
		-Wall -Wextra \
		-o $@ $<
	python3 $(VERIFY_GUEST_ABI) --arch armv7 --max-glibc 2.11 $@

else ifneq ($(filter $(MODEL),$(GEN2_MODELS)),)
all: $(OUT_DIR)/sim-gen2-agent $(OUT_DIR)/libsim-gen2-preload.so $(OUT_DIR)/sim-shd $(OUT_ROOT)/libmorton_dec.so

$(OUT_DIR)/sim-gen2-agent: gen2_bionz_xr/sim_gen2_agent.c $(GEN2_HDRS)
	@command -v $(AARCH64_CC) >/dev/null 2>&1 || { echo "[ERROR] Missing AArch64 cross-compiler '$(AARCH64_CC)'. Install or set AARCH64_CC=/path/to/aarch64-linux-gnu-gcc." >&2; exit 1; }
	@mkdir -p $(OUT_DIR)
	$(AARCH64_CC) -O2 -Wall -Wextra -I. -Icommon -Igen2_bionz_xr -o $@ $< -lpthread
	python3 $(VERIFY_GUEST_ABI) --arch aarch64 --max-glibc 2.17 $@

$(OUT_DIR)/libsim-gen2-preload.so: gen2_bionz_xr/sim_gen2_preload.c
	@command -v $(AARCH64_CC) >/dev/null 2>&1 || { echo "[ERROR] Missing AArch64 cross-compiler '$(AARCH64_CC)'. Install or set AARCH64_CC=/path/to/aarch64-linux-gnu-gcc." >&2; exit 1; }
	@mkdir -p $(OUT_DIR)
	$(AARCH64_CC) -shared -fPIC -O2 -Wall -Wextra -o $@ $< -ldl -lpthread
	python3 $(VERIFY_GUEST_ABI) --arch aarch64 --max-glibc 2.17 $@

$(OUT_DIR)/sim-shd: common/sim_shd.c
	@command -v $(AARCH64_CC) >/dev/null 2>&1 || { echo "[ERROR] Missing AArch64 cross-compiler '$(AARCH64_CC)'. Install or set AARCH64_CC=/path/to/aarch64-linux-gnu-gcc." >&2; exit 1; }
	@mkdir -p $(OUT_DIR)
	$(AARCH64_CC) -O2 -Wall -Wextra -o $@ $<
	python3 $(VERIFY_GUEST_ABI) --arch aarch64 --max-glibc 2.17 $@

else ifneq ($(filter $(MODEL),$(GEN3_MODELS)),)
all: $(OUT_DIR)/sim-gen3-agent $(OUT_DIR)/sim-shd $(OUT_ROOT)/libmorton_dec.so

$(OUT_DIR)/sim-gen3-agent: gen3_bionz_xr2/sim_gen3_agent.c $(GEN3_HDRS)
	@command -v $(AARCH64_CC) >/dev/null 2>&1 || { echo "[ERROR] Missing AArch64 cross-compiler '$(AARCH64_CC)'. Install or set AARCH64_CC=/path/to/aarch64-linux-gnu-gcc." >&2; exit 1; }
	@mkdir -p $(OUT_DIR)
	$(AARCH64_CC) -O2 -Wall -Wextra -I. -Icommon -Igen3_bionz_xr2 -o $@ $< -lpthread
	python3 $(VERIFY_GUEST_ABI) --arch aarch64 --max-glibc 2.17 $@

$(OUT_DIR)/sim-shd: common/sim_shd.c
	@command -v $(AARCH64_CC) >/dev/null 2>&1 || { echo "[ERROR] Missing AArch64 cross-compiler '$(AARCH64_CC)'. Install or set AARCH64_CC=/path/to/aarch64-linux-gnu-gcc." >&2; exit 1; }
	@mkdir -p $(OUT_DIR)
	$(AARCH64_CC) -O2 -Wall -Wextra -o $@ $<
	python3 $(VERIFY_GUEST_ABI) --arch aarch64 --max-glibc 2.17 $@

else
$(error Unsupported MODEL='$(MODEL)'. Supported: $(GEN1_MODELS) $(GEN2_MODELS) $(GEN3_MODELS))
endif

$(OUT_DIR):
	mkdir -p $(OUT_DIR)
endif

$(OUT_ROOT):
	mkdir -p $(OUT_ROOT)

$(OUT_ROOT)/libmorton_dec.so: common/frame_dec.c | $(OUT_ROOT)
	$(HOST_CC) -shared -fPIC -O3 -march=native -Wall -Wextra -Werror -o $@ $<

test-host: $(OUT_ROOT)/libmorton_dec.so tests/test_c_harness.c common/frame_dec.c common/sim_shd.c $(COMMON_HDRS) $(MODEL_PROFILES) gen2_bionz_xr/sim_gen2_bridge.h gen2_bionz_xr/sim_gen2_agent.c gen2_bionz_xr/sim_gen2_preload.c gen3_bionz_xr2/sim_gen3_bridge.h gen3_bionz_xr2/sim_gen3_agent.c gen1_astra/ui-raster.h gen1_astra/ui-present.h gen1_astra/sim_cam_stack.h | $(OUT_ROOT)
	$(HOST_CC) $(HOST_ASAN_CFLAGS) -I. -Icommon -o $(TEST_BIN) tests/test_c_harness.c -lpthread -lm
	$(TEST_BIN)

clean:
	rm -f $(OUT_ROOT)/*.so $(OUT_ROOT)/sim-shd $(OUT_ROOT)/test_c_harness
	rm -rf $(foreach m,$(GEN1_MODELS) $(GEN2_MODELS) $(GEN3_MODELS),$(OUT_ROOT)/$(m))

.PHONY: all clean test-host
