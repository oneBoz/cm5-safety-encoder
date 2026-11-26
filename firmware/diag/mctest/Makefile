# Bring-up diagnostic: minimal Circle multicore start test (not part of the product).
#   make VARIANT=A|B|C   A: cores only, B: +USB first, C: +USB +2 net stacks first
CIRCLEHOME = ../../../../circle
OBJS = main.o
LIBS = $(CIRCLEHOME)/lib/usb/libusb.a $(CIRCLEHOME)/lib/input/libinput.a \
       $(CIRCLEHOME)/lib/fs/libfs.a $(CIRCLEHOME)/lib/net/libnet.a \
       $(CIRCLEHOME)/lib/sched/libsched.a $(CIRCLEHOME)/lib/libcircle.a
include $(CIRCLEHOME)/Rules.mk
VARIANT ?= A
DEFINE += -DMC_VARIANT_$(VARIANT)
-include $(DEPS)
