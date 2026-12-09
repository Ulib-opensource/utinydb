# ============================================================
# UTinyDB — Makefile
# ============================================================

CC       = gcc
AR       = ar

# Directories
SRCDIR   = src
INCDIR   = include
TESTDIR  = tests
BUILDDIR = build
OBJDIR   = $(BUILDDIR)/obj
EXDIR    = examples

# Dependencies — adjust paths to your local setup
ULIST_INC = ../../ulist/include
ULIST_SRC = ../../ulist/src
UIO_INC = ../../uio
UIO_SRC = ../../uio
UPRINTF_INC = ../../uprintf/include
UPRINTF_SRC = ../../uprintf/src

# Sources
SRCS     = $(wildcard $(SRCDIR)/*.c)
OBJS     = $(patsubst $(SRCDIR)/%.c, $(OBJDIR)/%.o, $(SRCS))

# Dependency sources (compiled alongside)
DEP_SRCS = $(wildcard $(ULIST_SRC)/*.c) $(UIO_SRC)/uio.c $(UPRINTF_SRC)/uprintf.c
DEP_OBJS = $(patsubst $(ULIST_SRC)/%.c, $(OBJDIR)/ulist_%.o, $(wildcard $(ULIST_SRC)/*.c)) \
           $(OBJDIR)/uio.o $(OBJDIR)/uprintf.o

LIB      = $(BUILDDIR)/libutinydb.a

# Test
TEST_SRCS = $(TESTDIR)/test_main.c
TEST_BIN  = $(BUILDDIR)/test_runner

# Include paths
INCS     = -I$(INCDIR) -I$(SRCDIR) -I$(ULIST_INC) -I$(UIO_INC) -I$(UPRINTF_INC)

# Flags
CFLAGS_BASE  = -std=c11 -Wall -Wextra -Wpedantic -Wconversion -Werror $(INCS)
CFLAGS_REL   = $(CFLAGS_BASE) -O2
CFLAGS_DBG   = $(CFLAGS_BASE) -g -O0
CFLAGS_ASAN  = $(CFLAGS_DBG) -fsanitize=address,undefined -fno-omit-frame-pointer
LDFLAGS_ASAN = -fsanitize=address,undefined

# zlib (content codecs: gzip). Prefer plain -lz; fall back to the
# versioned soname on systems that ship libz.so.1 without the dev
# symlink. Override with: make ZLIB_LIBS=...
ZLIB_LIBS ?= $(shell printf 'int main(void){return 0;}' > /tmp/utinydb_zlib_probe.c && $(CC) /tmp/utinydb_zlib_probe.c -lz -o /tmp/utinydb_zlib_probe 2>/dev/null && echo -lz || echo -l:libz.so.1)

# ============================================================
# Targets
# ============================================================

.PHONY: build debug test test-asan test-threaded test-valgrind analyze clean check bench shared install demo

# --- Build (release) ---
build: CFLAGS = $(CFLAGS_REL)
build: $(LIB)

# --- Debug ---
debug: CFLAGS = $(CFLAGS_DBG)
debug: $(LIB)

# --- Library ---
$(LIB): $(OBJS) $(DEP_OBJS)
	@mkdir -p $(BUILDDIR)
	$(AR) rcs $@ $^

$(OBJDIR)/%.o: $(SRCDIR)/%.c
	@mkdir -p $(OBJDIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(OBJDIR)/ulist_%.o: $(ULIST_SRC)/%.c
	@mkdir -p $(OBJDIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(OBJDIR)/uio.o: $(UIO_SRC)/uio.c
	@mkdir -p $(OBJDIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(OBJDIR)/uprintf.o: $(UPRINTF_SRC)/uprintf.c
	@mkdir -p $(OBJDIR)
	$(CC) $(CFLAGS) -c $< -o $@

# --- Test (debug mode) ---
test: CFLAGS = $(CFLAGS_DBG)
test: $(LIB)
	$(CC) $(CFLAGS) -I$(TESTDIR) $(TEST_SRCS) -L$(BUILDDIR) -lutinydb $(ZLIB_LIBS) -o $(TEST_BIN)
	@echo ""
	@echo "=== Running tests ==="
	@$(TEST_BIN)

# --- Test with AddressSanitizer + UBSan ---
test-asan:
	@mkdir -p $(OBJDIR)
	$(CC) $(CFLAGS_ASAN) -I$(TESTDIR) $(SRCS) $(DEP_SRCS) $(TEST_SRCS) $(LDFLAGS_ASAN) $(ZLIB_LIBS) -o $(BUILDDIR)/test_asan
	@echo ""
	@echo "=== Running tests (ASan + UBSan) ==="
	@$(BUILDDIR)/test_asan

# --- Test with thread-safety enabled (POSIX) ---
test-threaded: CFLAGS = $(CFLAGS_DBG) -DUTINYDB_THREAD_SAFE
test-threaded:
	@mkdir -p $(OBJDIR) $(BUILDDIR)
	$(CC) $(CFLAGS) -DUTINYDB_THREAD_SAFE -pthread $(INCS) $(SRCS) $(DEP_SRCS) $(TESTDIR)/test_threaded.c -pthread -o $(BUILDDIR)/test_threaded
	@echo ""
	@echo "=== Running threaded tests (UTINYDB_THREAD_SAFE) ==="
	@$(BUILDDIR)/test_threaded

# --- Test with Valgrind ---
test-valgrind: CFLAGS = $(CFLAGS_DBG)
test-valgrind: $(LIB)
	$(CC) $(CFLAGS) -I$(TESTDIR) $(TEST_SRCS) -L$(BUILDDIR) -lutinydb $(ZLIB_LIBS) -o $(TEST_BIN)
	@echo ""
	@echo "=== Running tests (Valgrind) ==="
	valgrind --leak-check=full --show-leak-kinds=all --error-exitcode=1 --quiet $(TEST_BIN)

# --- Static analysis (Clang) ---
analyze:
	@echo "=== Clang Static Analyzer ==="
	scan-build --status-bugs $(CC) $(CFLAGS_DBG) $(SRCS) $(DEP_SRCS) $(TEST_SRCS) -I$(TESTDIR) -o /dev/null

# --- Clean ---
clean:
	rm -rf $(BUILDDIR)

# --- Full check ---
check: test-asan test-valgrind
	@echo ""
	@echo "========================================"
	@echo "  ALL CHECKS PASSED"
	@echo "========================================"

# --- Benchmarks (examples/bench.c) ---
bench: CFLAGS = $(CFLAGS_REL)
bench: $(LIB)
	$(CC) $(CFLAGS) $(EXDIR)/bench.c -L$(BUILDDIR) -lutinydb $(ZLIB_LIBS) -o $(BUILDDIR)/bench
	@$(BUILDDIR)/bench

# --- Shared library ---
shared: CFLAGS = $(CFLAGS_REL) -fPIC -DUTINYDB_BUILD_SHARED
shared:
	@mkdir -p $(BUILDDIR)/shared
	$(CC) $(CFLAGS) -shared $(SRCS) $(DEP_SRCS) $(ZLIB_LIBS) -o $(BUILDDIR)/shared/libutinydb.so
	@echo "Built $(BUILDDIR)/shared/libutinydb.so (kept out of $(BUILDDIR)/ so static linking stays default)"

# --- Install (PREFIX=/usr/local by default) ---
PREFIX ?= /usr/local
install: build
	mkdir -p $(PREFIX)/include $(PREFIX)/lib $(PREFIX)/lib/pkgconfig
	cp include/utinydb.h $(PREFIX)/include/
	cp $(LIB) $(PREFIX)/lib/
	sed -e 's|@PREFIX@|$(PREFIX)|g' utinydb.pc.in > $(PREFIX)/lib/pkgconfig/utinydb.pc
	@echo "Installed to $(PREFIX)"

# --- Demo ---
demo: CFLAGS = $(CFLAGS_DBG)
demo: $(LIB)
	$(CC) $(CFLAGS) $(EXDIR)/demo.c -L$(BUILDDIR) -lutinydb $(ZLIB_LIBS) -o $(BUILDDIR)/demo
	@$(BUILDDIR)/demo
