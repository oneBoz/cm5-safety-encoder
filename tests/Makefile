# Host unit tests (macOS, Apple clang). `make -C tests` builds and runs all.
CXX      := clang++
ROOT     := ..
BUILD    := build
CXXFLAGS := -std=c++17 -Wall -Wextra -Werror -O1 -g -I$(ROOT) \
            -fsanitize=address,undefined -fno-sanitize-recover=undefined
LDFLAGS  := -fsanitize=address,undefined -pthread

CORE_SRCS := $(wildcard $(ROOT)/core/*.cpp)
TEST_SRCS := $(wildcard *.cpp)
OBJS := $(patsubst $(ROOT)/core/%.cpp,$(BUILD)/core_%.o,$(CORE_SRCS)) \
        $(patsubst %.cpp,$(BUILD)/%.o,$(TEST_SRCS))

.PHONY: all run check-config interop stress pytools fake-board clean
all: run check-config

run: $(BUILD)/test_all
	$(BUILD)/test_all

# Always relink (cheap), so a removed test file never survives in the binary.
$(BUILD)/test_all: $(OBJS) FORCE
	$(CXX) $(LDFLAGS) -o $@ $(OBJS)

FORCE:

$(BUILD)/core_%.o: $(ROOT)/core/%.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) -MMD -c -o $@ $<

$(BUILD)/%.o: %.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) -MMD -c -o $@ $<

$(BUILD):
	mkdir -p $@

# Build-time configuration checks: bad constants must fail to compile.
check-config:
	./config_check.sh

# Host cross-test with real libzmq (pyzmq) and the Python frontend.
interop:
	./interop/run.sh

# Python tools (add-runtime-cross-tolerance): protocol module vs golden
# vectors and the C++ XSET parser; se_tol.py end to end against the fake board.
pytools: fake-board | $(BUILD)
	$(CXX) -std=c++17 -Wall -Wextra -Werror -O1 -g -I$(ROOT) -o $(BUILD)/xset_check \
	    interop/xset_check.cpp $(ROOT)/core/status_codec.cpp $(ROOT)/core/hmac_sha256.cpp \
	    $(ROOT)/core/sha256.cpp $(ROOT)/core/types.cpp
	cd $(ROOT) && python3 -m unittest -v tests/tools/test_se_protocol.py tests/tools/test_se_tol_e2e.py tests/tools/test_se_bridge.py tests/tools/test_fake_board.py tests/tools/test_se_events.py tests/tools/test_tutorial_html.py tests/tools/test_zone_map.py tests/tools/test_ext_encoder_sim.py
	@# The serial monitor, flash.py and emmc_switch.py need pyserial, which lives in the venv.
	@cd $(ROOT) && tools/.venv/bin/python -c "import serial" 2>/dev/null || { \
	    echo "FAIL pyserial missing: python3 -m venv tools/.venv && tools/.venv/bin/pip install -r tools/requirements.txt"; exit 1; }
	cd $(ROOT) && tools/.venv/bin/python -m unittest -v tests/tools/test_serialmon.py tests/tools/test_flash.py tests/tools/test_emmc_switch.py

# Fake board for the Mac tools (no encoder needed): build/fake_board
fake-board: | $(BUILD)
	$(CXX) -std=c++17 -Wall -Wextra -Werror -O1 -g -I$(ROOT) -pthread -o $(BUILD)/fake_board \
	    interop/fake_board.cpp $(CORE_SRCS)

# Two-thread stress test of firmware/shared.h under ThreadSanitizer.
STRESS_SECONDS ?= 10
stress: | $(BUILD)
	$(CXX) -std=c++17 -Wall -Wextra -Werror -O2 -g -I$(ROOT) -fsanitize=thread -pthread \
	    -o $(BUILD)/shared_stress stress/shared_stress.cpp
	$(BUILD)/shared_stress $(STRESS_SECONDS)

clean:
	rm -rf $(BUILD)

-include $(OBJS:.o=.d)
