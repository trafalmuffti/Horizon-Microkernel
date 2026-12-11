ASMC     = $(CC)
ASMFLAGS = -c
ASMEXT   = S

SRC_DIRS +=                  \
	$(ARCH_ROOT)/boot        \
	$(ARCH_ROOT)/sw          \
	$(ARCH_ROOT)/sw/int      \
	$(ARCH_ROOT)/hw          \
	$(ARCH_ROOT)/hw/int      \
	$(ARCH_ROOT)/stub

# The spec/ directories for the 8259 PIC, 8253 PIT, ISA UART and
# Multiboot describe x86 hardware and do not build here. The one
# symbol core still imports from them, pic_irq_enable/disable, is
# provided by this port's PLIC driver (hw/int/pic.c) instead.
SRC_DIRS := $(filter-out spec/pic8259 spec/pit8253 spec/uart spec/multiboot, $(SRC_DIRS))
