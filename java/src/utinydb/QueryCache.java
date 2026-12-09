package utinydb;

import java.util.ArrayList;
import java.util.Iterator;
import java.util.List;

/**
 * Small LRU-ish query result cache keyed by
 * (collection, condition, options) — python {@code QueryCache}
 * parity.
 *
 * <p>Enabled with {@link Database#enableQueryCache()}; only document
 * conditions are cached ({@code findAll()}/null condition mirrors
 * python's non-dict condition: never cached). Entries borrow the
 * live {@link Doc} handles {@code find()} already returns and are
 * dropped on any mutation of the affected collection — a hit is
 * always exactly what a fresh find would return.
 *
 * <p>Python deep-copies results because python {@code find()}
 * returns copies; here {@code find()} returns live handles by
 * contract, so mutating a hit mutates the stored document (the
 * usual live-handle caveat).
 */
public final class QueryCache {

    /** Lookups/puts are skipped while false (python parity:
     *  entries and counters are kept). */
    public boolean enabled = true;

    private static final String SEP = "\u001F";

    private final int maxSize;
    private long hits;
    private long misses;

    private static final class Entry {
        final String key;               // coll + SEP + cond+opts
        final List<Doc> refs;           // borrowed
        Entry(String key, List<Doc> refs) {
            this.key = key;
            this.refs = refs;
        }
    }

    private final ArrayList<Entry> entries = new ArrayList<>(); // LRU

    /** @throws IllegalArgumentException when {@code maxSize < 1}
     *  (python {@code ValueError}). */
    public QueryCache(int maxSize) {
        if (maxSize < 1) {
            throw new IllegalArgumentException(
                    "cache_size must be >= 1");
        }
        this.maxSize = maxSize;
    }

    public long hits() {
        return hits;
    }

    public long misses() {
        return misses;
    }

    public int size() {
        return entries.size();
    }

    /** Drop entries for one collection; {@code null}/empty drops
     *  everything. */
    public void invalidate(String collection) {
        if (collection == null || collection.isEmpty()) {
            entries.clear();
            return;
        }
        String prefix = collection + SEP;
        Iterator<Entry> it = entries.iterator();
        while (it.hasNext()) {
            if (it.next().key.startsWith(prefix)) it.remove();
        }
    }

    /** Drop every entry (counters untouched). */
    public void clear() {
        entries.clear();
    }

    /* ---- internal (used by Collection::find) ---- */

    boolean get(String coll, String key, List<Doc> out) {
        if (!enabled) return false;
        String full = coll + SEP + key;
        for (int i = 0; i < entries.size(); i++) {
            if (entries.get(i).key.equals(full)) {
                Entry e = entries.remove(i);      // move to LRU end
                entries.add(e);
                hits++;
                out.addAll(e.refs);
                return true;
            }
        }
        misses++;
        return false;
    }

    void put(String coll, String key, List<Doc> refs) {
        if (!enabled) return;
        String full = coll + SEP + key;
        entries.removeIf(e -> e.key.equals(full));
        entries.add(new Entry(full, new ArrayList<>(refs)));
        while (entries.size() > maxSize) {
            entries.remove(0);                    // oldest first
        }
    }
}
