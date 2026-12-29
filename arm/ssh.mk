# Share the checked source archives and library configuration with CE.
SSH_OUT = build/ssh
OUT = build/ce
include ce/ssh/probe.mk

ASB = $(AB)/ssh
AS_FLAGS = $(ARM_OPT) -fno-strict-aliasing -fno-builtin -nostdinc -Iarm/ssh -I$(SSH_COMPAT) -I$(CE_LIBC) \
	-Ice/ssh -I$(MBED_TLS)/include -I$(MBED_TLS)/library -DMBEDTLS_CONFIG_FILE='"mbed-config.h"' \
	-DPM_CE_CPP -D__int64='long long' -DNDEBUG
AS_LIB = $(AS_FLAGS) -D_WIN32 -DHAVE_CONFIG_H -I$(LIBSSH2)/include -I$(LIBSSH2)/src -include arm/ssh/compat.h
AS_OBJ = $(addprefix $(ASB)/mb-,$(addsuffix .o,$(MBED_SOURCES))) \
	$(addprefix $(ASB)/lib-,$(addsuffix .o,$(SSH_SOURCES))) \
	$(ASB)/libc.o $(ASB)/probe-runtime.o $(ASB)/runtime.o $(ASB)/engine.o
ARM_OBJ += $(AS_OBJ)
AS_H = arm/ssh.mk ce/ssh/probe.mk ce/ssh/mbed-config.h ce/ssh/port.h \
	$(wildcard arm/ssh/*.h $(SSH_COMPAT)/*.h $(SSH_COMPAT)/sys/*.h $(CE_LIBC)/*.h)

$(ASB):
	mkdir -p $@

$(ASB)/mb-%.o: $(MBED_TLS)/.prepared $(AS_H) | $(ASB)
	$(ARM_CC) $(AS_FLAGS) -c $(MBED_TLS)/library/$*.c -o $@

$(ASB)/lib-%.o: $(LIBSSH2)/.prepared $(MBED_TLS)/.prepared $(AS_H) | $(ASB)
	$(ARM_CC) $(AS_LIB) -c $(LIBSSH2)/src/$*.c -o $@

$(ASB)/libc.o: ce/runtime/libc.c $(AS_H) | $(ASB)
	$(ARM_CC) $(AS_FLAGS) -c $< -o $@

$(ASB)/probe-runtime.o: ce/ssh/probe-runtime.c $(AS_H) | $(ASB)
	$(ARM_CC) $(AS_FLAGS) -c $< -o $@

$(ASB)/engine.o: arm/pm_arm.h

$(ASB)/%.o: arm/ssh/%.c $(LIBSSH2)/.prepared $(MBED_TLS)/.prepared $(AS_H) | $(ASB)
	$(ARM_CC) $(AS_LIB) -c $< -o $@
