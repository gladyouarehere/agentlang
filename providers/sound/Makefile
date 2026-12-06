CC ?= cc
CFLAGS ?= -O2

.PHONY: all clean
all: build/agentlang-sound

build/agentlang-sound: sound.c
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c17 -Wall -Wextra -Wpedantic -Werror \
		$$(pkg-config --cflags libpulse-simple) $< -o $@ $(LDFLAGS) $$(pkg-config --libs libpulse-simple)

clean:
	$(RM) -r build
