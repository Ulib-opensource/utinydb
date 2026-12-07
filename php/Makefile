# ============================================================
# UTinyDB (PHP) — Makefile
# ============================================================
#   make test     run the test suite (61 tests)
#   make demo     run examples/Demo.php
#   make bench    run examples/Bench.php
#   make lint     syntax-check every source file
#   make clean    remove build artifacts
#
# Interpreter: uses `php` when installed (PHP >= 8.1), otherwise
# falls back to a PHP-wasm CLI if available (used in sandboxes
# without a PHP package):
#   npm install @php-wasm/cli   (in $HOME/phpwasm)
# Override with:  make test PHP="php"

PHP ?= $(shell command -v php 2>/dev/null)
ifeq ($(strip $(PHP)),)
  PHP := $(shell test -f "$(HOME)/phpwasm/node_modules/@php-wasm/cli/php-wasm.js" \
          && echo 'node "$(HOME)/phpwasm/node_modules/@php-wasm/cli/php-wasm.js"')
endif
ifeq ($(strip $(PHP)),)
  $(error PHP introuvable: installez PHP >= 8.1, ou 'npm install @php-wasm/cli' dans $$HOME/phpwasm, ou passez PHP="chemin/vers/php")
endif

.PHONY: test demo bench lint clean

test:
	@echo "=== Running tests ==="
	@$(PHP) tests/run.php

demo:
	@$(PHP) examples/Demo.php

bench:
	@$(PHP) examples/Bench.php

lint:
	@for f in src/*.php tests/*.php examples/*.php; do \
		$(PHP) -l $$f || exit 1; \
	done

clean:
	rm -rf build
