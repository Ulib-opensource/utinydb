package utinydb;

import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.Map;
import java.util.Optional;
import java.util.OptionalDouble;
import java.util.OptionalLong;

/**
 * A document: an ordered set of flat key/value fields plus an id.
 *
 * <h2>_id immutability</h2>
 * Once a document carries a real id (assigned by
 * {@link Collection#insert(Doc)} or loaded from disk), writes to the
 * {@code "_id"} field are ignored: {@code setInt("_id", ...)},
 * {@code setStr("_id", ...)} and {@code removeField("_id")} are all
 * no-ops. {@code Collection.update()} never applies an {@code "_id"}
 * field either.
 *
 * <h2>Lifetime</h2>
 * {@link #getStr(String)} returns an internal {@link String} — strings
 * are immutable in Java so the reference stays valid for the life of
 * the document. The map returned by {@link #fields()} is an
 * unmodifiable <i>view</i>: it is invalidated by any mutation of this
 * document (copy it if you need a stable snapshot).
 */
public final class Doc {
    private final LinkedHashMap<String, Object> fields = new LinkedHashMap<>();
    private int id = -1;

    /* ------------------------------------------------------------ */
    /* Setters                                                       */
    /* ------------------------------------------------------------ */

    /** Ignored when the document already has an id and {@code key} is {@code "_id"}. */
    public void setStr(String key, String val) {
        if (guarded(key)) return;
        fields.put(key, val);
    }

    /** Ignored when the document already has an id and {@code key} is {@code "_id"}. */
    public void setInt(String key, long val) {
        if (guarded(key)) return;
        fields.put(key, val);
    }

    /** Ignored when the document already has an id and {@code key} is {@code "_id"}. */
    public void setDbl(String key, double val) {
        if (guarded(key)) return;
        fields.put(key, val);
    }

    /** Ignored when the document already has an id and {@code key} is {@code "_id"}. */
    public void setBool(String key, boolean val) {
        if (guarded(key)) return;
        fields.put(key, val);
    }

    /** Ignored when the document already has an id and {@code key} is {@code "_id"}. */
    public void setNull(String key) {
        if (guarded(key)) return;
        fields.put(key, null);
    }

    private boolean guarded(String key) {
        return "_id".equals(key) && id >= 0;
    }

    /* ------------------------------------------------------------ */
    /* Getters — lenient (default when missing)                      */
    /* ------------------------------------------------------------ */

    /** Value as string, or {@code null} if missing or not a string. */
    public String getStr(String key) {
        Object v = fields.get(key);
        return v instanceof String ? (String) v : null;
    }

    /**
     * Value as integer. Accepts int and double fields (truncated) and
     * booleans (1/0), like the C/C++ builds. Returns 0 when missing.
     * Use {@link #tryGetInt(String)} to distinguish "absent" from 0.
     */
    public long getInt(String key) {
        Object v = fields.get(key);
        if (v instanceof Long) return (Long) v;
        if (v instanceof Double) return (long) (double) (Double) v;
        if (v instanceof Boolean) return (Boolean) v ? 1 : 0;
        return 0;
    }

    /** Value as double. Accepts int and double fields. Returns 0.0 when missing. */
    public double getDbl(String key) {
        Object v = fields.get(key);
        if (v instanceof Double) return (Double) v;
        if (v instanceof Long) return (Long) v;
        return 0.0;
    }

    /** Value as boolean. Only a real boolean field returns true. */
    public boolean getBool(String key) {
        Object v = fields.get(key);
        return v instanceof Boolean && (Boolean) v;
    }

    /** Type of the field, {@link ValType#NULL} when missing. */
    public ValType getType(String key) {
        Object v = fields.get(key);
        if (v == null) return ValType.NULL;
        if (v instanceof Boolean) return ValType.BOOL;
        if (v instanceof Long) return ValType.INT;
        if (v instanceof Double) return ValType.DOUBLE;
        if (v instanceof String) return ValType.STRING;
        if (v instanceof java.util.Map) return ValType.OBJECT;
        if (v instanceof java.util.List) return ValType.ARRAY;
        return ValType.NULL;
    }

