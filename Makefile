ZC_ROOT ?= /home/kylian/workspace/ZC
PYTHON  ?= python3
CC      ?= gcc
BUILD   := build
CFLAGS_EXTRA := -std=c11 -Wall -Wextra -Werror -Wpedantic -Iruntime
LDFLAGS_EXTRA := -lm -ldl
# Lighting pass on every core. `make CITY_OMP=` builds it on one core.
CITY_OMP ?= $(if $(filter Linux,$(shell uname -s)),--cflag=-fopenmp -l gomp)

.PHONY: all ubsan fmt verify clean

all: $(BUILD)/zcengine $(BUILD)/city_defense

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/zcengine: src/zcengine.zc runtime/zc_eng_shim.c runtime/*.h | $(BUILD)
	PYTHONPATH=$(ZC_ROOT) $(PYTHON) -m zclang --strict-syntax --opt O3 \
		src/zcengine.zc runtime/zc_eng_shim.c -o $(BUILD)/zcengine

$(BUILD)/city_defense: src/city_defense.zc runtime/zc_city_shim.c runtime/zc_city_*.h | $(BUILD)
	PYTHONPATH=$(ZC_ROOT) $(PYTHON) -m zclang --strict-syntax --opt O3 \
		$(CITY_OMP) src/city_defense.zc runtime/zc_city_shim.c -o $(BUILD)/city_defense

ubsan: src/zcengine.zc runtime/zc_eng_shim.c runtime/*.h | $(BUILD)
	PYTHONPATH=$(ZC_ROOT) $(PYTHON) -m zclang --strict-syntax --emit-c $(BUILD)/zcengine_gen.c src/zcengine.zc
	$(CC) $(CFLAGS_EXTRA) -O1 -g -fsanitize=undefined -fno-sanitize-recover=all \
		-I$(ZC_ROOT)/csrc \
		$(BUILD)/zcengine_gen.c $(ZC_ROOT)/csrc/zclang_std_shim.c runtime/zc_eng_shim.c \
		$(LDFLAGS_EXTRA) -o $(BUILD)/zcengine_ubsan

fmt:
	PYTHONPATH=$(ZC_ROOT) $(PYTHON) -m zclang fmt --check src/zcengine.zc

verify:
	bash scripts/verify.sh

clean:
	rm -rf $(BUILD)
