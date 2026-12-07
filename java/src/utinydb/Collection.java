package utinydb;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.Map;
import java.util.Objects;

/**
 * A named collection of documents.
 *
 * <p>Insert <b>clones</b> the given document and assigns it the next
 * auto-increment id. Returned {@link Doc} handles are live references
 * into the collection: mutating them directly bypasses
 * {@link #update(Doc, Doc)} validation and auto-save (documented escape
 * hatch, same policy as the C++ build) — prefer {@code update()} for
 * writes. Handles are invalidated by {@link #remove(Doc)},
 * {@link #clear()}, {@link Database#reload()} and
 * {@link Database#drop(String)}.</p>
 */
public final class Collection {
    private final String name;
    private final Database db;
    private final ArrayList<Doc> docs = new ArrayList<>();
    private int nextId = 1;

    Collection(String name, Database db) {
        this.name = name;
        this.db = db;
    }

    /* ------------------------------------------------------------ */
    /* Insert                                                        */
    /* ------------------------------------------------------------ */

    /**
     * Insert a copy of {@code doc}. Returns the <b>stored</b> copy
     * (live handle). A user-supplied {@code "_id"} is ignored.
     */
    public Doc insert(Doc doc) {
        Doc clone = doc.copy();
        clone.assignId(nextId++);
        clone.setValue("_id", (long) clone.getId());
        docs.add(clone);
        autoSave();
        return clone;
    }

    /**
     * Insert many documents with <b>one</b> save at the end (not one
     * save per insert). Returns the created ids, in order.
     */
    public List<Long> insertMany(List<Doc> batch) {
        List<Long> ids = new ArrayList<>(batch.size());
        boolean wrap = false;
        if (db != null && db.isAutoSave() && db.batchDepth() == 0 && !db.isReadOnly()) {
            db.beginBatch();
            wrap = true;
        }
        for (Doc d : batch) {
            ids.add((long) insert(d).getId());
        }
        if (wrap) db.endBatch();
        return ids;
    }

    /* ------------------------------------------------------------ */
    /* Find — live handles                                           */
    /* ------------------------------------------------------------ */

    /** Document by id, or {@code null}. */
    public Doc get(int id) {
        for (Doc d : docs) {
            if (d.getId() == id) return d;
        }
        return null;
    }

    /** First document matching the query (empty query matches all), or {@code null}. */
    public Doc findOne(Doc query) {
        for (Doc d : docs) {
            if (matches(d, query)) return d;
        }
        return null;
    }

    /** All documents matching the query (fresh list of live handles). */
    public List<Doc> find(Doc query) {
        List<Doc> out = new ArrayList<>();
        for (Doc d : docs) {
            if (matches(d, query)) out.add(d);
        }
        return out;
    }

    /** All documents (fresh list of live handles). */
    public List<Doc> findAll() {
        return new ArrayList<>(docs);
    }

    /** Whether at least one document matches. */
    public boolean exists(Doc query) {
        return findOne(query) != null;
    }

    /** Whether a document with this id exists (no {@code get() != null} noise). */
    public boolean existsId(int id) {
        return get(id) != null;
    }

    /* ------------------------------------------------------------ */
    /* Simple comparisons (never throw; wrong type = no match)       */
    /* ------------------------------------------------------------ */

    /** Int <b>and</b> double fields, compared numerically, {@code > bound}. */
    public List<Doc> findGt(String field, double bound) {
        return collect(d -> numMatch(d, field, bound, 0));
    }

    /** {@code >= bound} — see {@link #findGt(String, double)}. */
    public List<Doc> findGte(String field, double bound) {
        return collect(d -> numMatch(d, field, bound, 1));
    }

    /** {@code < bound} — see {@link #findGt(String, double)}. */
    public List<Doc> findLt(String field, double bound) {
        return collect(d -> numMatch(d, field, bound, 2));
    }

    /** {@code <= bound} — see {@link #findGt(String, double)}. */
    public List<Doc> findLte(String field, double bound) {
        return collect(d -> numMatch(d, field, bound, 3));
    }

