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
provider := $(BUILD)/providers/event/event.o
host_provider := $(BUILD)/host/providers/event/event.o
rt_objects := $(patsubst %.c,$(BUILD)/%.o,$(rt_sources)) $(provider)
archive := $(BUILD)/libagentlang_rt.a
host := $(if $(wildcard src/main.c),$(BUILD)/agentlang-host)
fixture_host := $(BUILD)/tests/fixture-host
tool_sources := $(wildcard tools/*.c)
tools := $(patsubst %.c,$(BUILD)/%,$(tool_sources))
test_sources := $(wildcard tests/test_*.c)
tests := $(patsubst %.c,$(BUILD)/%,$(test_sources))
# test_abi again, against the portable overflow fallback of agentlang_rt.h.
tests += $(if $(filter tests/test_abi.c,$(test_sources)),$(BUILD)/tests/test_abi_portable)
fixtures := $(patsubst %.c,$(BUILD)/%.so,$(wildcard tests/fixtures/*.c))
objects := $(rt_objects) $(host:$(BUILD)/agentlang-host=$(BUILD)/src/main.o) \
           $(patsubst %.c,$(BUILD)/%.o,$(tool_sources) $(test_sources))
objects += $(addsuffix .o,$(filter %/test_abi_portable,$(tests)))
objects += $(BUILD)/qualification/profile.o $(BUILD)/qualification/services.o $(BUILD)/tests/fixture-main.o

# The production host defines and exports the compiler services that bundles
# bind to (qualification/services.c), uninstrumented in every build. Its
# admission record comes from check.py.
loop_patterns := $(shell $(CC) -Werror -fno-tree-loop-distribute-patterns -x c -c -o /dev/null /dev/null \
                   2>/dev/null && echo -fno-tree-loop-distribute-patterns)
$(BUILD)/qualification/services.o: object_cflags := -ffreestanding -fno-builtin -fno-stack-protector $(loop_patterns) \
                                                    $(if $(SANITIZE),-fno-sanitize=all -DAL_SANITIZED_SERVICES)
host_services := $(BUILD)/qualification/services.o
host_exports := -Wl,--dynamic-list=qualification/exports.list
profile := $(if $(host),$(BUILD)/agentlang-host.profile)

# A sanitizer host links its own copy of the runtime, compiled with
# AL_SANITIZED_SERVICES: the native-service closure stays uninstrumented and does
# not enter the sanitizer runtime (include/agentlang_native.h), so check.py can
# bound it. Everything else in it is instrumented, and the tests keep linking
# the fully instrumented archive. A release host links the archive itself.
host_rt := $(if $(SANITIZE),$(patsubst %.c,$(BUILD)/host/%.o,$(rt_sources)) $(host_provider),$(archive))
objects += $(if $(SANITIZE),$(patsubst %.c,$(BUILD)/host/%.o,$(rt_sources)) $(host_provider))

.PHONY: all test asan check-compilers clean FORCE
all: $(archive) $(host) $(tools) $(profile)

test: all $(tests) $(fixtures) $(fixture_host)
	@awk 'sub(/^[[:space:]]*#[[:space:]]*include[[:space:]]*/, "") { sub(/>.*/, ">"); if ($$0 !~ /^<(float|stdatomic|stdbool|stddef|stdint)\.h>$$/) { print "abi_header_includes: unexpected " $$0; exit 1 } if (!seen[$$0]++) n++ } END { if (n != 5) { print "abi_header_includes: expected five headers"; exit 1 } }' include/agentlang_rt.h
	@echo "standalone agentlang_rt.h ($(CC))"; \
	printf '#include "agentlang_rt.h"\n' | $(CC) $(CPPFLAGS) -Iinclude $(CFLAGS) $(strict_cflags) -x c -c -o /dev/null -
	@set -e; \
	export AGENTLANG_BUILD_DIR='$(abspath $(BUILD))' AGENTLANG_HOST='$(abspath $(host))'; \
	export AGENTLANG_HOST_QUALIFIED='$(if $(wildcard $(profile)),1,0)'; \
	echo "production host profile: $(if $(wildcard $(profile)),qualified ($(profile)),NOT qualified: the production host refuses cells)"; \
	for test in $(tests); do echo "$$test"; "$$test"; done
	@set -e; \
	actual=$$(mktemp); \
	trap 'rm -f "$$actual"' EXIT; \
	"$(BUILD)/tools/print_platform" > "$$actual"; \
	cmp platform/base.alplatform.json "$$actual"
	@if command -v python3 >/dev/null 2>&1; then cd qualification && python3 -m unittest -q test_check; fi
	@echo "repeated build of $(BUILD) by its absolute path"; \
	$(MAKE) --no-print-directory BUILD='$(abspath $(BUILD))' all > /dev/null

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
$(BUILD)/src/platform.o $(BUILD)/host/src/platform.o: object_cflags := -fno-math-errno
# The sanitizer host's allocator is cell-reachable as a whole, including the
# inline helpers of agentlang_rt.h it instantiates.
$(BUILD)/host/src/arena.o $(BUILD)/host/src/bytes.o $(BUILD)/host/src/domain.o: object_cflags := -fno-sanitize=all
# The provider's own Makefile tracks its sources and the runtime headers they
# include, so it is consulted on every build; its dependency files name paths
# relative to providers/event and are never included here. A change to this
# Makefile, which sets the provider's flags, rebuilds it.
$(provider) $(host_provider): FORCE
$(provider): Makefile
	$(MAKE) -C ../providers/event BUILD="$(abspath $(BUILD))/providers/event" CC="$(CC)" AR="$(AR)" \
		CFLAGS="$(CFLAGS)" CPPFLAGS="$(CPPFLAGS)" SANITIZE="$(SANITIZE)" $(if $(filter Makefile,$?),-B)
