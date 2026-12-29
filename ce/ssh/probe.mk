SSH_VERSION = 1.11.1
LIBSSH2 = $(SSH_OUT)/libssh2-$(SSH_VERSION)
SSH_ARCHIVE = $(SSH_OUT)/libssh2-$(SSH_VERSION).tar.gz
SSH_SHA256 = d9ec76cbe34db98eec3539fe2c899d26b0c837cb3eb466a56b0f109cabf658f7
SSH_COMPAT = ce/ssh/include
CE_RUNTIME = ce/runtime
CE_LIBC = $(CE_RUNTIME)/libc
MBED_VERSION = 3.6.8
MBED_TLS = $(SSH_OUT)/mbedtls-$(MBED_VERSION)
MBED_ARCHIVE = $(MBED_TLS).tar.bz2
MBED_SHA256 = bc54b818e87f49c0b3281dd85d24adaede0e63b4e822e3fbd49c005a38b9595b
MBED_SOURCES = aes asn1parse asn1write bignum bignum_core chacha20 chachapoly cipher cipher_wrap cmac \
	constant_time ctr_drbg ecdh ecdsa ecp ecp_curves gcm md oid pk pk_ecc pk_wrap pkparse \
	pkcs5 platform platform_util poly1305 psa_crypto psa_crypto_aead psa_crypto_cipher \
	psa_crypto_client psa_crypto_driver_wrappers_no_static psa_crypto_ecp psa_crypto_hash \
	psa_crypto_mac psa_crypto_rsa psa_crypto_slot_management psa_util rsa rsa_alt_helpers \
	sha1 sha256 sha512
MBED_OBJECTS = $(addprefix $(SSH_OUT)/mb-,$(addsuffix .obj,$(MBED_SOURCES)))
SSH_CPP = cpp -undef -nostdinc -w -DNDEBUG -D_WIN32 -DHAVE_CONFIG_H -DPM_CE_CPP -DPM_CE -D$(CE_CPU) \
	-I$(SSH_COMPAT) -I$(CE_LIBC) -I$(LIBSSH2)/include -I$(LIBSSH2)/src \
	-Ice/ssh -I$(MBED_TLS)/include -DMBEDTLS_CONFIG_FILE='"mbed-config.h"' \
	-include ce/ssh/port.h
SSH_SOURCES = bcrypt_pbkdf chacha cipher-chachapoly keepalive poly1305 channel comp crypt crypto global hostkey kex mac misc packet pem session transport userauth userauth_kbd_packet version
SSH_SFTP = $(SSH_OUT)/sftp.obj
SSH_OBJECTS = $(addsuffix .obj,$(addprefix $(SSH_OUT)/,$(SSH_SOURCES)))
SSH_RUNTIME = $(addprefix $(SSH_OUT)/,libc.obj $(if $(filter sh3,$(CE_TARGET)),rt.obj mla.obj) mbedtls.lib)

.PHONY: ssh-probe test-vault-crypto
ssh-probe: $(SSH_OUT)/ssh-probe.exe

test-vault-crypto: $(OUT)/test-vault-crypto
	$<

VAULT_TEST_SOURCES = aes cipher cipher_wrap cmac constant_time md pkcs5 platform platform_util sha256

$(OUT)/test-vault-crypto: tests/vault_crypto.c tests/vault_mbed_config.h ce/vault_crypto.c ce/vault_crypto.h $(MBED_TLS)/.prepared ce/ssh/probe.mk | $(OUT)
	$(CC) -O2 -Ice -Itests -I$(MBED_TLS)/include -DMBEDTLS_CONFIG_FILE='"vault_mbed_config.h"' \
		ce/vault_crypto.c tests/vault_crypto.c $(addprefix $(MBED_TLS)/library/,$(addsuffix .c,$(VAULT_TEST_SOURCES))) -o $@

$(SSH_ARCHIVE):
	mkdir -p $(@D)
	curl -fL https://www.libssh2.org/download/$(notdir $@) -o $@.tmp
	printf '%s  %s\n' $(SSH_SHA256) $@.tmp | sha256sum -c -
	mv $@.tmp $@

$(LIBSSH2)/.prepared: $(SSH_ARCHIVE) tools/prepare-libssh2.py
	printf '%s  %s\n' $(SSH_SHA256) $< | sha256sum -c -
	tar -xf $< -C $(SSH_OUT)
	python3 tools/prepare-libssh2.py $(LIBSSH2)/src/mbedtls.c $(LIBSSH2)/src/mbedtls-ce.c
	mv $(LIBSSH2)/src/mbedtls-ce.c $(LIBSSH2)/src/mbedtls.c
	touch $@

