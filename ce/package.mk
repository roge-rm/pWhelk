CE_CABWIZ = C:\evc3\cd2\HPC30SDK\APPINST\BIN\CABWIZ.EXE
CAB_STAGE = $(OUT)/cab
CE_CAB = $(OUT)/pWhelk-ce-$(CE_TARGET).cab
CE_ZIP = $(OUT)/pWhelk-ce-$(CE_TARGET).zip
CE_NOTICES = $(OUT)/Licences.txt

.PHONY: packages cab portable
packages: cab portable
cab: $(CE_CAB)
portable: $(CE_ZIP)

$(CE_NOTICES): LICENSE $(LIBSSH2)/.prepared $(MBED_TLS)/.prepared ce/package.mk | $(OUT)
	set -e; { printf 'pWhelk and the pMail Windows CE runtime use the GNU GPL v3.\n\n'; \
		cat LICENSE; \
		printf '\n\nlibssh2 %s\n\n' '$(SSH_VERSION)'; \
		cat '$(LIBSSH2)/COPYING'; \
		for name in $(SSH_SOURCES) sftp blowfish mbedtls; do \
			printf '\n%s.c\n' "$$name"; \
			sed -n '/SPDX-License-Identifier/{p;n;p;q;};p' "$(LIBSSH2)/src/$$name.c"; \
		done; \
		printf '\n\nMbed TLS %s (used under the GNU GPL v2 or later)\n\n' '$(MBED_VERSION)'; \
		cat '$(MBED_TLS)/LICENSE'; } > "$@"

$(CE_CAB): $(OUT)/pWhelk.exe $(CE_NOTICES) ce/pWhelk.inf ce/package.mk
	mkdir -p "$(CAB_STAGE)"
	rm -f "$(CAB_STAGE)/pWhelk.CAB" "$(CAB_STAGE)/err.txt"
	cp "$(OUT)/pWhelk.exe" "$(CE_NOTICES)" "$(CAB_STAGE)/"
ifeq ($(CE_TARGET),mobile)
	sed -e 's/ProcessorType=10003/ProcessorType=2577/' -e 's/VersionMin=2.0/VersionMin=4.20/' \
		-e 's/VersionMax=2.0/VersionMax=99.99/' -e 's/^Links=0,.*/Links=0,%CE11%/' ce/pWhelk.inf > "$(CAB_STAGE)/pWhelk.inf"
else ifeq ($(CE_TARGET),hpcarm)
	sed -e 's/ProcessorType=10003/ProcessorType=2577/' -e 's/VersionMin=2.0/VersionMin=2.11/' \
		-e 's/VersionMax=2.0/VersionMax=3.00/' -e '/^VersionMax/a UnsupportedPlatforms="Palm PC2","PocketPC"' ce/pWhelk.inf > "$(CAB_STAGE)/pWhelk.inf"
else
	cp ce/pWhelk.inf "$(CAB_STAGE)/"
endif
	cd "$(CAB_STAGE)" && $(CE_WINE) "$(CE_CABWIZ)" pWhelk.inf /err err.txt
	test -s "$(CAB_STAGE)/pWhelk.CAB" || { cat "$(CAB_STAGE)/err.txt"; exit 1; }
	mv "$(CAB_STAGE)/pWhelk.CAB" "$@"

$(CE_ZIP): $(OUT)/pWhelk.exe $(CE_NOTICES) README.md tools/ssh-seed.py ce/package.mk
	python3 -m zipfile -c "$@" $(filter-out ce/package.mk,$^)
