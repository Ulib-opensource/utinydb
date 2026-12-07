/**
 * utest — mini test framework (same spirit as the C / C++ suites).
 *
 * Each test is a static no-arg method; TestMain registers them with
 * {@code UTest.run("name", TestClass::method)}. A test passes when no
 * assertion failed and no exception escaped.
 */
public final class UTest {
    static int passCount = 0;
    static int failCount = 0;
    static boolean currentFailed = false;
    static String currentName = "";

    private UTest() {
    }

    /** Like Runnable but may throw checked exceptions (I/O in tests). */
    interface Body {
        void run() throws Exception;
    }

    static void run(String name, Body body) {
        currentName = name;
        currentFailed = false;
        System.out.println("  RUN  " + name);
        try {
            body.run();
        } catch (Throwable t) {
            currentFailed = true;
            System.out.println("    EXCEPTION: " + t);
        }
        if (currentFailed) {
            failCount++;
            System.out.println("  FAIL " + name);
        } else {
            passCount++;
            System.out.println("  OK   " + name);
        }
    }

    static void check(boolean cond, String msg) {
        if (!cond) {
            currentFailed = true;
            System.out.println("    FAIL: " + msg);
        }
    }

    static void eq(long actual, long expected, String msg) {
        if (actual != expected) {
            currentFailed = true;
            System.out.println("    FAIL: " + msg + " (got " + actual + ", expected " + expected + ")");
        }
    }

    static void eqD(double actual, double expected, String msg) {
        if (Double.compare(actual, expected) != 0) {
            currentFailed = true;
            System.out.println("    FAIL: " + msg + " (got " + actual + ", expected " + expected + ")");
        }
    }

    static void eqObj(Object actual, Object expected, String msg) {
        boolean ok;
        if (actual instanceof Number && expected instanceof Number) {
            // Long(1) vs Integer(1) must compare equal
            ok = ((Number) actual).doubleValue() == ((Number) expected).doubleValue();
        } else {
            ok = actual == null ? expected == null : actual.equals(expected);
        }
        if (!ok) {
            currentFailed = true;
            System.out.println("    FAIL: " + msg + " (got " + actual + ", expected " + expected + ")");
        }
    }

    static void isNull(Object o, String msg) {
        check(o == null, msg + " (expected null, got " + o + ")");
    }

    static void notNull(Object o, String msg) {
        check(o != null, msg + " (expected non-null)");
    }

    /** Run a body that must throw; returns quietly otherwise. */
    static boolean throwsIllegalArgument(Runnable body) {
        try {
            body.run();
            return false;
        } catch (IllegalArgumentException e) {
            return true;
        }
    }

    static boolean throwsNoSuchElement(Runnable body) {
        try {
            body.run();
            return false;
        } catch (java.util.NoSuchElementException e) {
            return true;
        }
    }

    static int summary() {
        System.out.println();
        System.out.println("========================================");
        System.out.println("  " + passCount + " passed, " + failCount + " failed");
        System.out.println("========================================");
        return failCount;
    }
}
