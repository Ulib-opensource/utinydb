# ============================================================
# UTinyDB (Java) — Makefile
# ============================================================
#   make test     build + run the test suite
#   make demo     build + run examples/Demo.java
#   make bench    build + run examples/Bench.java
#   make clean    remove build artifacts
#
# Compiler: uses `javac` when a JDK is installed, otherwise falls
# back to the bundled Eclipse compiler (tools/ecj.jar), which runs
# on any JRE (no JDK required).

JAVA ?= java
ECJ  ?= tools/ecj.jar

BUILD        = build
CLASSES      = $(BUILD)/classes
TEST_CLASSES = $(BUILD)/test-classes
EX_CLASSES   = $(BUILD)/examples

SRCS      = $(wildcard src/utinydb/*.java)
TEST_SRCS = $(wildcard tests/*.java)

JAVAC := $(shell command -v javac 2>/dev/null)

ifeq ($(JAVAC),)
  COMPILE    = $(JAVA) -jar $(ECJ) -17 -nowarn
  COMPILE_CP = $(JAVA) -jar $(ECJ) -17 -nowarn -cp $(CLASSES)
else
  COMPILE    = $(JAVAC) --release 17 -nowarn
  COMPILE_CP = $(JAVAC) --release 17 -nowarn -cp $(CLASSES)
endif

RUN_CP = $(CLASSES):$(TEST_CLASSES)
EX_CP  = $(CLASSES):$(EX_CLASSES)

.PHONY: test demo bench clean

# --- Library + tests ---
test:
	@mkdir -p $(CLASSES) $(TEST_CLASSES)
	$(COMPILE) -d $(CLASSES) $(SRCS)
	$(COMPILE_CP) -d $(TEST_CLASSES) $(TEST_SRCS)
	@echo ""
	@echo "=== Running tests ==="
	@$(JAVA) -cp $(RUN_CP) TestMain

# --- Demo ---
demo:
	@mkdir -p $(CLASSES) $(EX_CLASSES)
	$(COMPILE) -d $(CLASSES) $(SRCS)
	$(COMPILE_CP) -d $(EX_CLASSES) examples/Demo.java
	@$(JAVA) -cp $(EX_CP) Demo

# --- Bench (micro-benchmark) ---
bench:
	@mkdir -p $(CLASSES) $(EX_CLASSES)
	$(COMPILE) -d $(CLASSES) $(SRCS)
	$(COMPILE_CP) -d $(EX_CLASSES) examples/Bench.java
	@$(JAVA) -cp $(EX_CP) Bench

# --- Clean ---
clean:
	rm -rf $(BUILD)
