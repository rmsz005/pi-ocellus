# ocellus: camera server for the Raspberry Pi.
#
#   make ci            every CI job, in parallel, here (scripts/ci.sh; GitHub's CI is manual-only)
#   make test          unit tests (native, any C++17 compiler)
#   make test-asan     the unit tests under AddressSanitizer + UndefinedBehaviorSanitizer
#   make bench         time the fixed-size preview here; make build-bench: the Pi's binary
#   make sysroot-debs  the Pi's headers/libs into .sysroot, from the Raspbian +
#                      Raspberry Pi archives (once; no Pi needed)
#   make build         cross-compile for the Pi (ARMv6 hard-float, clang in Docker)
#   make deploy        build, copy to $(PI), restart the service
#
# The compile rules below also build natively on a Pi (needs g++, pkg-config,
# libcamera-dev, libjpeg-dev): `make ocellus`.

# ---- Compiling (natively, or inside the cross-compiler image) ----------------
CXX ?= g++
BUILD ?= build
CXXFLAGS ?= -O2 -g0
CXXFLAGS += -std=c++17 -Wall -Wextra -I$(BUILD) $(shell pkg-config --cflags libcamera 2>/dev/null)
LDLIBS = $(shell pkg-config --libs libcamera 2>/dev/null) -ljpeg -lpthread
# Version baked into ocellus (STATUS, ocellus -version): releases pass the tag,
# local builds describe the checkout.
VERSION ?= $(shell git describe --tags --always --dirty 2>/dev/null || echo dev)

SRCS = src/main.cpp src/protocol.cpp src/camera.cpp src/controls.cpp src/exposure_seed.cpp src/seed_table.cpp src/live_stamp.cpp \
       src/still.cpp src/focus_assist.cpp src/tracker.cpp src/frame_io.cpp src/m2m.cpp src/swjpeg.cpp \
       src/focus.cpp src/stamp.cpp src/resample.cpp src/still_path.cpp src/tuning_file.cpp
OBJS = $(SRCS:src/%.cpp=$(BUILD)/%.o)

ocellus: $(OBJS)
	$(CXX) $(LDFLAGS) -o $@ $^ $(LDLIBS)

