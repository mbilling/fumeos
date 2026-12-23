# Two builds of the same source: BOOTX64.EFI for PCs (nasm), BOOTAA64.EFI for 64-bit ARM
# (tools/arm.py, which needs the ARM binutils: it runs in the container). One stick carries both.
# Everything that boots runs in a container.
SRC = $(wildcard src/*) $(wildcard certs/*)
BOX = docker run --rm -v "$(CURDIR)":/w -e NIC -e FW -e ARCH fumeos-box

build/BOOTX64.EFI: $(SRC)
	@mkdir -p build
	cd src && nasm -f bin -o ../$@ fumeos.asm
	@ls -l $@

build/BOOTAA64.EFI: $(SRC) tools/arm.py
	@mkdir -p build
	@if command -v aarch64-linux-gnu-as >/dev/null; then cd src && python3 ../tools/arm.py fumeos.asm ../$@; \
	 else $(MAKE) -s box >/dev/null && $(BOX) sh -c 'cd src && python3 ../tools/arm.py fumeos.asm ../$@'; fi
	@ls -l $@

usb: build/BOOTX64.EFI build/BOOTAA64.EFI      ## make the stick, or update fumeos on it and keep everything else
	@test -z "$$(docker ps -q -f name='^fumeos-run' 2>/dev/null)" || \
	  { echo "fumeos is running from build/fumeos.img: quit it first (Ctrl-C in its terminal)"; exit 1; }
	@python3 tools/mkusb.py build/BOOTX64.EFI build/fumeos.img build/BOOTAA64.EFI

box:
	docker build -q -t fumeos-box - < Dockerfile

PORT ?= 6080
run: usb box      ## boot the stick: text here, the machine's screen in a browser. Ctrl-C quits
	@pw=$$(openssl rand -hex 4); url="http://localhost:$(PORT)/screen.html#password=$$pw"; \
	echo "screen: $$url"; \
	( for i in $$(seq 100); do curl -sfo /dev/null "http://localhost:$(PORT)/screen.html" && \
	    { open "$$url" || xdg-open "$$url"; break; }; sleep 0.3; done ) >/dev/null 2>&1 & \
	SCREEN=$$pw $(subst --rm,--rm -it --name fumeos-run$(SUFFIX) -e SCREEN -p 127.0.0.1:$(PORT):6080,$(BOX)) tools/boot.sh build/fumeos.img

run-arm:          ## the same stick on a 64-bit ARM machine (virtual): the ARM build
	@$(MAKE) run ARCH=arm SUFFIX=-arm

test: box         ## boot against a mock API, entirely offline
	$(BOX) python3 -B test/crypto.py
	$(BOX) python3 test/run.py

test-arm: box     ## the same, for the ARM build in an ARM virtual machine
	$(BOX) python3 -B test/crypto.py arm
	$(BOX) sh -c 'ARCH=arm python3 test/run.py'

check:            ## all of test and test-arm, in parts side by side; logs in build/test/. make check P="x86-core arm-wifi"
	@sh tools/check.sh $(P)

test-live: box    ## boot the real image against api.anthropic.com with a bogus key
	$(BOX) python3 test/run.py live

# Downloadable sticks, made new from the source: no key, apps or documents can be on them.
release: build/BOOTX64.EFI build/BOOTAA64.EFI   ## build/release: a PC stick and an ARM stick, gzipped, with checksums
	@mkdir -p build/release
	@rm -f build/release/fumeos-*.img build/release/fumeos-*.img.gz build/release/SHA256SUMS
	@python3 tools/mkusb.py build/BOOTX64.EFI build/release/fumeos-pc-x86_64.img
	@python3 tools/mkusb.py - build/release/fumeos-arm64.img build/BOOTAA64.EFI
	@gzip -9n build/release/fumeos-pc-x86_64.img build/release/fumeos-arm64.img
	@cd build/release && sha256sum fumeos-*.img.gz > SHA256SUMS 2>/dev/null || shasum -a 256 fumeos-*.img.gz > SHA256SUMS
	@ls -l build/release

clean:            ## also deletes the stick image, with its key, apps and documents
	rm -rf build

.PHONY: usb box run run-arm test test-arm test-live release clean
