CE_CACHE ?= $(or $(XDG_CACHE_HOME),$(HOME)/.cache)/pWhelk
CE_PREFIX ?= $(CE_CACHE)/wine-evc3
CE_ISO_DIR ?= $(CE_CACHE)/evc3
CE_WINE = WINEPREFIX="$(abspath $(CE_PREFIX))" WINEDEBUG=-all wine
CE_BIN = C:\evc3\cd1\WCE\WCE200\BIN
CE_INCLUDE = C:\evc3\cd2\HPC30SDK\INCLUDE
CE_DEFINES = /DSHx /DSH3 /D_SH3_ /DUNDER_CE=200 /D_WIN32_WCE=200 /DUNICODE /D_UNICODE
OUT = build/ce
.SECONDEXPANSION:
CE_IMPORTS = ce/coredll.def ce/winsock.def ce/commctrl.def
VAULT_OBJECTS = $(OUT)/vault.obj $(OUT)/vault_crypto.obj
win = $(subst /,\,$(1))

.DELETE_ON_ERROR:
.PHONY: all ce-toolchain check-ce test-telnet test-profiles test-terminal test-advanced-tools
all: $(OUT)/pWhelk.exe

ce-toolchain:
	sh tools/ce-toolchain.sh "$(abspath $(CE_PREFIX))" "$(abspath $(CE_ISO_DIR))"

check-ce: $(OUT)/pWhelk.exe
	python3 tools/check-ce-pe.py $< $(CE_IMPORTS)

test-advanced-tools: $(OUT)/test-session-tools $(OUT)/test-profile-proxy
	$(OUT)/test-session-tools
	$(OUT)/test-profile-proxy

$(OUT)/test-session-tools: ce/terminal.c ce/terminal.h ce/session_tools.c ce/session_tools.h tests/session_tools.c | $(OUT)
	$(CC) -std=c89 -pedantic -Wall -Wextra -Werror -Ice ce/terminal.c ce/session_tools.c tests/session_tools.c -o $@

$(OUT)/test-profile-proxy: ce/profile_share.c ce/profile_share.h ce/profiles.h ce/proxy.c ce/proxy.h ce/route_kinds.h ce/ssh/keyfile.c ce/ssh/keyfile.h tests/advanced_tools.c | $(OUT)
	$(CC) -std=c89 -pedantic -Wall -Wextra -Werror -Ice ce/profile_share.c ce/proxy.c ce/ssh/keyfile.c tests/advanced_tools.c -o $@

test-telnet: $(OUT)/test-telnet
	$<

test-terminal: $(OUT)/test-terminal
	$<

$(OUT)/test-terminal: ce/terminal.c ce/terminal.h tests/terminal.c Makefile | $(OUT)
	$(CC) -std=c89 -pedantic -Wall -Wextra -Werror -Ice ce/terminal.c tests/terminal.c -o $@

test-profiles: $(OUT)/test-profiles
	$<

$(OUT)/test-profiles: ce/profiles.c ce/profiles.h tests/profiles.c Makefile | $(OUT)
	$(CC) -std=c89 -pedantic -Wall -Wextra -Werror -Ice ce/profiles.c tests/profiles.c -o $@

$(OUT)/test-telnet: ce/telnet.c ce/telnet.h tests/telnet.c Makefile | $(OUT)
	$(CC) -std=c89 -pedantic -Wall -Wextra -Werror -Ice ce/telnet.c tests/telnet.c -o $@

$(OUT):
	mkdir -p $@

$(OUT)/%.obj: ce/%.c Makefile | $(OUT)
	$(CE_WINE) "$(CE_BIN)\SHCL.EXE" /nologo /c /W3 /O2 /D_CRTIMP= $(CE_DEFINES) \
		/I"$(CE_INCLUDE)" /I"$(call win,$(OUT))" /Fo"$(call win,$@)" "$(call win,$<)"

$(OUT)/pwhelk.obj $(OUT)/transport.obj $(OUT)/telnet.obj: ce/telnet.h
$(OUT)/pwhelk.obj $(OUT)/transport.obj: ce/transport.h ce/lookup.h ce/profiles.h ce/ssh/client.h ce/proxy.h ce/route.h
$(OUT)/transport.obj $(OUT)/remote.obj: ce/remote.h
$(OUT)/transport.obj: ce/ssh/dialog.h
$(OUT)/lookup.obj: ce/lookup.h ce/profiles.h
$(OUT)/pwhelk.obj $(OUT)/terminal.obj $(OUT)/session_tools.obj: ce/terminal.h
$(OUT)/pwhelk.obj $(OUT)/session_tools.obj: ce/session_tools.h
$(OUT)/pwhelk.obj $(OUT)/workspace.obj: ce/workspace.h ce/profiles.h
$(OUT)/profiles.obj $(OUT)/profile_share.obj $(OUT)/proxy.obj: ce/profiles.h
$(OUT)/proxy.obj: ce/proxy.h ce/route_kinds.h
$(OUT)/workspace.obj $(OUT)/profile_share.obj: ce/profile_share.h
$(OUT)/workspace.obj: $(OUT)/pwhelk-version.h

