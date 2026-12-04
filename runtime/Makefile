.DEFAULT_GOAL := all
.DELETE_ON_ERROR:

BUILD ?= build
CFLAGS ?= -O2

# Under -std=c17, each .c file must define any needed feature-test macro first:
# _XOPEN_SOURCE 700 for sigaltstack, SA_ONSTACK and clock_gettime;
# _GNU_SOURCE only where unavoidable (for example, SO_PEERCRED).
strict_cflags := -std=c17 -Wall -Wextra -Wpedantic -Werror
fixture_cflags := -O2 -fPIC -fvisibility=hidden -fno-strict-aliasing -ffp-contract=off
san_flags := -fsanitize=address,undefined -fno-omit-frame-pointer -g -O1
runtime_libs := -pthread -ldl -lm

rt_sources := $(filter-out src/main.c,$(wildcard src/*.c))
rt_objects := $(patsubst %.c,$(BUILD)/%.o,$(rt_sources))
archive := $(BUILD)/libagentlang_rt.a
host := $(if $(wildcard src/main.c),$(BUILD)/agentlang-host)
fixture_host := $(BUILD)/tests/fixture-host
tool_sources := $(wildcard tools/*.c)
tools := $(patsubst %.c,$(BUILD)/%,$(tool_sources))
test_sources := $(wildcard tests/test_*.c)
tests := $(patsubst %.c,$(BUILD)/%,$(test_sources))
fixtures := $(patsubst %.c,$(BUILD)/%.so,$(wildcard tests/fixtures/*.c))
objects := $(rt_objects) $(host:$(BUILD)/agentlang-host=$(BUILD)/src/main.o) \
           $(patsubst %.c,$(BUILD)/%.o,$(tool_sources) $(test_sources))
objects += $(BUILD)/qualification/profile.o $(BUILD)/tests/fixture-main.o

.PHONY: all test asan check-compilers clean
all: $(archive) $(host) $(tools)

test: all $(tests) $(fixtures) $(fixture_host)
	@set -e; \
	export AGENTLANG_BUILD_DIR='$(abspath $(BUILD))' AGENTLANG_HOST='$(abspath $(host))'; \
	for test in $(tests); do echo "$$test"; "$$test"; done
	@set -e; \
	actual=$$(mktemp); \
	trap 'rm -f "$$actual"' EXIT; \
	"$(BUILD)/tools/print_platform" > "$$actual"; \
	cmp platform/base.alplatform.json "$$actual"

asan:
	$(MAKE) BUILD=build/asan SANITIZE='$(san_flags)' test

check-compilers:
	@set -e; for cc in gcc clang; do \
		if command -v "$$cc" >/dev/null 2>&1; then \
			$(MAKE) BUILD="build/$$cc" CC="$$cc" test; \
		fi; \
	done

# The source directory also invalidates the archive when a source is removed.
$(archive): $(rt_objects) $(wildcard src) Makefile
	@mkdir -p $(@D)
	$(RM) $@
	$(AR) rcs $@ $(rt_objects)

# Cell-reachable providers: sqrt must compile to an instruction, not a libm call.
$(BUILD)/src/platform.o: provider_cflags := -fno-math-errno
$(BUILD)/%.o: %.c Makefile
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) -Iinclude $(CFLAGS) $(strict_cflags) $(provider_cflags) -pthread $(SANITIZE) -MMD -MP -c $< -o $@

ifneq ($(host),)
$(host): $(BUILD)/src/main.o $(archive) $(BUILD)/qualification/profile.o
	$(CC) $(LDFLAGS) $(SANITIZE) -Wl,-z,now -o $@ $^ $(LDLIBS) $(runtime_libs)

# Native fixture integration tests are not evidence for a shipped profile.
$(BUILD)/tests/fixture-main.o: src/main.c Makefile
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) -Iinclude $(CFLAGS) $(strict_cflags) -pthread $(SANITIZE) -DAL_NATIVE_FIXTURE_HOST -MMD -MP -c $< -o $@

$(fixture_host): $(BUILD)/tests/fixture-main.o $(archive)
	$(CC) $(LDFLAGS) $(SANITIZE) -Wl,-z,now -o $@ $^ $(LDLIBS) $(runtime_libs)
endif

ifneq ($(strip $(tools) $(tests)),)
$(tools) $(tests): %: %.o $(archive)
	$(CC) $(LDFLAGS) $(SANITIZE) -o $@ $^ $(LDLIBS) $(runtime_libs)
endif

$(BUILD)/tests/fixtures/%.so: tests/fixtures/%.c Makefile
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) -Iinclude $(strict_cflags) $(fixture_cflags) $(SANITIZE) \
		$(LDFLAGS) -shared -MMD -MP -MF $@.d -MT $@ $< -o $@

-include $(objects:.o=.d) $(addsuffix .d,$(fixtures))

clean:
	$(RM) -r build
