PMAIL ?= ../pMail
SSH_OUT = build/ssh
SSH_VERSION = 1.11.1
LIBSSH2 = $(SSH_OUT)/libssh2-$(SSH_VERSION)
SSH_ARCHIVE = $(SSH_OUT)/libssh2-$(SSH_VERSION).tar.gz
SSH_SHA256 = d9ec76cbe34db98eec3539fe2c899d26b0c837cb3eb466a56b0f109cabf658f7
PMAIL_CE = $(PMAIL)/build/ce
SSH_COMPAT = ce/ssh/include
PMAIL_MBED = $(PMAIL)/third_party/mbedtls
SSH_CPP = cpp -undef -nostdinc -w -DNDEBUG -D_WIN32 -DHAVE_CONFIG_H -DPM_CE_CPP -DPM_CE \
	-I$(SSH_COMPAT) -I$(PMAIL)/ce/libc -I$(LIBSSH2)/include -I$(LIBSSH2)/src \
	-Ice/ssh -I$(PMAIL)/core -I$(PMAIL_MBED)/include -DMBEDTLS_CONFIG_FILE='"mbed-config.h"' \
	-include ce/ssh/port.h
SSH_SOURCES = bcrypt_pbkdf chacha cipher-chachapoly keepalive poly1305 channel comp crypt crypto global hostkey kex mac misc packet pem session transport userauth userauth_kbd_packet version
SSH_SFTP = $(SSH_OUT)/sftp.obj
SSH_OBJECTS = $(addsuffix .obj,$(addprefix $(SSH_OUT)/,$(SSH_SOURCES)))
SSH_CIPHERS = $(addprefix $(SSH_OUT)/mb-,aes.obj cipher.obj cipher_wrap.obj)
SSH_RUNTIME = $(addprefix $(PMAIL_CE)/,libc.obj rt.obj mla.obj) $(SSH_CIPHERS) $(PMAIL_CE)/mbedtls.lib

.PHONY: ssh-probe
ssh-probe: $(SSH_OUT)/ssh-probe.exe

$(SSH_ARCHIVE):
	mkdir -p $(@D)
	curl -fL https://www.libssh2.org/download/$(notdir $@) -o $@

$(LIBSSH2)/.prepared: $(SSH_ARCHIVE) tools/prepare-libssh2.py
	printf '%s  %s\n' $(SSH_SHA256) $< | sha256sum -c -
	tar -xf $< -C $(SSH_OUT)
	python3 tools/prepare-libssh2.py $(LIBSSH2)/src/mbedtls.c $(LIBSSH2)/src/mbedtls-ce.c
	mv $(LIBSSH2)/src/mbedtls-ce.c $(LIBSSH2)/src/mbedtls.c
	touch $@