    /** String fields containing the given substring. */
    public List<Doc> findContains(String field, String substr) {
        return collect(d -> {
            String s = d.getStr(field);
            return s != null && s.contains(substr);
        });
    }

    /** Documents where the field is present (any type). */
    public List<Doc> findHas(String field) {
        return collect(d -> d.has(field));
    }

    private static boolean numMatch(Doc d, String field, double bound, int op) {
        ValType t = d.getType(field);
        if (t != ValType.INT && t != ValType.DOUBLE) return false;
        double v = d.getDbl(field);
        switch (op) {
            case 0: return v > bound;
            case 1: return v >= bound;
            case 2: return v < bound;
            default: return v <= bound;
        }
    }

    private interface Pred {
        boolean test(Doc d);
    }

    private List<Doc> collect(Pred p) {
        List<Doc> out = new ArrayList<>();
        for (Doc d : docs) {
            if (p.test(d)) out.add(d);
        }
        return out;
    }

    /* ------------------------------------------------------------ */
    /* find with sort / limit / offset                               */
    /* ------------------------------------------------------------ */

    /**
     * Match, then sort / offset / limit. With {@code sortBy} set the
     * order is a deterministic total order (missing &lt; bool &lt;
     * numbers &lt; string, ties broken by {@code _id}); without it the
     * insertion order is kept.
     */
    public List<Doc> find(Doc query, FindOptions opts) {
        List<Doc> results = find(query);
        if (!opts.sortBy.isEmpty() && results.size() > 1) {
            final String key = opts.sortBy;
            if (opts.sortDesc) {
                results.sort((a, b) -> cmpTotal(b, a, key));
            } else {
                results.sort((a, b) -> cmpTotal(a, b, key));
            }
        }
        int n = results.size();
        int start = Math.max(0, Math.min(opts.offset, n));
        int end = n;
        if (opts.limit >= 0 && start + opts.limit < n) end = start + opts.limit;
        if (start == 0 && end == n) return results;
        return new ArrayList<>(results.subList(start, end));
    }

    private static int rank(Object v) {
        if (v == null) return 0;                     // missing or explicit null
        if (v instanceof Boolean) return 1;
        if (v instanceof Long || v instanceof Double) return 2;
        if (v instanceof String) return 3;
        return 0;
    }

    private static double num(Object v) {
        if (v instanceof Long) return (Long) v;
        if (v instanceof Double) return (Double) v;
        return 0;
    }

    private static int cmpTotal(Doc a, Doc b, String field) {
        Object va = a.fields().get(field);
        Object vb = b.fields().get(field);
        int ra = rank(va);
        int rb = rank(vb);
        if (ra != rb) return Integer.compare(ra, rb);
        int c = 0;
        if (ra == 1) {
            c = Boolean.compare((Boolean) va, (Boolean) vb);
        } else if (ra == 2) {
            c = Double.compare(num(va), num(vb));
        } else if (ra == 3) {
            c = ((String) va).compareTo((String) vb);
        }
        if (c == 0) c = Integer.compare(a.getId(), b.getId());
        return c;
    }

    /* ------------------------------------------------------------ */
    /* Count / update / delete                                       */
    /* ------------------------------------------------------------ */

    /** Number of documents. */
    public int count() {
        return docs.size();
    }

    /**
     * Merge {@code data} into every matching document. Returns the
     * number of updated documents. An {@code "_id"} field in
     * {@code data} is never applied.
     */
    public int update(Doc query, Doc data) {
        int updated = 0;
        for (Doc d : docs) {
            if (matches(d, query)) {
                merge(d, data);
                updated++;
            }
        }
        if (updated > 0) autoSave();
        return updated;
    }

    /** Update one document by id. Returns {@code false} if no such id. */
    public boolean updateById(int id, Doc data) {
        Doc d = get(id);
        if (d == null) return false;
        merge(d, data);
        autoSave();
        return true;
    }