$(OUT)/pwhelk-version.h: VERSION | $(OUT)
	printf '#define PWHELK_VERSION L"%s"\n' "$$(cat $<)" > $@
$(OUT)/pwhelk.obj $(OUT)/workspace.obj $(OUT)/route.obj $(OUT)/ssh-client.obj $(OUT)/vault-ui.obj: ce/vault.h
$(OUT)/pwhelk.obj $(OUT)/workspace.obj $(OUT)/vault-ui.obj: ce/vault-ui.h
$(OUT)/vault.obj: ce/vault.h ce/vault_crypto.h
$(OUT)/vault-ui.obj: ce/ssh/dialog.h
$(OUT)/workspace.obj $(OUT)/route.obj $(OUT)/proxy.obj $(OUT)/transport.obj: ce/route.h

$(OUT)/pwhelk.res: ce/bitmaps.txt tools/ce-res.py VERSION | $(OUT)
	python3 tools/ce-res.py $< $@ "$$(cat VERSION)"

$(OUT)/pwhelk_res.obj: $(OUT)/pwhelk.res
	$(CE_WINE) "$(CE_BIN)\CVTRES.EXE" /nologo /machine:SH3 /windowsce /out:"$(call win,$@)" "$(call win,$<)"

$(OUT)/%.lib: ce/%.def Makefile | $(OUT)
	$(CE_WINE) "$(CE_BIN)\LIB.EXE" /nologo /machine:SH3 /def:"$(call win,$<)" /out:"$(call win,$@)"

$(OUT)/pWhelk.exe: $(VAULT_OBJECTS) $$(SSH_APP) $(OUT)/pwhelk.obj $(OUT)/vault-ui.obj $(OUT)/session_tools.obj $(OUT)/workspace.obj $(OUT)/profiles.obj $(OUT)/profile_share.obj $(OUT)/route.obj $(OUT)/proxy.obj $(OUT)/telnet.obj $(OUT)/terminal.obj $(OUT)/transport.obj $(OUT)/lookup.obj $(OUT)/remote.obj $(OUT)/pwhelk_res.obj $(OUT)/coredll.lib $(OUT)/winsock.lib $(OUT)/commctrl.lib
	$(CE_WINE) "$(CE_BIN)\LINK.EXE" /nologo /subsystem:windowsce,2.00 /machine:SH3 \
		/entry:WinMain /nodefaultlib /stack:0x20000 /out:"$(call win,$@)" $(foreach file,$^,"$(call win,$(file))")
include ce/ssh/probe.mk
include ce/package.mk

.PHONY: ce-network-test
ce-network-test: $(OUT)/ce-network-test.exe

$(OUT)/ce-network-test.obj: tests/ce-network.c ce/transport.h ce/lookup.h ce/telnet.h ce/profiles.h ce/route.h ce/proxy.h ce/ssh/client.h Makefile | $(OUT)
	$(CE_WINE) "$(CE_BIN)\SHCL.EXE" /nologo /c /W3 /O2 /D_CRTIMP= $(CE_DEFINES) \
		/I"$(CE_INCLUDE)" /Ice /Fo"$(call win,$@)" "$(call win,$<)"

$(OUT)/ce-network-test.exe: $(VAULT_OBJECTS) $(SSH_APP) $(OUT)/ce-network-test.obj $(OUT)/profiles.obj $(OUT)/route.obj $(OUT)/proxy.obj $(OUT)/transport.obj $(OUT)/lookup.obj $(OUT)/remote.obj $(OUT)/telnet.obj $(OUT)/coredll.lib $(OUT)/winsock.lib $(OUT)/commctrl.lib
	$(CE_WINE) "$(CE_BIN)\LINK.EXE" /nologo /subsystem:windowsce,2.00 /machine:SH3 \
		/entry:WinMain /nodefaultlib /stack:0x20000 /out:"$(call win,$@)" $(foreach file,$^,"$(call win,$(file))")