    /* ------------------------------------------------------------ */
    /* Strict getters — Optional (no silent defaults)                */
    /* ------------------------------------------------------------ */

    /** Strict string lookup: present <b>and</b> exactly a string. */
    public Optional<String> tryGetStr(String key) {
        Object v = fields.get(key);
        return v instanceof String ? Optional.of((String) v) : Optional.empty();
    }

    /** Strict integer lookup: present <b>and</b> exactly an int field. */
    public OptionalLong tryGetInt(String key) {
        Object v = fields.get(key);
        return v instanceof Long ? OptionalLong.of((Long) v) : OptionalLong.empty();
    }

    /** Strict double lookup: present <b>and</b> exactly a double field. */
    public OptionalDouble tryGetDbl(String key) {
        Object v = fields.get(key);
        return v instanceof Double ? OptionalDouble.of((Double) v) : OptionalDouble.empty();
    }

    /** Strict boolean lookup: present <b>and</b> exactly a boolean field. */
    public Optional<Boolean> tryGetBool(String key) {
        Object v = fields.get(key);
        return v instanceof Boolean ? Optional.of((Boolean) v) : Optional.empty();
    }

    /* ------------------------------------------------------------ */
    /* Utilities                                                     */
    /* ------------------------------------------------------------ */

    /** Whether the field exists (a {@code null} value still counts). */
    public boolean has(String key) {
        return fields.containsKey(key);
    }

    /** The document id, or -1 before insertion. */
    public int getId() {
        return id;
    }

    /** Number of fields. */
    public int fieldCount() {
        return fields.size();
    }

    /**
     * Remove a field. Removing {@code "_id"} from a document that has a
     * real id is ignored (the id is immutable).
     */
    public void removeField(String key) {
        if (guarded(key)) return;
        fields.remove(key);
    }

    /** Deep-ish copy: same field values (strings immutable), same id. */
    public Doc copy() {
        Doc out = new Doc();
        for (Map.Entry<String, Object> e : fields.entrySet()) {
            out.fields.put(e.getKey(), deepCopy(e.getValue()));
        }
        out.id = this.id;
        return out;
    }

    /** Deep copy for nested values (maps/lists), identity for scalars. */
    private static Object deepCopy(Object v) {
        if (v instanceof java.util.Map<?, ?> m) {
            java.util.Map<String, Object> out = new java.util.LinkedHashMap<>();
            for (Map.Entry<?, ?> e : m.entrySet()) {
                out.put(String.valueOf(e.getKey()), deepCopy(e.getValue()));
            }
            return out;
        }
        if (v instanceof java.util.List<?> l) {
            java.util.List<Object> out = new java.util.ArrayList<>(l.size());
            for (Object o : l) {
                out.add(deepCopy(o));
            }
            return out;
        }
        return v;                   /* scalars are immutable */
    }

    /**
     * Unmodifiable view of the fields in insertion order. The view is
     * invalidated by any mutation of this document.
     */
    public Map<String, Object> fields() {
        return Collections.unmodifiableMap(fields);
    }

    /** Re-read the {@code "_id"} field into the id slot (used by the parser). */
    void syncIdFromField() {
        if (has("_id")) id = (int) getInt("_id");
    }

    /* ------------------------------------------------------------ */
    /* Package-internal (used by Collection / Json)                  */
    /* ------------------------------------------------------------ */

    /** Bypasses the {@code _id} guard — for insert/parse repair only. */
    /** Store an arbitrary value (String/Long/Double/Boolean/null,
     *  Map = nested object, List = nested array). */
    public void setValue(String key, Object val) {
        fields.put(key, val);
    }

    /** Assigns the id slot directly (no field write). */
    void assignId(int newId) {
        id = newId;
    }
}
