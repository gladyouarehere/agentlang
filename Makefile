.DEFAULT_GOAL := all

CARGO ?= cargo

.PHONY: all build-compiler build-runtime test test-compiler test-runtime test-e2e asan bench clean
all: build-compiler

build-compiler: build-runtime
	cd compiler && $(CARGO) build --workspace --locked

build-runtime:
	$(MAKE) -C runtime all

test: test-runtime
	$(MAKE) test-compiler
	$(MAKE) test-e2e
	@if [ -f tests/model/patch_queue.py ]; then python3 tests/model/patch_queue.py; fi
	python3 -B -m unittest discover -s bench -p test_report.py
	$(MAKE) bench BENCH_ARGS=--quick

test-runtime:
	$(MAKE) -C runtime test

test-compiler: build-runtime
	cd compiler && $(CARGO) test --workspace --locked

test-e2e:
ifneq ($(wildcard tests/e2e/run.sh),)
test-e2e: all
	./tests/e2e/run.sh
endif

# The multi-file project suite alone (tests/e2e/projects).
.PHONY: test-projects
test-projects: all
	sh ./tests/e2e/projects/run.sh

.PHONY: test-managed
test-managed:
	@command -v python3 >/dev/null || { echo '{"ok":false,"error":"python3 required"}'; exit 1; }
	@python3 -IB tests/e2e/managed/qualify.py

asan:
	$(MAKE) -C runtime asan
ifneq ($(wildcard tests/e2e/run.sh),)
	$(MAKE) build-compiler
	AGENTLANG_HOST=runtime/build/asan/agentlang-host ./tests/e2e/run.sh
endif

bench:
ifneq ($(wildcard bench/run.sh),)
bench: all
	./bench/run.sh $(BENCH_ARGS)
endif

clean:
	$(MAKE) -C runtime clean
	cd compiler && $(CARGO) clean
