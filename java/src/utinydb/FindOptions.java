package utinydb;

/**
 * Sort / limit / offset options for {@link Collection#find(Doc, FindOptions)}.
 *
 * <p>The sort is a <b>total order</b> and deterministic across runs:
 * missing/null &lt; boolean &lt; numbers (int and double compare
 * numerically) &lt; string, ties broken by {@code _id}.</p>
 */
public final class FindOptions {
    /** Max rows to return; negative = unlimited. */
    public int limit = -1;
    /** Rows to skip after matching and sorting. */
    public int offset = 0;
    /** Field to sort on; empty = keep insertion order. */
    public String sortBy = "";
    /** Sort direction (only used when {@link #sortBy} is set). */
    public boolean sortDesc = false;

    public FindOptions() {
    }

    /** Convenience: {@code new FindOptions().limit(10).sortBy("age")}. */
    public FindOptions limit(int limit) {
        this.limit = limit;
        return this;
    }

    public FindOptions offset(int offset) {
        this.offset = offset;
        return this;
    }

    public FindOptions sortBy(String field) {
        this.sortBy = field;
        return this;
    }

    public FindOptions sortDesc(boolean desc) {
        this.sortDesc = desc;
        return this;
    }
}
