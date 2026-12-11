ASMC     = $(CROSS_CHAIN)-gcc
ASMFLAGS = -c

OBJS += $(ARCH_ROOT)/build/crt0_min.o

.PHONY: all

all: $(ARCH_ROOT)/build/crt0_min.o

$(ARCH_ROOT)/build/crt0_min.o: $(ARCH_ROOT)/crt0.S
	@mkdir -p $(ARCH_ROOT)/build
	$(ASMC) $(ASMFLAGS) $< -o $@