$(BUILD)/%.o: src/%.cpp src/*.h
	@mkdir -p $(BUILD)
	$(CXX) $(CXXFLAGS) -c -o $@ $<

# The version lives in a generated header, rewritten only when it changes, so
# a new version rebuilds protocol.o and nothing else.
$(BUILD)/protocol.o: $(BUILD)/version.h
$(BUILD)/version.h: FORCE
	@mkdir -p $(BUILD)
	@echo '#define OCELLUS_VERSION "$(VERSION)"' > $@.tmp
	@cmp -s $@.tmp $@ && rm $@.tmp || mv $@.tmp $@

# ---- Tests ------------------------------------------------------------------
# The pure parts (focus measurement, tracking, timestamp drawing, the exposure
# seed file) need no camera.
TEST_CXX ?= c++
TEST_FLAGS ?= -O2
ci:
	scripts/ci.sh

test:
	@d=$$(mktemp -d) && \
	  $(TEST_CXX) -std=c++17 $(TEST_FLAGS) -Wall -Wextra -o $$d/focus_test src/focus_test.cpp src/focus.cpp && $$d/focus_test && \
	  $(TEST_CXX) -std=c++17 $(TEST_FLAGS) -Wall -Wextra -o $$d/stamp_test src/stamp_test.cpp src/stamp.cpp && $$d/stamp_test && \
	  $(TEST_CXX) -std=c++17 $(TEST_FLAGS) -Wall -Wextra -o $$d/tracker_test src/tracker_test.cpp src/tracker.cpp src/focus.cpp && $$d/tracker_test && \
	  $(TEST_CXX) -std=c++17 $(TEST_FLAGS) -Wall -Wextra -o $$d/seed_table_test src/seed_table_test.cpp src/seed_table.cpp && $$d/seed_table_test && \
	  $(TEST_CXX) -std=c++17 $(TEST_FLAGS) -Wall -Wextra -o $$d/log_test src/log_test.cpp && $$d/log_test && \
	  $(TEST_CXX) -std=c++17 $(TEST_FLAGS) -Wall -Wextra -o $$d/camera_wait_test src/camera_wait_test.cpp && $$d/camera_wait_test && \
	  $(TEST_CXX) -std=c++17 $(TEST_FLAGS) -Wall -Wextra -o $$d/resample_test src/resample_test.cpp src/resample.cpp && $$d/resample_test && \
	  $(TEST_CXX) -std=c++17 $(TEST_FLAGS) -Wall -Wextra -o $$d/still_path_test src/still_path_test.cpp src/still_path.cpp && $$d/still_path_test && \
	  $(TEST_CXX) -std=c++17 $(TEST_FLAGS) -Wall -Wextra -o $$d/tuning_file_test src/tuning_file_test.cpp src/tuning_file.cpp && $$d/tuning_file_test; \
	  rc=$$?; rm -rf $$d; exit $$rc

test-asan:
	$(MAKE) test TEST_FLAGS="-O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all"

# Times the fixed-size preview against today's path (tools/resample-bench). The
# JPEG encoder is libjpeg, so it needs the same -ljpeg as ocellus itself.
BENCH_SRCS = tools/resample-bench/main.cpp src/resample.cpp src/swjpeg.cpp
$(BUILD)/resample-bench: $(BENCH_SRCS) src/*.h
	@mkdir -p $(BUILD)
	$(CXX) $(CXXFLAGS) $(LDFLAGS) -o $@ $(BENCH_SRCS) -ljpeg
bench: $(BUILD)/resample-bench
	$(BUILD)/resample-bench $(BENCH_RUNS)
BENCH_RUNS ?= 15

# ---- Cross-compiling for the Pi (Docker) ------------------------------------
PI ?= root@pi
# GitHub repository the release targets download from.
REPO ?= rmsz005/pi-ocellus
# Pi Zero: ARMv6 with VFP, hard float, ARM (not Thumb) code.
CROSS_CXX := clang++ --target=arm-linux-gnueabihf -march=armv6kz -mfpu=vfp -mfloat-abi=hard -marm --sysroot=/sysroot
# The Pi's headers/libs: a directory (make sysroot-debs, the default) or the
# ocellus-sysroot Docker volume copied from a Pi (make sysroot-pi, SYSROOT=ocellus-sysroot).
SYSROOT ?= $(CURDIR)/.sysroot
DOCKER := docker run --rm -v $(SYSROOT):/sysroot:ro -v $(CURDIR):/src \
	-e PKG_CONFIG_SYSROOT_DIR=/sysroot -e PKG_CONFIG_LIBDIR=/sysroot/usr/lib/arm-linux-gnueabihf/pkgconfig ocellus-cross

cross-image:
	docker build -q -t ocellus-cross cross

sysroot-debs:
	mkdir -p .sysroot
	docker run --rm -v $(CURDIR)/cross:/cross:ro -v $(CURDIR)/.sysroot:/out debian:trixie-slim /cross/debs-sysroot.sh /out

# Alternatively, copy them from a Pi (re-run after upgrading libcamera there).
sysroot-pi:
	PI=$(PI) cross/sync-sysroot.sh

build: cross-image
	$(DOCKER) make -j"$$(nproc)" ocellus CXX="$(CROSS_CXX)" LDFLAGS=-fuse-ld=lld BUILD=build-cross VERSION=$(VERSION)

# The benchmark for the Pi: build-cross/resample-bench (copy it there and run it).
build-bench: cross-image
	$(DOCKER) make -j"$$(nproc)" build-cross/resample-bench CXX="$(CROSS_CXX)" LDFLAGS=-fuse-ld=lld BUILD=build-cross

# ---- Installing on a Pi -----------------------------------------------------
# Installs the binary, the systemd unit and the udev rule. ocellus runs as its
# own system user `ocellus` (group ocellus, also in video); clients join group
# ocellus to reach the socket. Safe to run again.
OCELLUS_BIN ?= ocellus
install:
	@s=$$(mktemp -d) && trap 'rm -rf $$s' EXIT && cp $(OCELLUS_BIN) $$s/ocellus && \
	  tar -cf - deploy -C $$s ocellus | ssh $(PI) 'set -e; d=$$(mktemp -d); trap "rm -rf $$d" EXIT; tar -xf - -C $$d; cd $$d; sh deploy/pi/install.sh ./ocellus'

# Installs a published release: make deploy-release VERSION=v1.2.3
deploy-release:
	@case "$(VERSION)" in v[0-9]*.[0-9]*.[0-9]*) ;; *) echo "usage: make deploy-release VERSION=vX.Y.Z"; exit 2;; esac
	rm -rf .release/$(VERSION) && mkdir -p .release/$(VERSION)
	gh release download $(VERSION) -R $(REPO) -D .release/$(VERSION) -p ocellus-linux-armv6 -p SHA256SUMS
	cd .release/$(VERSION) && shasum -a 256 -c SHA256SUMS
	@want=$$(grep " ocellus-linux-armv6$$" .release/$(VERSION)/SHA256SUMS | cut -d' ' -f1); \
	if ssh $(PI) 'sha256sum /usr/local/bin/ocellus 2>/dev/null' | grep -q "^$$want "; then echo "ocellus: unchanged, skipped"; \
	else $(MAKE) install OCELLUS_BIN=.release/$(VERSION)/ocellus-linux-armv6; fi
	ssh $(PI) /usr/local/bin/ocellus -version

deploy: build install

# Ships the pending release to the Pi now, without waiting for GitHub's
# build: merges the release PR, builds the tag here (the same bytes CI
# builds), installs it and runs tintype's end-to-end checks. See tools/release.sh.
release:
	tools/release.sh

# Confirms the Pi runs exactly the binary GitHub published for VERSION
# (once its build is done; waits for it up to 10 minutes). A mismatch means
# the cross-compiler image here is older or newer than CI's:
# docker build --pull --no-cache -t ocellus-cross cross, then make deploy-release.
release-check:
	@case "$(VERSION)" in v[0-9]*.[0-9]*.[0-9]*) ;; *) echo "usage: make release-check VERSION=vX.Y.Z"; exit 2;; esac
	@for i in $$(seq 120); do gh release view $(VERSION) -R $(REPO) --json assets -q '.assets[].name' 2>/dev/null | grep -qx SHA256SUMS && break; sleep 5; done
	@want=$$(gh release download $(VERSION) -R $(REPO) -p SHA256SUMS -O - | grep " ocellus-linux-armv6$$" | cut -d' ' -f1); \
	have=$$(ssh $(PI) 'sha256sum /usr/local/bin/ocellus' | cut -d' ' -f1); \
	if [ -n "$$want" ] && [ "$$want" = "$$have" ]; then echo "ocellus $(VERSION): the Pi runs the published binary ($$(echo $$want | cut -c1-16)…)"; \
	else echo "ocellus $(VERSION): the Pi's binary ($$(echo $$have | cut -c1-16)…) isn't the published one ($$(echo $$want | cut -c1-16)…): make deploy-release VERSION=$(VERSION)"; exit 1; fi

# Commit messages are checked locally too (Conventional Commits, see README).
hooks:
	git config core.hooksPath .githooks

clean:
	rm -rf build build-cross ocellus

.PHONY: test test-asan bench build-bench cross-image sysroot-debs sysroot-pi build install deploy deploy-release release release-check hooks clean FORCE
FORCE:
