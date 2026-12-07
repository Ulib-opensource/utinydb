# ============================================================
# UTinyDB — raccourcis monorepo
# ============================================================
#   make test        les quatre suites de tests
#   make test-py     tests Python
#   make test-c      tests C
#   make test-cpp    tests C++
#   make test-java   tests Java
#   make build       bibliotheques C et C++
#   make deps        clone les dependances C/C++ a cote du depot
#   make clean       nettoie les artefacts de build
# ============================================================

PYTHON   ?= python3
MAKE     ?= make
DEPS_DIR ?= ..

.PHONY: help test test-py test-c test-cpp test-java build clean deps

help:
	@sed -n '3,11p' Makefile

test: test-py test-c test-cpp test-java
	@echo ""
	@echo "========================================"
	@echo "  TOUTES LES SUITES SONT PASSEES"
	@echo "========================================"

test-py:
	@echo "=== Tests Python ==="
	cd python && $(PYTHON) -m pytest tests/ -q

test-c:
	@echo "=== Tests C ==="
	$(MAKE) -C c test

test-cpp:
	@echo "=== Tests C++ ==="
	$(MAKE) -C cpp test

test-java:
	@echo "=== Tests Java ==="
	$(MAKE) -C java test

build:
	@echo "=== Build C ==="
	$(MAKE) -C c build
	@echo "=== Build C++ ==="
	$(MAKE) -C cpp build

deps:
	@for d in ulist uio uprintf prism; do \
		if [ -d "$(DEPS_DIR)/$$d" ]; then \
			echo "deja present : $(DEPS_DIR)/$$d"; \
		else \
			echo "clone        : $$d"; \
			git clone "https://github.com/Ulib-opensource/$$d.git" "$(DEPS_DIR)/$$d"; \
		fi; \
	done

clean:
	$(MAKE) -C c clean
	$(MAKE) -C cpp clean
	$(MAKE) -C java clean
	rm -rf python/build python/dist python/*.egg-info
	find python -name __pycache__ -type d -prune -exec rm -rf {} +