$(host_provider): Makefile
	$(MAKE) -C ../providers/event BUILD="$(abspath $(BUILD))/host/providers/event" CC="$(CC)" AR="$(AR)" \
		CFLAGS="$(CFLAGS)" CPPFLAGS="$(CPPFLAGS) -DAL_SANITIZED_SERVICES" SANITIZE="$(SANITIZE)" \
		$(if $(filter Makefile,$?),-B)
FORCE:
$(BUILD)/host/%.o: %.c Makefile
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) -Iinclude $(CFLAGS) $(strict_cflags) -pthread $(SANITIZE) -DAL_SANITIZED_SERVICES $(object_cflags) \
		-MMD -MP -c $< -o $@
$(BUILD)/tests/test_abi_portable.o: tests/test_abi.c Makefile
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) -Iinclude $(CFLAGS) $(strict_cflags) -pthread $(SANITIZE) -DAL_FORCE_PORTABLE_OVERFLOW \
		-MMD -MP -c $< -o $@
$(BUILD)/%.o: %.c Makefile
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) -Iinclude $(CFLAGS) $(strict_cflags) -pthread $(SANITIZE) $(object_cflags) -MMD -MP -c $< -o $@

ifneq ($(host),)
$(host): $(BUILD)/src/main.o $(host_rt) $(BUILD)/qualification/profile.o $(host_services) qualification/exports.list
	$(CC) $(LDFLAGS) $(SANITIZE) -Wl,-z,now -Wl,--build-id=sha1 $(host_exports) -o $@ $(filter %.o %.a,$^) $(LDLIBS) $(runtime_libs)

# The record pins the qualified bounds to this executable and the objects it
# loads. Without one (check.py found no finite bound within H, or python3 or
# binutils are missing) the host refuses every cell; the build itself succeeds.
ifneq ($(profile),)
$(profile): $(host) qualification/check.py
	@$(RM) "$@"
	@if python3 qualification/check.py --host $(host) --record $@ > $(BUILD)/agentlang-host.evidence.json; then \
		echo "qualified $(host): $(BUILD)/agentlang-host.evidence.json"; \
	else \
		echo "warning: $(host) is NOT qualified; see $(BUILD)/agentlang-host.evidence.json" >&2; \
	fi
endif

# Native fixture integration tests are not evidence for a shipped profile.
$(BUILD)/tests/fixture-main.o: src/main.c Makefile
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) -Iinclude $(CFLAGS) $(strict_cflags) -pthread $(SANITIZE) -DAL_NATIVE_FIXTURE_HOST -MMD -MP -c $< -o $@

$(fixture_host): $(BUILD)/tests/fixture-main.o $(archive)
	$(CC) $(LDFLAGS) $(SANITIZE) -Wl,-z,now -o $@ $^ $(LDLIBS) $(runtime_libs)
endif

$(BUILD)/tests/test_guard: private override LDFLAGS += -Wl,--wrap=pthread_mutex_lock
$(BUILD)/tests/test_host $(BUILD)/tests/test_store: private override LDFLAGS += -Wl,--wrap=realloc -Wl,--wrap=strdup
$(BUILD)/tests/test_host: private override LDFLAGS += -Wl,--wrap=al_domain_alloc

ifneq ($(strip $(tools) $(tests)),)
$(tools) $(tests): %: %.o $(archive)
	$(CC) $(LDFLAGS) $(SANITIZE) -o $@ $^ $(LDLIBS) $(runtime_libs)
endif

$(BUILD)/tests/fixtures/%.so: tests/fixtures/%.c Makefile
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) -Iinclude $(strict_cflags) $(fixture_cflags) $(SANITIZE) \
		$(LDFLAGS) -shared -MMD -MP -MF $@.d -MT $@ $< -o $@

-include $(patsubst %.o,%.d,$(filter-out $(provider) $(host_provider),$(objects))) $(addsuffix .d,$(fixtures))

clean:
	$(RM) -r build
