# Circle application: kernel_2712.img (deploy as k.img with scripts/deploy.sh).
# Needs Circle built with ARM_ALLOW_MULTI_CORE (see docs/bringup.md).
CIRCLEHOME = ../../circle

CORE = ../core
OBJS = main.o kernel.o diag_psci.o diag_psci_probe.o safety_core.o hal_circle.o zmq_sub.o status_server.o boot_id.o \
       $(CORE)/sha256.o $(CORE)/hmac_sha256.o $(CORE)/json_lite.o $(CORE)/ext_message.o $(CORE)/zmtp_codec.o \
       $(CORE)/status_codec.o $(CORE)/types.o $(CORE)/ssi_frame.o $(CORE)/encoder_monitor.o \
       $(CORE)/ext_channel.o $(CORE)/cross_check.o $(CORE)/limit_monitor.o \
       $(CORE)/supervisor.o $(CORE)/monitor.o $(CORE)/log_format.o $(CORE)/text.o $(CORE)/zone.o
# Manual elevation (bench test build only, EL_SOURCE=manual; checked below).
ifeq ($(EL_SOURCE),manual)
OBJS += $(CORE)/manual_el.o
endif

# Circle's clean only removes files in this directory; the core objects live in ../core.
EXTRACLEAN = $(CORE)/*.o $(CORE)/*.d

LIBS = $(CIRCLEHOME)/lib/usb/libusb.a \
       $(CIRCLEHOME)/lib/input/libinput.a \
       $(CIRCLEHOME)/lib/fs/libfs.a \
       $(CIRCLEHOME)/lib/net/libnet.a \
       $(CIRCLEHOME)/lib/sched/libsched.a \
       $(CIRCLEHOME)/lib/libcircle.a

include $(CIRCLEHOME)/Rules.mk

INCLUDE += -I ..
CPPFLAGS += -Wall -Werror

# HMAC key for tolerance set requests, embedded from the git-ignored key file.
# The build fails (naming the file) if it is missing, not 32 bytes, or all zero.
TOL_KEY ?= ../secrets/tol_key.bin
tol_key.inc: FORCE
	@../scripts/embed_tol_key.sh $(TOL_KEY) $@
status_server.o: tol_key.inc
.PHONY: FORCE
FORCE:

# Fault-injection test builds for task 6.6 (never deploy these normally):
#   make FAULT=hang-core1   core 1 stops 3 s after the first acknowledged run
#   make FAULT=hang-core0   core 0 stops 3 s after the first acknowledged run
ifeq ($(FAULT),hang-core1)
DEFINE += -DSE_FAULT_HANG_CORE1
endif
# Diagnostic builds (bring-up only):
#   make DIAG=nowd   watchdog never started
#   make DIAG=poll   polled (synchronous) serial output, nothing lost on a crash
ifneq ($(filter nowd,$(DIAG)),)
DEFINE += -DSE_DIAG_NO_WATCHDOG
endif
#   make DIAG=psci   probe core 1's PSCI entry state before starting it
ifneq ($(filter psci,$(DIAG)),)
DEFINE += -DSE_DIAG_PSCI
endif
#   make DIAG=idle1  core 1 only idles (no safety cycle)
ifneq ($(filter idle1,$(DIAG)),)
DEFINE += -DSE_DIAG_IDLE_CORE1
endif
#   make DIAG=extfe  bench test: external encoder (simulator) on the frontend network
ifneq ($(filter extfe,$(DIAG)),)
DEFINE += -DCFG_BENCH_EXT_ON_FRONTEND
endif
ifneq ($(filter poll,$(DIAG)),)
DEFINE += -DSE_DIAG_POLLED_SERIAL
endif
# Two-axis zone inhibit (openspec add-az-el-zone-inhibit, core/config.h):
#   make ZONE=1
ifeq ($(ZONE),1)
DEFINE += -DCFG_ZONE_INHIBIT=1
endif
# Bench test only (openspec add-manual-elevation-test-input): elevation from a
# target set in the operator console instead of an encoder. Never for a real mount.
#   make ZONE=1 EL_SOURCE=manual
ifdef EL_SOURCE
ifneq ($(EL_SOURCE),manual)
$(error EL_SOURCE must be 'manual' (got '$(EL_SOURCE)'))
endif
ifneq ($(ZONE),1)
$(error EL_SOURCE=manual needs ZONE=1)
endif
DEFINE += -DCFG_EL_SOURCE_MANUAL=1
endif
# Bench test position (notification only, core/config.h):
#   make TEST_POS=3000 [TEST_POS_HYST=16]
ifdef TEST_POS
DEFINE += -DCFG_TEST_POS=$(TEST_POS)
endif
ifdef TEST_POS_HYST
DEFINE += -DCFG_TEST_POS_HYST=$(TEST_POS_HYST)
endif
# Bench build only (openspec add-switchable-ext-source): external encoder
# switchable at runtime between the real encoder (eth0) and the simulator
# (frontend network), only while tripped. Never for a real mount.
#   make EXT_SWITCH=1 [DIAG=extfe]
ifeq ($(EXT_SWITCH),1)
ifeq ($(SINGLE_NIC),1)
$(error EXT_SWITCH=1 cannot be combined with SINGLE_NIC=1 (the simulator is on the frontend network))
endif
DEFINE += -DCFG_EXT_SWITCHABLE=1
endif
ifeq ($(FAULT),hang-core0)
DEFINE += -DSE_FAULT_HANG_CORE0
endif

-include $(DEPS)
