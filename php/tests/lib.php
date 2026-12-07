<?php
declare(strict_types=1);

/**
 * utest — mini test framework (same spirit as the C / C++ / Java suites).
 *
 * Each test is a function; run.php registers them with
 * run_test('name', 'test_name'). A test passes when no assertion
 * failed and no exception escaped.
 */

$GLOBALS['ut_pass'] = 0;
$GLOBALS['ut_fail'] = 0;
$GLOBALS['ut_failed'] = false;
$GLOBALS['ut_name'] = '';

function check(bool $cond, string $msg): void
{
    if (!$cond) {
        $GLOBALS['ut_failed'] = true;
        echo "    FAIL: {$msg}\n";
    }
}

/** Numeric-aware equality (counts, ids, enum cases...). */
function eq(mixed $actual, mixed $expected, string $msg): void
{
    $ok = false;
    if ((is_int($actual) || is_float($actual)) && (is_int($expected) || is_float($expected))) {
        $ok = $actual == $expected;
    } else {
        $ok = $actual === $expected;
    }
    if (!$ok) {
        $GLOBALS['ut_failed'] = true;
        $a = is_scalar($actual) || $actual === null ? var_export($actual, true) : get_debug_type($actual);
        $e = is_scalar($expected) || $expected === null ? var_export($expected, true) : get_debug_type($expected);
        echo "    FAIL: {$msg} (got {$a}, expected {$e})\n";
    }
}

function eqD(float $actual, float $expected, string $msg): void
{
    if ($actual !== $expected) {
        $GLOBALS['ut_failed'] = true;
        echo "    FAIL: {$msg} (got {$actual}, expected {$expected})\n";
    }
}

function isNull(mixed $o, string $msg): void
{
    if ($o !== null) {
        $GLOBALS['ut_failed'] = true;
        $v = is_scalar($o) ? var_export($o, true) : get_debug_type($o);
        echo "    FAIL: {$msg} (expected null, got {$v})\n";
    }
}

function notNull(mixed $o, string $msg): void
{
    if ($o === null) {
        $GLOBALS['ut_failed'] = true;
        echo "    FAIL: {$msg} (expected non-null)\n";
    }
}

/** Run $fn and return the exception class name it threw ('' if none). */
function throws(callable $fn): string
{
    try {
        $fn();
        return '';
    } catch (\Throwable $e) {
        return get_class($e);
    }
}

function run_test(string $name, callable $body): void
{
    $GLOBALS['ut_name'] = $name;
    $GLOBALS['ut_failed'] = false;
    echo "  RUN  {$name}\n";
    try {
        $body();
    } catch (\Throwable $t) {
        $GLOBALS['ut_failed'] = true;
        echo '    EXCEPTION: ' . get_class($t) . ': ' . $t->getMessage() . "\n";
    }
    if ($GLOBALS['ut_failed']) {
        $GLOBALS['ut_fail']++;
        echo "  FAIL {$name}\n";
    } else {
        $GLOBALS['ut_pass']++;
        echo "  OK   {$name}\n";
    }
}

function section(string $title): void
{
    echo "\n--- {$title} ---\n";
}

function summary(): int
{
    echo "\n========================================\n";
    echo "  {$GLOBALS['ut_pass']} passed, {$GLOBALS['ut_fail']} failed\n";
    echo "========================================\n";
    return $GLOBALS['ut_fail'];
}