$(SSH_OUT)/%.c: $(LIBSSH2)/.prepared ce/ssh/probe.mk ce/ssh/port.h ce/ssh/mbed-config.h $(wildcard $(SSH_COMPAT)/*.h $(SSH_COMPAT)/sys/*.h)
	$(SSH_CPP) $(LIBSSH2)/src/$*.c > $@.i
	python3 $(PMAIL)/tools/c99to89.py $@.i $@

$(SSH_OUT)/%.obj: $(SSH_OUT)/%.c
	$(CE_WINE) "$(CE_BIN)\SHCL.EXE" /nologo /c /W2 /O2 $(CE_DEFINES) /Fo"$(call win,$@)" "$(call win,$<)"

$(SSH_OUT)/probe.obj: ce/ssh/probe.c $(LIBSSH2)/.prepared
	$(CE_WINE) "$(CE_BIN)\SHCL.EXE" /nologo /c /W3 /O2 /D_CRTIMP= $(CE_DEFINES) \
		/I"$(CE_INCLUDE)" /Fo"$(call win,$@)" "$(call win,$<)"

$(SSH_OUT)/probe-runtime.obj: ce/ssh/probe-runtime.c
	$(CE_WINE) "$(CE_BIN)\SHCL.EXE" /nologo /c /W3 /O2 $(CE_DEFINES) \
		/I"$(call win,$(PMAIL)/ce/libc)" /Fo"$(call win,$@)" "$(call win,$<)"

$(SSH_OUT)/ssh-probe.exe: $(SSH_OUT)/probe.obj $(SSH_OUT)/probe-runtime.obj $(SSH_OBJECTS) $(SSH_RUNTIME) $(OUT)/coredll.lib $(OUT)/winsock.lib
	$(CE_WINE) "$(CE_BIN)\LINK.EXE" /nologo /subsystem:windowsce,2.00 /machine:SH3 \
		/entry:WinMain /nodefaultlib /stack:0x20000 /out:"$(call win,$@)" $(foreach file,$^,"$(call win,$(file))")

$(SSH_OUT)/mb-%.c: $(PMAIL_MBED)/library/%.c $(PMAIL)/core/pm_mbedtls_config.h ce/ssh/mbed-config.h ce/ssh/probe.mk | $(LIBSSH2)/.prepared
	cpp -undef -nostdinc -w -U__has_builtin -U__has_attribute -I$(PMAIL)/ce/libc -I$(PMAIL)/core \
		-I$(PMAIL_MBED)/include -I$(PMAIL_MBED)/library -Ice/ssh -DMBEDTLS_CONFIG_FILE='"mbed-config.h"' \
		-DPM_CE -DPM_CE_CPP -D_SH3_ $< > $@.i
	python3 $(PMAIL)/tools/c99to89.py $@.i $@

$(OUT)/ssh-runtime.obj: ce/ssh/runtime.c Makefile | $(OUT)
	$(CE_WINE) "$(CE_BIN)\SHCL.EXE" /nologo /c /W3 /O2 /D_CRTIMP= $(CE_DEFINES) \
		/I"$(CE_INCLUDE)" /Fo"$(call win,$@)" "$(call win,$<)"

$(OUT)/ssh-client.obj $(OUT)/ssh-dialog.obj $(OUT)/ssh-bridge.obj $(OUT)/ssh-brsock.obj $(OUT)/ssh-brsocks.obj $(OUT)/ssh-sftpio.obj: $(OUT)/ssh-%.obj: ce/ssh/%.c ce/ssh/client.h ce/ssh/ssh-api.h ce/ssh/dialog.h ce/ssh/forward.h ce/ssh/forward_internal.h ce/ssh/files.h ce/ssh/include/errno.h Makefile | $(OUT)
	rm -f $@
	$(CE_WINE) "$(CE_BIN)\SHCL.EXE" /nologo /c /W3 /O2 /D_CRTIMP= $(CE_DEFINES) \
		/I"$(CE_INCLUDE)" /Ice /Fo"$(call win,$@)" "$(call win,$<)"
	test -f $@

$(OUT)/fileui.obj: ce/ssh/fileui.c ce/ssh/client.h ce/ssh/dialog.h ce/ssh/files.h ce/ssh/probe.mk | $(OUT)
	rm -f $@
	$(CE_WINE) "$(CE_BIN)\SHCL.EXE" /nologo /c /W3 /O2 /D_CRTIMP= $(CE_DEFINES) \
		/I"$(CE_INCLUDE)" /Ice /Fo"$(call win,$@)" "$(call win,$<)"
	test -f $@

SSH_APP = $(OUT)/ssh-client.obj $(OUT)/ssh-dialog.obj $(OUT)/ssh-bridge.obj $(OUT)/ssh-brsock.obj $(OUT)/ssh-brsocks.obj $(OUT)/ssh-sftpio.obj $(OUT)/fileui.obj $(OUT)/ssh-runtime.obj \
	$(SSH_OUT)/probe-runtime.obj $(SSH_OBJECTS) $(SSH_SFTP) $(SSH_RUNTIME)
