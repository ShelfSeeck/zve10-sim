.PHONY: all build sdcard clean test test-e2e

all: build sdcard

build:
	$(MAKE) -C c-harness

sdcard:
	python3 scripts/make_sd_card.py

test:
	python3 -m py_compile sim.py web/server.py bin/sim-cam.py simcore/*.py scripts/*.py tests/e2e_verify.py tests/test_simcore.py tests/test_sim_cam.py
	python3 -m unittest tests/test_simcore.py tests/test_sim_cam.py -v
	node --check web/app.js web/js/*.js
	node tests/test_web_input.mjs

test-e2e:
	python3 tests/e2e_verify.py

clean:
	$(MAKE) -C c-harness clean
	rm -rf work/sd_card work/sd_card.img work/initramfs-sim work/sim.cpio work/sim.cpio.tmp work/nand work/nand.ext2 work/.stage_meta.json work/.fs_overlay_manifest.json work/qemu-stderr.log