$(SSH_OUT)/%.c: $(LIBSSH2)/.prepared $(MBED_TLS)/.prepared ce/ssh/probe.mk ce/ssh/port.h ce/ssh/mbed-config.h tools/c99to89.py $(wildcard $(SSH_COMPAT)/*.h $(SSH_COMPAT)/sys/*.h $(CE_LIBC)/*.h)
	$(SSH_CPP) $(LIBSSH2)/src/$*.c > $@.i
	python3 tools/c99to89.py $@.i $@

$(SSH_OUT)/%.obj: $(SSH_OUT)/%.c
	$(CE_WINE) "$(CE_BIN)\$(CE_CC)" /nologo /c /W2 /O2 $(CE_DEFINES) /Fo"$(call win,$@)" "$(call win,$<)"

$(SSH_OUT)/probe.obj: ce/ssh/probe.c $(LIBSSH2)/.prepared
	$(CE_WINE) "$(CE_BIN)\$(CE_CC)" /nologo /c /W3 /O2 /D_CRTIMP= $(CE_DEFINES) \
		/I"$(CE_INCLUDE)" /Fo"$(call win,$@)" "$(call win,$<)"

$(SSH_OUT)/probe-runtime.obj: ce/ssh/probe-runtime.c ce/ssh/probe.mk $(wildcard $(CE_LIBC)/*.h)
	$(CE_WINE) "$(CE_BIN)\$(CE_CC)" /nologo /c /W3 /O2 $(CE_DEFINES) \
		/I"$(call win,$(CE_LIBC))" /Fo"$(call win,$@)" "$(call win,$<)"

$(SSH_OUT)/ssh-probe.exe: $(SSH_OUT)/probe.obj $(SSH_OUT)/probe-runtime.obj $(SSH_OBJECTS) $(SSH_RUNTIME) $(OUT)/coredll.lib $(OUT)/winsock.lib
	$(CE_WINE) "$(CE_BIN)\LINK.EXE" /nologo /subsystem:windowsce,$(CE_VERSION) /machine:$(CE_MACHINE) \
		/entry:WinMain /nodefaultlib /stack:0x20000 /out:"$(call win,$@)" $(foreach file,$^,"$(call win,$(file))") $(CE_LINK)

$(MBED_ARCHIVE):
	mkdir -p $(@D)
	curl -fL https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-$(MBED_VERSION)/$(notdir $@) -o $@.tmp
	printf '%s  %s\n' $(MBED_SHA256) $@.tmp | sha256sum -c -
	mv $@.tmp $@

$(MBED_TLS)/.prepared: $(MBED_ARCHIVE) ce/ssh/probe.mk
	printf '%s  %s\n' $(MBED_SHA256) $< | sha256sum -c -
	tar -xf $< -C $(SSH_OUT) $(notdir $(MBED_TLS))/include $(notdir $(MBED_TLS))/library $(notdir $(MBED_TLS))/LICENSE
	touch $@

$(SSH_OUT)/mb-%.c: $(MBED_TLS)/.prepared ce/ssh/mbed-config.h ce/ssh/probe.mk tools/c99to89.py $(wildcard $(CE_LIBC)/*.h)
	cpp -undef -nostdinc -w -U__has_builtin -U__has_attribute -I$(CE_LIBC) \
		-I$(MBED_TLS)/include -I$(MBED_TLS)/library -Ice/ssh -DMBEDTLS_CONFIG_FILE='"mbed-config.h"' \
		-DPM_CE -DPM_CE_CPP -D$(CE_CPU) $(MBED_TLS)/library/$*.c > $@.i
	python3 tools/c99to89.py $@.i $@

# SHCL /O2 produces incorrect SHA-384 and SHA-512 digests on SH3.
$(SSH_OUT)/mb-sha512.obj: $(SSH_OUT)/mb-sha512.c
	$(CE_WINE) "$(CE_BIN)\$(CE_CC)" /nologo /c /W1 /Od $(CE_DEFINES) /Fo"$(call win,$@)" "$(call win,$<)"
	test -s $@

$(SSH_OUT)/mb-%.obj: $(SSH_OUT)/mb-%.c
	$(CE_WINE) "$(CE_BIN)\$(CE_CC)" /nologo /c /W1 /O2 $(CE_DEFINES) /Fo"$(call win,$@)" "$(call win,$<)"
	test -s $@

$(OUT)/vault_crypto.c: ce/vault_crypto.c ce/vault_crypto.h $(MBED_TLS)/.prepared ce/ssh/mbed-config.h ce/ssh/probe.mk tools/c99to89.py $(wildcard $(CE_LIBC)/*.h) | $(OUT)
	cpp -undef -nostdinc -w -U__has_builtin -U__has_attribute -I$(CE_LIBC) \
		-I$(MBED_TLS)/include -Ice/ssh -DMBEDTLS_CONFIG_FILE='"mbed-config.h"' \
		-DPM_CE -DPM_CE_CPP -D$(CE_CPU) $< > $@.i
	python3 tools/c99to89.py $@.i $@

$(OUT)/vault_crypto.obj: $(OUT)/vault_crypto.c
	$(CE_WINE) "$(CE_BIN)\$(CE_CC)" /nologo /c /W3 /O2 $(CE_DEFINES) /Fo"$(call win,$@)" "$(call win,$<)"
	test -s $@

$(SSH_OUT)/mbedtls.lib: $(MBED_OBJECTS)
	rm -f $@
	$(CE_WINE) "$(CE_BIN)\LIB.EXE" /nologo /machine:$(CE_MACHINE) /out:"$(call win,$@)" $(foreach file,$^,"$(call win,$(file))")
	test -s $@

$(SSH_OUT)/libc.obj $(SSH_OUT)/rt.obj: $(SSH_OUT)/%.obj: $(CE_RUNTIME)/%.c ce/ssh/probe.mk $(wildcard $(CE_LIBC)/*.h) | $(LIBSSH2)/.prepared
	$(CE_WINE) "$(CE_BIN)\$(CE_CC)" /nologo /c /W3 /O2 $(if $(filter mobile hpcarm,$(CE_TARGET)),/Oi-) $(CE_DEFINES) \
		/I"$(call win,$(CE_LIBC))" /Fo"$(call win,$@)" "$(call win,$<)"
	test -s $@

$(SSH_OUT)/mla.obj: $(CE_RUNTIME)/mla.asm ce/ssh/probe.mk | $(LIBSSH2)/.prepared
	$(CE_WINE) "$(CE_BIN)\SHASM.EXE" -nologo -cpu=SH3 -Fo"$(call win,$@)" "$(call win,$<)"
	test -s $@

$(OUT)/ssh-runtime.obj: ce/ssh/runtime.c Makefile | $(OUT)
	$(CE_WINE) "$(CE_BIN)\$(CE_CC)" /nologo /c /W3 /O2 /D_CRTIMP= $(CE_DEFINES) \
		/I"$(CE_INCLUDE)" /Fo"$(call win,$@)" "$(call win,$<)"

$(OUT)/ssh-client.obj $(OUT)/ssh-keyfile.obj $(OUT)/ssh-dialog.obj $(OUT)/ssh-bridge.obj $(OUT)/ssh-brsock.obj $(OUT)/ssh-brsocks.obj $(OUT)/ssh-sftpio.obj: $(OUT)/ssh-%.obj: ce/ssh/%.c ce/ssh/client.h ce/ssh/keyfile.h ce/ssh/ssh-api.h ce/ssh/dialog.h ce/ssh/forward.h ce/ssh/forward_internal.h ce/ssh/files.h ce/ssh/include/errno.h Makefile | $(OUT)
	rm -f $@
	$(CE_WINE) "$(CE_BIN)\$(CE_CC)" /nologo /c /W3 /O2 /D_CRTIMP= $(CE_DEFINES) \
		/I"$(CE_INCLUDE)" /Ice /Fo"$(call win,$@)" "$(call win,$<)"
	test -f $@

$(OUT)/fileui.obj: ce/ssh/fileui.c ce/ssh/client.h ce/ssh/dialog.h ce/ssh/files.h ce/ssh/probe.mk | $(OUT)
	rm -f $@
	$(CE_WINE) "$(CE_BIN)\$(CE_CC)" /nologo /c /W3 /O2 /D_CRTIMP= $(CE_DEFINES) \
		/I"$(CE_INCLUDE)" /Ice /Fo"$(call win,$@)" "$(call win,$<)"
	test -f $@

SSH_APP = $(OUT)/ssh-client.obj $(OUT)/ssh-keyfile.obj $(OUT)/ssh-dialog.obj $(OUT)/ssh-bridge.obj $(OUT)/ssh-brsock.obj $(OUT)/ssh-brsocks.obj $(OUT)/ssh-sftpio.obj $(OUT)/fileui.obj $(OUT)/ssh-runtime.obj \
	$(SSH_OUT)/probe-runtime.obj $(SSH_OBJECTS) $(SSH_SFTP) $(SSH_RUNTIME)
