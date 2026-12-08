package utinydb;

import java.util.ArrayList;
import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

/**
 * In-memory field index (python {@code utinydb.index} parity).
 *
 * <p>Keys canonicalise values so {@code int 5} and {@code double 5.0}
 * produce the same key (python dict-key equality); a MISSING field is
 * a distinct key from {@code null} (python {@code _MISSING} sentinel).
 * A unique violation throws {@link UniqueException} (python
 * {@code UniqueError < ConstraintError}).</p>
 *
 * <p>Keys are never persisted — only the declarations live in
 * {@code _meta.indexes}; keys are rebuilt from the documents at open.
 * </p>
 */
final class Index {

    /** Sentinel for "path not found" (an explicit null is NOT missing). */
    private static final Object MISSING = new Object();

    final List<String> fields;
    final boolean unique;
    private final LinkedHashMap<String, ArrayList<Doc>> entries =
            new LinkedHashMap<>();

    Index(List<String> fields, boolean unique) {
        this.fields = Collections.unmodifiableList(
                new ArrayList<>(fields));
        this.unique = unique;
    }

    /* ------------------------------------------------------------ */
    /* canonical keys                                               */
    /* ------------------------------------------------------------ */

    private static void canonStr(StringBuilder out, String s) {
        out.append('S').append(s.length()).append(':').append(s);
    }

    private static void canonValue(StringBuilder out, Object v) {
        if (v == null) {
            out.append('N');
        } else if (v instanceof Boolean b) {
            out.append(b ? 'T' : 'F');
        } else if (v instanceof Number n) {
            /* python: int/float keys unify — canonicalise as double */
            out.append('D').append(Double.toString(n.doubleValue()));
        } else if (v instanceof String s) {
            canonStr(out, s);
        } else if (v instanceof Map<?, ?> m) {
            out.append('O');
            for (Map.Entry<?, ?> e : m.entrySet()) {
                canonStr(out, String.valueOf(e.getKey()));
                canonValue(out, e.getValue());
            }
            out.append('o');
        } else if (v instanceof List<?> a) {
            out.append('A');
            for (Object item : a) canonValue(out, item);
            out.append('a');
        } else {
            /* unknown carrier — fall back to its string form */
            canonStr(out, v.toString());
        }
    }

    /**
     * python {@code _resolve}: dot paths walk into OBJECTS only; a
     * missing path yields {@link #MISSING} (distinct from null).
     */
    private static Object resolve(Doc doc, String field) {
        Object cur = doc;
        int start = 0;
        for (;;) {
            int dot = field.indexOf('.', start);
            String part = dot < 0 ? field.substring(start)
                    : field.substring(start, dot);
            Object v;
            if (cur instanceof Doc d) {
                Map<String, Object> f = d.fields();
                if (!f.containsKey(part)) return MISSING;
                v = f.get(part);
            } else if (cur instanceof Map<?, ?> m) {
                if (!m.containsKey(part)) return MISSING;
                v = m.get(part);
            } else {
                return MISSING;              /* walk into non-object */
            }
            if (dot < 0) return v;
            start = dot + 1;
            if (!(v instanceof Doc) && !(v instanceof Map)) {
                return MISSING;              /* only objects walk */
            }
            cur = v;
        }
    }

    /** Canonical key of {@code doc} for this index (may be a MISSING key). */
    static String keyOf(List<String> fields, Doc doc) {
        StringBuilder key = new StringBuilder();
        for (int i = 0; i < fields.size(); i++) {
            if (i > 0) key.append('\u001E');
            Object v = resolve(doc, fields.get(i));
            if (v == MISSING) {
                key.append('M');             /* MISSING sentinel */
            } else {
                canonValue(key, v);
            }
        }
        return key.toString();
    }

    /**
     * Canonical key of a <b>condition</b>: every index field must be a
     * top-level key of {@code cond}. Returns {@code ""} when a key is
     * absent — a real key is never empty (every part emits ≥ 1 char),
     * so the caller falls back to a full scan.
     */
    static String keyFrom(List<String> fields, Doc cond) {
        StringBuilder key = new StringBuilder();
        Map<String, Object> cf = cond.fields();
        for (int i = 0; i < fields.size(); i++) {
            if (i > 0) key.append('\u001E');
            String f = fields.get(i);
            if (!cf.containsKey(f)) return "";
            canonValue(key, cf.get(f));
        }
        return key.toString();
    }

    /* ------------------------------------------------------------ */
    /* entries                                                       */
    /* ------------------------------------------------------------ */

    ArrayList<Doc> find(String key) {
        return entries.get(key);
    }

    void add(Doc doc) {
        String key = keyOf(fields, doc);
        ArrayList<Doc> bucket = entries.get(key);
        if (unique && bucket != null && !bucket.isEmpty()) {
            throw new UniqueException(
                    "Unique constraint failed on field '"
                    + String.join(",", fields)
                    + "': value already exists");
        }
        if (bucket == null) {
            bucket = new ArrayList<>();
            entries.put(key, bucket);
        }
        bucket.add(doc);
    }

    void remove(Doc doc) {
        String key = keyOf(fields, doc);
        ArrayList<Doc> bucket = entries.get(key);
        if (bucket == null) return;
        bucket.removeIf(d -> d == doc || d.getId() == doc.getId());
        if (bucket.isEmpty()) entries.remove(key);
    }

    void clear() {
        entries.clear();
    }

    void rebuild(List<Doc> docs) {
        clear();
        for (Doc d : docs) add(d);           /* may throw UniqueException */
    }
}
