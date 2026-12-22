# LocalBox ssl-trust — a sysmodule for Atmosphère that adds the LocalBox CA to the TLS contexts of
# Jackbox games on this console (verification stays on). A fork of network_mitm (GPLv2, see LICENSE
# and NOTICE.md). Build: ./build.sh (devkitPro in docker; fetches Atmosphère-libs at a pinned commit).
OUTDIR := out
TITLE_ID := 4200000000004C43

all: $(OUTDIR)/localbox-ssl-trust.nsp

build:
	$(MAKE) -C Atmosphere-libs/libstratosphere nx_release
	$(MAKE) -C localbox-ssl-trust all

$(OUTDIR)/localbox-ssl-trust.nsp: build
	@mkdir -p $(OUTDIR)
	@cp localbox-ssl-trust/out/nintendo_nx_arm64_armv8a/release/localbox-ssl-trust.nsp $@
	@echo built $@

clean:
	$(MAKE) -C localbox-ssl-trust clean
	rm -rf $(OUTDIR)

.PHONY: all build clean
