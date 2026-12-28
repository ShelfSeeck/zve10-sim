.PHONY: all build sdcard clean distclean test test-c test-e2e models doctor

MODEL ?= zve10

all: build sdcard

build:
ifeq ($(MODEL),zve10)
	$(MAKE) -C c-harness
else
	$(MAKE) -C c-harness MODEL=$(MODEL)
endif

sdcard:
	python3 scripts/make_sd_card.py

test-c:
	$(MAKE) -C c-harness test-host

models:
	python3 sim.py models

doctor:
	python3 sim.py doctor

test: test-c
	python3 -m py_compile sim.py web/server.py bin/sim-cam.py simcore/*.py scripts/*.py targets/*/adapter.py tests/e2e_verify.py tests/test_simcore.py tests/test_sim_cam.py tests/test_targets.py tests/test_resources.py tests/test_camera_stack.py
	python3 -m unittest tests/test_simcore.py tests/test_sim_cam.py tests/test_targets.py tests/test_resources.py tests/test_camera_stack.py -v
	node --check web/app.js web/js/*.js
	node tests/test_web_input.mjs

test-e2e:
	python3 tests/e2e_verify.py --model $(MODEL)

clean:
	$(MAKE) -C c-harness clean
	rm -rf work/sd_card work/sd_card.img work/initramfs-sim work/sim.cpio work/sim.cpio.tmp work/nand.ext2 work/.stage_meta.json work/.fs_overlay_manifest.json work/qemu-stderr.log

distclean: clean
	rm -rf work/nand work/models