    /** Delete every matching document. Returns the number deleted. */
    public int remove(Doc query) {
        int deleted = 0;
        for (int i = docs.size() - 1; i >= 0; i--) {
            if (matches(docs.get(i), query)) {
                docs.remove(i);
                deleted++;
            }
        }
        if (deleted > 0) autoSave();
        return deleted;
    }

    /** Delete one document by id. Returns {@code false} if no such id. */
    public boolean removeById(int id) {
        for (int i = 0; i < docs.size(); i++) {
            if (docs.get(i).getId() == id) {
                docs.remove(i);
                autoSave();
                return true;
            }
        }
        return false;
    }

    /** Delete every document (keeps the collection). */
    public void clear() {
        if (docs.isEmpty()) return;
        docs.clear();
        autoSave();
    }

    /* ------------------------------------------------------------ */
    /* Matching / merging                                            */
    /* ------------------------------------------------------------ */

    private static boolean matches(Doc doc, Doc query) {
        if (query.fields().isEmpty()) return true;
        for (Map.Entry<String, Object> e : query.fields().entrySet()) {
            if (!doc.fields().containsKey(e.getKey())) return false;
            if (!Objects.equals(doc.fields().get(e.getKey()), e.getValue())) return false;
        }
        return true;
    }

    private static void merge(Doc target, Doc data) {
        for (Map.Entry<String, Object> e : data.fields().entrySet()) {
            if ("_id".equals(e.getKey())) continue;   // _id is immutable
            target.setValue(e.getKey(), e.getValue());
        }
    }

    private void autoSave() {
        if (db == null) return;
        db.markDirty();
        if (db.isAutoSave() && db.batchDepth() == 0 && !db.isReadOnly() && !db.path().isEmpty()) {
            db.save();
        }
    }

    /* ------------------------------------------------------------ */
    /* Aggregations                                                  */
    /* ------------------------------------------------------------ */

    /** Smallest int/double field value; 0 when none. */
    public long minInt(String field) {
        boolean found = false;
        long result = 0;
        for (Doc d : docs) {
            ValType t = d.getType(field);
            if (t != ValType.INT && t != ValType.DOUBLE) continue;
            long v = d.getInt(field);
            if (!found || v < result) {
                result = v;
                found = true;
            }
        }
        return result;
    }

    /** Largest int/double field value; 0 when none. */
    public long maxInt(String field) {
        boolean found = false;
        long result = 0;
        for (Doc d : docs) {
            ValType t = d.getType(field);
            if (t != ValType.INT && t != ValType.DOUBLE) continue;
            long v = d.getInt(field);
            if (!found || v > result) {
                result = v;
                found = true;
            }
        }
        return result;
    }

    /** Average of int/double field values; 0.0 when none. */
    public double avg(String field) {
        double sum = 0;
        int n = 0;
        for (Doc d : docs) {
            ValType t = d.getType(field);
            if (t == ValType.INT || t == ValType.DOUBLE) {
                sum += d.getDbl(field);
                n++;
            }
        }
        return n > 0 ? sum / n : 0.0;
    }

    /** Sum of int/double field values; 0 when none. */
    public long sumInt(String field) {
        long sum = 0;
        for (Doc d : docs) {
            ValType t = d.getType(field);
            if (t == ValType.INT || t == ValType.DOUBLE) {
                sum += d.getInt(field);
            }
        }
        return sum;
    }

    /* ------------------------------------------------------------ */
    /* Metadata / parser hooks                                       */
    /* ------------------------------------------------------------ */

    /** The collection name. */
    public String name() {
        return name;
    }

    /** Next auto-increment id (used by the JSON parser to repair missing _id). */
    public int peekNextId() {
        return nextId;
    }

    /**
     * Add a pre-built document directly, preserving its id (used by the
     * JSON parser — not part of the public mutation API).
     */
    void addDocRaw(Doc doc) {
        if (doc.getId() >= nextId) nextId = doc.getId() + 1;
        docs.add(doc);
    }

    /** Number of documents (for the JSON writer). */
    public int docCount() {
        return docs.size();
    }

    /** Document by position (for the JSON writer). */
    public Doc docAt(int i) {
        return docs.get(i);
    }
}
