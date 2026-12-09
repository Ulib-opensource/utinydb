package utinydb;

import java.util.ArrayList;
import java.util.Collections;
import java.util.HashSet;
import java.util.LinkedHashMap;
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
    private Database db;                 // non-final: transaction swap

    /* ---- schema + light foreign keys (session-level) ---- */
    private static final class FieldRule {
        final String field;
        final FieldSpec spec;
        FieldRule(String field, FieldSpec spec) {
            this.field = field;
            this.spec = spec;
        }
    }
    private static final class FkDef {
        final String field, refCollection, refField;
        FkDef(String field, String refCollection, String refField) {
            this.field = field;
            this.refCollection = refCollection;
            this.refField = refField;
        }
    }
    private final java.util.List<FieldRule> schemaRules = new ArrayList<>();
    private final java.util.List<FkDef> fks = new ArrayList<>();
    private final ArrayList<Doc> docs = new ArrayList<>();
    private int nextId = 1;

    /* ---- field indexes (persisted in _meta.indexes, F6) ---- */
    private final java.util.List<Index> indexes = new ArrayList<>();

    /** Point this handle at another database (transaction commit). */
    void rebindDb(Database db) {
        this.db = db;
    }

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
    /* ============================================================ */
    /* Hooks (python HookManager / collection.before|after parity)  */
    /* ============================================================ */

    /** before(op, fn): {@code fn} may mutate the payload in place;
     *  for insert/update a returned Doc substitutes it (null = keep
     *  as mutated). For 'delete' the return is discarded (python
     *  ignores it too) — in-place mutations still apply.
     *  Throwing (a RuntimeException) aborts the operation; work
     *  already committed earlier in the same call stays committed
     *  (python exceptions propagate the same way). */
    @FunctionalInterface
    public interface DocHook {
        Doc apply(Doc doc);
    }

    /** after(op, fn): observe only; throwing aborts the same way. */
    @FunctionalInterface
    public interface VoidHook {
        void accept(Doc doc);
    }

    /** before-update hook on the ops path (read-only op list). */
    @FunctionalInterface
    public interface OpsHook {
        void accept(java.util.List<Op> ops);
    }

    private record BeforeHook(String event, DocHook fn) {}
    private record AfterHook(String event, VoidHook fn) {}

    private final java.util.ArrayList<BeforeHook> beforeHooks =
            new java.util.ArrayList<>();
    private final java.util.ArrayList<AfterHook> afterHooks =
            new java.util.ArrayList<>();
    private final java.util.ArrayList<OpsHook> opsHooks =
            new java.util.ArrayList<>();

    /** Register a before hook; {@code op} is python's operation
     *  name ('insert', 'update', 'delete', ...). Registration
     *  order = call order. */
    public void before(String op, DocHook fn) {
        if (fn != null) beforeHooks.add(new BeforeHook("before_" + op, fn));
    }

    /** Register an after hook (same op names). */
    public void after(String op, VoidHook fn) {
        if (fn != null) afterHooks.add(new AfterHook("after_" + op, fn));
    }

    /** Ops-payload variant of before("update") — python passes the
     *  op list through the same before_update event. */
    public void beforeUpdateOps(OpsHook fn) {
        if (fn != null) opsHooks.add(fn);
    }

    private boolean hasBefore(String event) {
        for (BeforeHook h : beforeHooks)
            if (h.event().equals(event)) return true;
        return false;
    }

    /** Run every before hook for {@code event}; may mutate
     *  {@code d} in place and return a substitute (caller decides
     *  whether to apply it). */
    private Doc runBefore(String event, Doc d) {
        for (BeforeHook h : beforeHooks) {
            if (!h.event().equals(event)) continue;
            Doc repl = h.fn().apply(d);        // may throw -> abort
            if (repl != null) d = repl;
        }
        return d;
    }

    private void runAfter(String event, Doc d) {
        for (AfterHook h : afterHooks) {
            if (!h.event().equals(event)) continue;
            h.fn().accept(d);                  // may throw -> abort
        }
    }

    private void runBeforeOps(java.util.List<Op> ops) {
        for (OpsHook h : opsHooks)
            h.accept(ops);                     // may throw -> abort
    }

    public Doc insert(Doc doc) {
        Doc clone = doc.copy();
        /* python: before_insert runs on the copy BEFORE the id is
         * assigned (the hook may substitute the document) */
        clone = runBefore("before_insert", clone);
        clone.assignId(nextId++);
        clone.setValue("_id", (long) clone.getId());
        /* python: hooks -> id -> schema validate -> store */
        validateSchema(clone, true);   /* throws -> clone discarded */
        indexesBeforeInsert(clone);    /* unique: throws BEFORE store */
        docs.add(clone);
        indexesAfterInsert(clone);     /* non-unique indexes */
        if (db != null) db.invalidateCache(name);
        autoSave();
        /* python: after_insert observes the stored doc (exceptions
         * propagate AFTER the insert — the doc stays) */
        runAfter("after_insert", clone);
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
        try {
            for (Doc d : batch) {
                ids.add((long) insert(d).getId());
            }
        } finally {
            /* a throwing hook must not leave the batch depth stuck */
            if (wrap) db.endBatch();
        }
        return ids;
    }

    /* ------------------------------------------------------------ */
    /* Schema + light foreign keys (python schema.py parity)         */
    /* ------------------------------------------------------------ */

    /**
     * Declare (or replace) validation rules for fields — session-level,
     * not persisted (python Collection.schema). Re-declaring a field
     * replaces its rule (python dict semantics).
     *
     * @throws IllegalArgumentException when a default does not match
     *         the declared type (python QueryError)
     */
    public Collection schema(java.util.Map<String, FieldSpec> spec) {
        for (java.util.Map.Entry<String, FieldSpec> e : spec.entrySet()) {
            FieldSpec fs = e.getValue();
            if (fs.hasDefault && !fs.types.isEmpty()
                    && !typeOk(fs.defaultValue, fs.types)) {
                throw new IllegalArgumentException(
                        "default for field '" + e.getKey()
                        + "' does not match its type");
            }
            schemaRules.removeIf(r -> r.field.equals(e.getKey()));
            schemaRules.add(new FieldRule(e.getKey(), fs));
        }
        return this;
    }

    /** Light foreign key on {@code refCollection._id} (python parity). */
    public Collection foreignKey(String field, String refCollection) {
        return foreignKey(field, refCollection, "_id");
    }

    /**
     * Light foreign key: the value must exist in
     * {@code refCollection.refField}. Validated on insert/update only —
     * no cascade, no repair on delete ("light FK").
     */
    public Collection foreignKey(String field, String refCollection,
                                 String refField) {
        fks.add(new FkDef(field, refCollection, refField));
        return this;
    }

    /** Declared field names, in declaration order (python schema_fields). */
    public List<String> schemaFields() {
        List<String> out = new ArrayList<>(schemaRules.size());
        for (FieldRule r : schemaRules) {
            out.add(r.field);
        }
        return out;
    }

    /* ------------------------------------------------------------ */
    /* Field indexes (python index.py parity — persisted)            */
    /* ------------------------------------------------------------ */

    /** One declared index: fields in declaration order + unique flag
     *  (python {@code indexes()} entry). */
    public record IndexInfo(java.util.List<String> fields, boolean unique) {}

    /**
     * Create (or replace) an index on one or more fields — dot paths
     * walk into nested objects (python {@code _resolve}). Re-creating
     * the same field list replaces it (python dict overwrite).
     *
     * @param fields at least one field name
     * @throws IllegalArgumentException when {@code fields} is empty
     */
    public void createIndex(String... fields) {
        java.util.List<String> fl = List.of(fields);
        if (fl.isEmpty()) {
            throw new IllegalArgumentException("index needs at least one field");
        }
        for (int i = 0; i < indexes.size(); i++) {
            if (indexes.get(i).fields.equals(fl)) {
                Index fresh = new Index(fl, false);
                fresh.rebuild(docs);        /* cannot fail: non-unique */
                indexes.set(i, fresh);
                return;
            }
        }
        Index ix = new Index(fl, false);
        ix.rebuild(docs);
        indexes.add(ix);
    }

    /**
     * Create (or replace) a UNIQUE index. Building it over data that
     * already violates uniqueness throws {@link UniqueException} and
     * the index is NOT stored (python).
     *
     * @param fields at least one field name
     * @throws IllegalArgumentException when {@code fields} is empty
     * @throws UniqueException when existing documents collide
     */
    public void createUniqueIndex(String... fields) {
        java.util.List<String> fl = List.of(fields);
        if (fl.isEmpty()) {
            throw new IllegalArgumentException("index needs at least one field");
        }
        Index fresh = new Index(fl, true);
        fresh.rebuild(docs);                /* throws — NOT stored */
        for (int i = 0; i < indexes.size(); i++) {
            if (indexes.get(i).fields.equals(fl)) {
                indexes.set(i, fresh);
                return;
            }
        }
        indexes.add(fresh);
    }

    /** Remove an index (unknown index = no-op). */
    public void dropIndex(String... fields) {
        java.util.List<String> fl = List.of(fields);
        indexes.removeIf(ix -> ix.fields.equals(fl));
    }

    /** Declared indexes, in declaration order (python {@code indexes()}). */
    public List<IndexInfo> indexes() {
        List<IndexInfo> out = new ArrayList<>(indexes.size());
        for (Index ix : indexes) out.add(new IndexInfo(ix.fields, ix.unique));
        return out;
    }

    /* unique first — a violation aborts BEFORE the doc is stored */
    private void indexesBeforeInsert(Doc doc) {
        for (Index ix : indexes) if (ix.unique) ix.add(doc);
    }

    private void indexesAfterInsert(Doc doc) {
        for (Index ix : indexes) if (!ix.unique) ix.add(doc);
    }

    private void indexesRemove(Doc doc) {
        for (Index ix : indexes) ix.remove(doc);
    }

    private void indexesClear() {
        for (Index ix : indexes) ix.clear();
    }

    private void indexesRebuild() {
        for (Index ix : indexes) ix.rebuild(docs);   /* may throw */
    }

    /** Accelerated lookup (python _find_raw): fills {@code out} and
     *  returns true when a declared index covers the condition —
     *  the caller must re-filter with {@code matches()}. Returns
     *  false when the caller should scan. */
    private boolean indexLookup(Doc cond, List<Doc> out) {
        if (indexes.isEmpty() || cond.fieldCount() == 0) return false;

        /* 1) single-field index == the only condition key */
        if (cond.fieldCount() == 1) {
            String ck = cond.fields().keySet().iterator().next();
            for (Index ix : indexes) {
                if (ix.fields.size() != 1 || !ix.fields.get(0).equals(ck)) {
                    continue;
                }
                String key = Index.keyFrom(ix.fields, cond);
                out.clear();
                ArrayList<Doc> e = ix.find(key);
                if (e != null) out.addAll(e);
                return true;                /* caller re-filters */
            }
        }

        /* 2) composite: declared order == sorted cond keys, or the
         *    same field set in any order */
        List<String> condKeys = new ArrayList<>(cond.fields().keySet());
        List<String> sorted = new ArrayList<>(condKeys);
        Collections.sort(sorted);
        String joined = String.join(",", sorted);

        for (Index ix : indexes) {
            if (ix.fields.size() < 2) continue;
            String decl = String.join(",", ix.fields);
            boolean exact = decl.equals(joined);
            boolean sameSet = false;
            if (!exact && ix.fields.size() == condKeys.size()) {
                sameSet = true;
                for (String k : condKeys) {
                    if (!ix.fields.contains(k)) {
                        sameSet = false;
                        break;
                    }
                }
            }
            if (exact || sameSet) {
                String key = Index.keyFrom(ix.fields, cond);
                if (key.isEmpty()) return false;   /* missing cond key */
                out.clear();
                ArrayList<Doc> e = ix.find(key);
                if (e != null) out.addAll(e);
                return true;
            }
        }
        return false;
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
        List<Doc> candidates = new ArrayList<>();
        if (indexLookup(query, candidates)) {
            for (Doc d : candidates) {
                if (matches(d, query)) return d;
            }
            return null;
        }
        for (Doc d : docs) {
            if (matches(d, query)) return d;
        }
        return null;
    }

    /** All documents matching the query (fresh list of live handles). */
    public List<Doc> find(Doc query) {
        /* Query cache (python find() parity): document conditions
         * only — findAll() (null condition) is never cached */
        String ckey = Json.writeDocLine(query);
        if (db != null && db.queryCache() != null) {
            List<Doc> out = new ArrayList<>();
            if (db.queryCache().get(name, ckey, out)) return out;
        }
        List<Doc> results = new ArrayList<>();
        List<Doc> candidates = new ArrayList<>();
        if (indexLookup(query, candidates)) {
            for (Doc d : candidates) {
                if (matches(d, query)) results.add(d);
            }
        } else {
            for (Doc d : docs) {
                if (matches(d, query)) results.add(d);
            }
        }
        if (db != null && db.queryCache() != null) {
            db.queryCache().put(name, ckey, results);
        }
        return results;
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
        /* options are part of the key (python options tuple) */
        String ckey = Json.writeDocLine(query) + "\u001F"
                + opts.sortBy + "\u001F" + opts.sortDesc
                + "\u001F" + opts.limit + "\u001F" + opts.offset;
        if (db != null && db.queryCache() != null) {
            List<Doc> out = new ArrayList<>();
            if (db.queryCache().get(name, ckey, out)) return out;
        }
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
        List<Doc> finalRes = (start == 0 && end == n)
                ? results
                : new ArrayList<>(results.subList(start, end));
        if (db != null && db.queryCache() != null) {
            db.queryCache().put(name, ckey, finalRes);
        }
        return finalRes;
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
                /* python _apply_update: per-doc payload copy through
                 * before_update, merge, then after_update observes
                 * the committed doc. A throwing hook aborts; earlier
                 * docs stay committed (python exception semantics). */
                Doc payload = data;
                if (hasBefore("before_update")) {
                    payload = runBefore("before_update", data.copy());
                }
                if (hasSchema()) {
                    /* validate the candidate — no half-applied update */
                    Doc cand = d.copy();
                    merge(cand, payload);
                    validateSchema(cand, false);
                    merge(d, payload);
                } else {
                    merge(d, payload);
                }
                updated++;
                if (db != null) db.invalidateCache(name);
                runAfter("after_update", d);
            }
        }
        if (updated > 0) {
            indexesRebuild();          /* throws — docs stay committed */
            autoSave();
        }
        return updated;
    }

    /** Update one document by id. Returns {@code false} if no such id. */
    public boolean updateById(int id, Doc data) {
        Doc d = get(id);
        if (d == null) return false;
        Doc payload = data;
        if (hasBefore("before_update")) {
            payload = runBefore("before_update", data.copy());
        }
        if (hasSchema()) {
            Doc cand = d.copy();
            merge(cand, payload);
            validateSchema(cand, false);
            merge(d, payload);
        } else {
            merge(d, payload);
        }
        if (db != null) db.invalidateCache(name);
        runAfter("after_update", d);
        indexesRebuild();              /* throws — doc stays committed */
        autoSave();
        return true;
    }

    /** Delete every matching document. Returns the number deleted. */
    public int remove(Doc query) {
        int deleted = 0;
        /* forward walk: hooks fire in python's document order */
        int i = 0;
        while (i < docs.size()) {
            Doc d = docs.get(i);
            if (matches(d, query)) {
                /* before_delete: return discarded (python ignores
                 * it), in-place mutations still apply */
                runBefore("before_delete", d);
                docs.remove(i);
                indexesRemove(d);
                deleted++;
                if (db != null) db.invalidateCache(name);
                /* after_delete sees the removed-but-alive doc */
                runAfter("after_delete", d);
            } else {
                i++;
            }
        }
        if (deleted > 0) autoSave();
        return deleted;
    }

    /** Delete one document by id. Returns {@code false} if no such id. */
    public boolean removeById(int id) {
        for (int i = 0; i < docs.size(); i++) {
            Doc d = docs.get(i);
            if (d.getId() == id) {
                runBefore("before_delete", d);
                docs.remove(i);
                indexesRemove(d);
                if (db != null) db.invalidateCache(name);
                runAfter("after_delete", d);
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
        indexesClear();
        if (db != null) db.invalidateCache(name);
        autoSave();
    }

    /* ------------------------------------------------------------ */
    /* Matching / merging                                            */
    /* ------------------------------------------------------------ */

    /** Sentinel for "path not found" (an explicit null is NOT missing). */
    private static final Object MISSING = new Object();

    /* ---- validation (python Schema.validate_insert/update) ---- */

    private static ValType typeOf(Object v) {
        if (v == null) return ValType.NULL;
        if (v instanceof Boolean) return ValType.BOOL;
        if (v instanceof Long || v instanceof Integer
                || v instanceof Short || v instanceof Byte) {
            return ValType.INT;
        }
        if (v instanceof Double || v instanceof Float) return ValType.DOUBLE;
        if (v instanceof String) return ValType.STRING;
        if (v instanceof java.util.Map) return ValType.OBJECT;
        if (v instanceof java.util.List) return ValType.ARRAY;
        return ValType.NULL;
    }

    /** python _check_type: bool NOT accepted for int; int accepted
     *  for double fields. */
    private static boolean typeOk(Object v, List<ValType> types) {
        if (types.isEmpty()) return true;
        ValType t = typeOf(v);
        for (ValType x : types) {
            if (x == t) return true;
            if (x == ValType.DOUBLE && t == ValType.INT) return true;
        }
        return false;
    }

    /** python type(v).__name__ style names for error messages. */
    private static String typeName(ValType t) {
        switch (t) {
        case NULL:   return "NoneType";
        case BOOL:   return "bool";
        case INT:    return "int";
        case DOUBLE: return "float";
        case STRING: return "str";
        case OBJECT: return "dict";
        case ARRAY:  return "list";
        default:     return "?";
        }
    }

    private static String specTypeDesc(List<ValType> types) {
        if (types.isEmpty()) return "any";
        StringBuilder sb = new StringBuilder();
        for (int i = 0; i < types.size(); i++) {
            if (i > 0) sb.append('/');
            sb.append(typeName(types.get(i)));
        }
        return sb.toString();
    }

    /** python == : numbers compare across int/float, structures deep. */
    private static boolean valueEq(Object a, Object b) {
        if (a instanceof Number && b instanceof Number) {
            return ((Number) a).doubleValue()
                == ((Number) b).doubleValue();
        }
        return java.util.Objects.equals(a, b);
    }

    /**
     * Validate a document against the schema + FKs.
     * inserting=1 applies defaults (python validate_insert);
     * inserting=0 = update rules (no defaults, absent field ok).
     * Throws ConstraintException.
     */
    void validateSchema(Doc doc, boolean inserting) {
        for (FieldRule r : schemaRules) {
            FieldSpec fs = r.spec;
            boolean present = doc.has(r.field);
            Object v = present ? doc.fields().get(r.field) : null;

            if (!present || v == null) {
                if (inserting) {
                    /* python: absent OR None both get the default */
                    if (fs.hasDefault) {
                        doc.setValue(r.field, fs.defaultValue);
                        v = fs.defaultValue;
                        present = true;
                    } else if (fs.required) {
                        throw new ConstraintException(
                                "missing required field '" + r.field + "'");
                    } else {
                        continue;
                    }
                } else {
                    /* update: absent -> skip; None + !required ->
                     * skip; None + required -> error */
                    if (!present || !fs.required) continue;
                    throw new ConstraintException(
                            "field '" + r.field + "' cannot be None");
                }
            }

            if (v == null) {
                if (fs.required) {
                    throw new ConstraintException(
                            "field '" + r.field + "' cannot be None");
                }
                continue;
            }
            if (!typeOk(v, fs.types)) {
                throw new ConstraintException(
                        "field '" + r.field + "' expects "
                        + specTypeDesc(fs.types) + ", got "
                        + typeName(typeOf(v)));
            }
            if (fs.allowed != null) {
                boolean in = false;
                for (Object a : fs.allowed) {
                    if (valueEq(a, v)) { in = true; break; }
                }
                if (!in) {
                    throw new ConstraintException(
                            "field '" + r.field
                            + "' value not in allowed list");
                }
            }
            if (fs.check != null && !fs.check.test(v)) {
                throw new ConstraintException(
                        "field '" + r.field + "' failed check");
            }
        }

        /* light foreign keys: insert/update only, no cascade */
        for (FkDef fk : fks) {
            boolean present = doc.has(fk.field);
            Object v = present ? doc.fields().get(fk.field) : null;
            if (!present || v == null) continue;   /* no check */
            boolean found = false;
            Collection ref = db != null
                ? db.findCollection(fk.refCollection) : null;
            if (ref != null) {
                for (Doc rd : ref.docs) {
                    if (rd.has(fk.refField)) {
                        Object rv = rd.fields().get(fk.refField);
                        if (rv != null && valueEq(rv, v)) {
                            found = true;
                            break;
                        }
                    }
                }
            }
            if (!found) {
                throw new ConstraintException(
                        "foreign key '" + fk.field + "' -> "
                        + fk.refCollection + "." + fk.refField
                        + " does not exist");
            }
        }
    }

    /** Schema or FKs declared? (candidate validation needed) */
    private boolean hasSchema() {
        return !schemaRules.isEmpty() || !fks.isEmpty();
    }

    private static boolean matches(Doc doc, Doc query) {
        if (query.fields().isEmpty()) return true;
        for (Map.Entry<String, Object> e : query.fields().entrySet()) {
            Object actual = resolve(doc.fields(), e.getKey());
            if (actual == MISSING) return false;
            if (!Objects.equals(actual, e.getValue())) return false;
        }
        return true;
    }

    /**
     * Resolve a query key: dot paths walk into nested MAPS only
     * (python _resolve semantics — list indices are not reachable
     * from a query).
     */
    private static Object resolve(Map<String, Object> fields, String key) {
        if (!key.contains(".")) {
            return fields.getOrDefault(key, MISSING);
        }
        Object cur = fields;
        for (String part : key.split("\\.")) {
            if (cur instanceof Map<?, ?> m && m.containsKey(part)) {
                cur = m.get(part);
            } else {
                return MISSING;
            }
        }
        return cur;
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
        if (db.isAutoSave() && db.batchDepth() == 0 && !db.isReadOnly()
                && (!db.path().isEmpty() || db.hasStorage())) {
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
    /* ============================================================ */
    /* JSONL (python to_jsonl / from_jsonl / _import_rows parity)   */
    /* ============================================================ */

    /**
     * Export one JSON document per line (streaming-friendly format).
     * @return true on success, false on I/O or bad args.
     */
    public boolean toJsonl(String path) {
        if (path == null) return false;
        try (java.io.BufferedWriter w =
                     java.nio.file.Files.newBufferedWriter(
                             java.nio.file.Path.of(path),
                             java.nio.charset.StandardCharsets.UTF_8)) {
            for (Doc d : docs) {
                w.write(Json.writeDocLine(d));
                w.newLine();
            }
            return true;
        } catch (java.io.IOException | java.nio.file.InvalidPathException e) {
            return false;
        }
    }

    /**
     * Import JSONL rows. Blank lines are skipped; an invalid line
     * aborts the whole import (nothing applied).
     *
     * @param mode        merge / upsert / replace
     * @param preserveId  keep a valid positive integer {@code _id}
     *                    from the row (python default: true)
     * @return rows processed, or -1 on error (invalid mode, I/O,
     *         invalid JSON line)
     */
    public int fromJsonl(String path, ImportMode mode, boolean preserveId) {
        if (path == null || mode == null) return -1;
        String text;
        try {
            text = java.nio.file.Files.readString(
                    java.nio.file.Path.of(path));
        } catch (java.io.IOException | java.nio.file.InvalidPathException e) {
            return -1;
        }
        java.util.ArrayList<Doc> rows = new java.util.ArrayList<>();
        for (String line : text.split("\n", -1)) {
            String t = line.trim();               // python line.strip()
            if (t.isEmpty()) continue;            // blank line
            Doc doc = Json.parseDoc(t);
            if (doc == null) return -1;           // atomic: nothing applied
            rows.add(doc);
        }
        return importRows(rows, mode, preserveId);
    }

    /**
     * Shared by {@link #fromJsonl} and
     * {@link Database#importFrom} (python {@code _import_rows}).
     * Takes over {@code rows} (stored or discarded). Returns the
     * number of rows processed.
     */
    int importRows(java.util.List<Doc> rows, ImportMode mode,
                   boolean preserveId) {
        if (mode == ImportMode.REPLACE) clear();
        int processed = 0;
        for (Doc row : rows) {
            Object idv = row.fields().get("_id");
            Long given = null;
            if (idv instanceof Long) {
                long v = (Long) idv;
                if (v >= 1 && v <= Integer.MAX_VALUE) given = v;
            }
            boolean hasId = given != null;
            boolean exists = hasId && existsId(given.intValue());

            if (mode == ImportMode.UPSERT && exists) {
                updateById(given.intValue(), row);
                processed++;
                continue;
            }
            if (mode == ImportMode.MERGE && exists) {
                processed++;                      // keep existing doc
                continue;
            }

            // insert — keep a valid given _id when asked
            // (python insert(preserve_id=...)), else auto-increment
            int id;
            if (preserveId && hasId && !exists) {
                id = given.intValue();
                row.assignId(id);
                row.setValue("_id", (long) id);
                if (id >= nextId) nextId = id + 1;
            } else {
                row.removeField("_id");
                id = nextId++;
                row.assignId(id);
                row.setValue("_id", (long) id);
            }
            indexesBeforeInsert(row);  /* unique: throws BEFORE store */
            docs.add(row);
            indexesAfterInsert(row);
            processed++;
        }
        if (processed > 0 && db != null) db.invalidateCache(name);
        autoSave();
        return processed;
    }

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

    /* ------------------------------------------------------------ */
    /* CSV — RFC 4180 import/export (utdb-csv spec v1)               */
    /* ------------------------------------------------------------ */

    /** Export the collection as RFC 4180 CSV text (default options). */
    public String toCsv() {
        return toCsv(new CsvOptions());
    }

    /**
     * Export the collection as RFC 4180 CSV text: UTF-8, CRLF endings,
     * minimal quoting, columns = union of fields with {@code _id}
     * first. See {@link CsvOptions}.
     */
    public String toCsv(CsvOptions opts) {
        char d = Csv.delimiterOf(opts);
        StringBuilder out = new StringBuilder();
        if (opts.bom) out.append('\uFEFF');
        List<String> cols = Csv.columns(docs);
        if (opts.header && !cols.isEmpty()) {
            for (int i = 0; i < cols.size(); i++) {
                if (i > 0) out.append(d);
                Csv.putString(out, cols.get(i), d, false);
            }
            out.append("\r\n");
        }
        for (Doc doc : docs) {
            for (int i = 0; i < cols.size(); i++) {
                if (i > 0) out.append(d);
                Csv.putValue(out, Csv.valueOf(doc, cols.get(i)), d,
                             opts.escapeFormulas);
            }
            out.append("\r\n");
        }
        return out.toString();
    }

    /** Write the collection to a CSV file. {@code false} on I/O error. */
    public boolean exportCsv(String path) {
        return exportCsv(path, new CsvOptions());
    }

    /** Write the collection to a CSV file. {@code false} on I/O error. */
    public boolean exportCsv(String path, CsvOptions opts) {
        try {
            java.nio.file.Files.write(java.nio.file.Paths.get(path),
                    toCsv(opts).getBytes(java.nio.charset.StandardCharsets.UTF_8));
            return true;
        } catch (java.io.IOException e) {
            return false;
        }
    }

    /** Import CSV text (default options). */
    public int fromCsv(String text) {
        return fromCsv(text, new CsvOptions());
    }

    /**
     * Import CSV text. Returns the number of rows imported, or -1 on a
     * structural error — the collection is then left unchanged (the
     * whole text is parsed before anything is inserted). Valid unique
     * {@code _id} values are preserved; anything else gets the next
     * auto id.
     */
    public int fromCsv(String text, CsvOptions opts) {
        char d = Csv.delimiterOf(opts);
        List<List<Csv.Cell>> recs = Csv.parse(text, d);
        if (recs == null) return -1;             /* unterminated quote */
        if (recs.isEmpty()) return 0;            /* empty file = 0 rows */
        if (!opts.header) return -1;             /* header required     */

        /* --- header --- */
        List<String> cols = new ArrayList<>();
        for (Csv.Cell c : recs.get(0)) {
            if (c.val.isEmpty()) return -1;      /* empty column name   */
            if (cols.contains(c.val)) return -1; /* duplicate column    */
            cols.add(c.val);
        }

        /* --- build all documents (no mutation yet) --- */
        List<Doc> built = new ArrayList<>();
        List<Long> pending = new ArrayList<>();
        for (int r = 1; r < recs.size(); r++) {
            List<Csv.Cell> cells = recs.get(r);
            if (cells.size() > cols.size()) return -1;  /* too many cells */
            Doc doc = new Doc();
            for (int i = 0; i < cols.size(); i++) {
                if (i < cells.size())
                    Csv.setCell(doc, cols.get(i), cells.get(i).val,
                                cells.get(i).quoted, opts.inferTypes);
                else
                    doc.setNull(cols.get(i));    /* short row -> null    */
            }
            Long cand = null;
            Object idv = doc.fields().get("_id");
            if (idv instanceof Long) {
                long v = (Long) idv;
                if (v >= 1 && v <= Integer.MAX_VALUE) cand = v;
            }
            pending.add(cand);
            built.add(doc);
        }

        /* --- apply: ids first, insert, one autoSave --- */
        HashSet<Integer> used = new HashSet<>();
        for (int r = 0; r < built.size(); r++) {
            Doc doc = built.get(r);
            Long keep = pending.get(r);
            int id;
            if (keep != null && !used.contains(keep.intValue()) &&
                    !existsId(keep.intValue())) {
                id = keep.intValue();
                doc.assignId(id);
                doc.setValue("_id", (long) id);
                if (id >= nextId) nextId = id + 1;
            } else {
                doc.removeField("_id");          /* invalid/dup -> auto  */
                id = nextId++;
                doc.assignId(id);
                doc.setValue("_id", (long) id);
            }
            used.add(id);
            docs.add(doc);
        }
        if (!built.isEmpty() && db != null) db.invalidateCache(name);
        autoSave();
        return built.size();
    }

    /** Import a CSV file. -1 on I/O or structural error. */
    public int importCsv(String path) {
        return importCsv(path, new CsvOptions());
    }

    /** Import a CSV file. -1 on I/O or structural error. */
    public int importCsv(String path, CsvOptions opts) {
        try {
            byte[] bytes = java.nio.file.Files.readAllBytes(
                    java.nio.file.Paths.get(path));
            return fromCsv(new String(bytes,
                    java.nio.charset.StandardCharsets.UTF_8), opts);
        } catch (java.io.IOException e) {
            return -1;
        }
    }

    /* ---------------------------------------------------------- */
    /* Aggregates & convenience (feature parity)                   */
    /* ---------------------------------------------------------- */

    /** Update the first document matching query, or insert data when
     *  nothing matches ("_id" in data is never applied). */
    public Doc upsert(Doc query, Doc data) {
        Doc existing = findOne(query);
        if (existing != null) {
            int id = existing.getId();
            updateById(id, data);
            return get(id);
        }
        return insert(data);
    }

    /** Distinct values of field (first-appearance order, null/missing
     *  skipped) — python-compatible alias. */
    public List<Object> distinct(String field) {
        return distinct(field, null);
    }

    /** Same, restricted to docs matching query (null = all docs). */
    public List<Object> distinct(String field, Doc query) {
        List<Object> out = new ArrayList<>();
        for (int i = 0; i < docCount(); i++) {
            Doc doc = docAt(i);
            if (query != null && !matches(doc, query)) {
                continue;
            }
            Object v = doc.fields().get(field);
            if (v == null) {
                continue;
            }
            boolean dup = false;
            for (Object seen : out) {
                if (valEq(seen, v)) {
                    dup = true;
                    break;
                }
            }
            if (!dup) {
                out.add(v);
            }
        }
        return out;
    }

    /** Strict-ish value equality: numbers compare by value (int/float
     *  mix matches python), everything else by equals(). */
    private static boolean valEq(Object a, Object b) {
        if (a instanceof Number && b instanceof Number) {
            return ((Number) a).doubleValue() == ((Number) b).doubleValue();
        }
        return Objects.equals(a, b);
    }

    /** Options for groupBy() — numeric aggregates only; null = off. */
    public static final class GroupOpts {
        /** Add an int "count" field to every row. */
        public boolean withCount = false;
        /** Aggregate this field as "avg_<field>" (double). */
        public String avgField;
        /** Aggregate this field as "sum_<field>". */
        public String sumField;
        /** Aggregate this field as "min_<field>". */
        public String minField;
        /** Aggregate this field as "max_<field>". */
        public String maxField;
    }

    /** Group all docs by field (counts only when opts ask for them). */
    public List<Doc> groupBy(String field) {
        return groupBy(field, null, new GroupOpts());
    }

    /** Group docs matching query by field. */
    public List<Doc> groupBy(String field, Doc query) {
        return groupBy(field, query, new GroupOpts());
    }

    /** Group matching docs by field (first-appearance key order).
     *  Each row is a new document: the group key under `field` plus
     *  "count" and avg_/sum_/min_/max_<field> (numeric values only;
     *  int preserved when every value was an int; empty -> null). */
    public List<Doc> groupBy(String field, Doc query, GroupOpts opts) {
        Map<Object, List<Doc>> groups = new LinkedHashMap<>();
        for (int i = 0; i < docCount(); i++) {
            Doc doc = docAt(i);
            if (query != null && !matches(doc, query)) {
                continue;
            }
            Object key = doc.fields().get(field);
            groups.computeIfAbsent(key, k -> new ArrayList<>()).add(doc);
        }
        List<Doc> rows = new ArrayList<>();
        for (Map.Entry<Object, List<Doc>> e : groups.entrySet()) {
            Doc row = new Doc();
            Object key = e.getKey();
            if (key == null) {
                row.setNull(field);
            } else if (key instanceof String sk) {
                row.setStr(field, sk);
            } else if (key instanceof Boolean bk) {
                row.setBool(field, bk);
            } else if (key instanceof Long lk) {
                row.setInt(field, lk);
            } else if (key instanceof Double dk) {
                row.setDbl(field, dk);
            } else if (key instanceof Number nk) {
                row.setDbl(field, nk.doubleValue());
            } else {
                row.setStr(field, String.valueOf(key));
            }
            List<Doc> members = e.getValue();
            if (opts.withCount) {
                row.setInt("count", members.size());
            }
            if (opts.avgField != null) {
                setAggregate(row, "avg", opts.avgField,
                        groupStats(members, opts.avgField), 0);
            }
            if (opts.sumField != null) {
                setAggregate(row, "sum", opts.sumField,
                        groupStats(members, opts.sumField), 1);
            }
            if (opts.minField != null) {
                setAggregate(row, "min", opts.minField,
                        groupStats(members, opts.minField), 2);
            }
            if (opts.maxField != null) {
                setAggregate(row, "max", opts.maxField,
                        groupStats(members, opts.maxField), 3);
            }
            rows.add(row);
        }
        return rows;
    }

    /** Numeric stats over the group members for one aggregate field. */
    private static final class NumStats {
        int n;
        boolean allInt = true;
        double sum;
        double min;
        double max;
    }

    private static NumStats groupStats(List<Doc> members, String field) {
        NumStats st = new NumStats();
        for (Doc d : members) {
            Object v = d.fields().get(field);
            double num;
            if (v instanceof Long lv) {
                num = lv;
            } else if (v instanceof Double dv) {
                num = dv;
                st.allInt = false;
            } else if (v instanceof Integer iv) {
                num = iv;
            } else if (v instanceof Float fv) {
                num = fv;
                st.allInt = false;
            } else {
                continue;             /* bool/string/missing skipped */
            }
            if (st.n == 0) {
                st.sum = st.min = st.max = num;
            } else {
                st.sum += num;
                if (num < st.min) {
                    st.min = num;
                }
                if (num > st.max) {
                    st.max = num;
                }
            }
            st.n++;
        }
        return st;
    }

    /** kind: 0 avg (always double), 1 sum, 2 min, 3 max (int when all
     *  values were ints); empty group -> null. */
    private static void setAggregate(Doc row, String prefix, String field,
                                     NumStats st, int kind) {
        String key = prefix + "_" + field;
        if (st.n == 0) {
            row.setNull(key);
            return;
        }
        if (kind == 0) {
            row.setDbl(key, st.sum / st.n);
            return;
        }
        double v = kind == 1 ? st.sum : (kind == 2 ? st.min : st.max);
        if (st.allInt) {
            row.setInt(key, (long) v);
        } else {
            row.setDbl(key, v);
        }
    }

    /* ---- Aliases (python-compatible names) ---- */

    /** find() over all matching docs. */
    public List<Doc> search(Doc query) {
        return find(query);
    }

    /** clear() — 1 when docs were removed, 0 otherwise. */
    public int truncate() {
        boolean had = count() > 0;
        clear();
        return had ? 1 : 0;
    }

    /** Deep copies of every document. */
    public List<Doc> toList() {
        List<Doc> out = new ArrayList<>();
        for (int i = 0; i < docCount(); i++) {
            out.add(docAt(i).copy());
        }
        return out;
    }

    /** insert_many() — returns the inserted ids. */
    public List<Long> fromList(List<Doc> docs) {
        return insertMany(docs);
    }

    /* ---------------------------------------------------------- */
    /* Atomic operations (python operations.py parity)             */
    /* ---------------------------------------------------------- */

    /** Apply a list of atomic ops to every doc matching query
     *  (null/empty query = all docs). The change is built on a copy
     *  first and only then committed in place — a rejected payload
     *  never leaves a half-modified document.
     *
     *  @throws ConstraintException when any op targets "_id"
     *          (checked BEFORE anything is applied)
     */
    public int updateOps(Doc query, java.util.List<Op> ops) {
        validateOps(ops);
        int updated = 0;
        for (int i = 0; i < docCount(); i++) {
            Doc doc = docAt(i);
            if (query != null && !matches(doc, query)) {
                continue;
            }
            /* python _apply_update on the ops path: before_update
             * receives the op list, then apply, then after_update */
            runBeforeOps(ops);
            Doc cand = doc.copy();
            for (Op op : ops) {
                applyOp(cand, op);
            }
            /* validate the candidate BEFORE committing (python) */
            if (hasSchema()) {
                validateSchema(cand, false);
            }
            commitInPlace(doc, cand);
            updated++;
            if (db != null) db.invalidateCache(name);
            runAfter("after_update", doc);
        }
        if (updated > 0) {
            indexesRebuild();          /* throws — docs stay committed */
            autoSave();
        }
        return updated;
    }

    /** Same, restricted to one document by id. Returns false when the
     *  id does not exist. */
    public boolean updateByIdOps(int id, java.util.List<Op> ops) {
        validateOps(ops);
        Doc target = get(id);
        if (target == null) {
            return false;
        }
        runBeforeOps(ops);
        Doc cand = target.copy();
        for (Op op : ops) {
            applyOp(cand, op);
        }
        if (hasSchema()) {
            validateSchema(cand, false);
        }
        commitInPlace(target, cand);
        if (db != null) db.invalidateCache(name);
        runAfter("after_update", target);
        indexesRebuild();              /* throws — doc stays committed */
        autoSave();
        return true;
    }

    private static void validateOps(java.util.List<Op> ops) {
        for (Op op : ops) {
            if ("_id".equals(op.field)) {
                throw new ConstraintException(
                        "_id is immutable and cannot be updated");
            }
        }
    }

    /** Replace target's fields with cand's, keeping the same Doc
     *  object (identity preserved for future indexes). */
    private static void commitInPlace(Doc target, Doc cand) {
        for (String k : new java.util.ArrayList<>(target.fields().keySet())) {
            target.removeField(k);
        }
        for (Map.Entry<String, Object> e : cand.fields().entrySet()) {
            target.setValue(e.getKey(), e.getValue());
        }
    }

    private static void applyOp(Doc doc, Op op) {
        switch (op.type) {
            case INCREMENT -> applyNumeric(doc, op, false);
            case DECREMENT -> applyNumeric(doc, op, true);
            case SET -> doc.setValue(op.field, normalizeValue(op.value));
            case UNSET, REMOVE_FIELD -> doc.removeField(op.field);
            case PUSH -> applyPush(doc, op, false);
            case ADD_TO_SET -> applyPush(doc, op, true);
            case PULL -> applyPull(doc, op);
            case MIN -> applyMinMax(doc, op, false);
            case MAX -> applyMinMax(doc, op, true);
            case TOGGLE -> applyToggle(doc, op);
            case CURRENT_TIMESTAMP -> doc.setStr(op.field,
                    java.time.LocalDateTime.now().toString());
            case RENAME_FIELD -> {
                if (!doc.has(op.field)) {
                    break;          /* missing old name: no-op */
                }
                Object v = doc.fields().get(op.field);
                doc.removeField(op.field);
                doc.setValue(op.field2, v);   /* overwrites like python */
            }
        }
    }

    /** Doc payloads become nested Maps (the Java representation of
     *  an object); scalars/maps/lists pass through like python. */
    private static Object normalizeValue(Object v) {
        if (v instanceof Doc d) {
            java.util.Map<String, Object> out =
                    new java.util.LinkedHashMap<>();
            for (Map.Entry<String, Object> e : d.fields().entrySet()) {
                out.put(e.getKey(), normalizeValue(e.getValue()));
            }
            return out;
        }
        if (v instanceof java.util.Map<?, ?> m) {
            java.util.Map<String, Object> out =
                    new java.util.LinkedHashMap<>();
            for (Map.Entry<?, ?> e : m.entrySet()) {
                out.put(String.valueOf(e.getKey()),
                        normalizeValue(e.getValue()));
            }
            return out;
        }
        if (v instanceof java.util.List<?> l) {
            java.util.List<Object> out = new java.util.ArrayList<>();
            for (Object e : l) {
                out.add(normalizeValue(e));
            }
            return out;
        }
        return v;
    }

    private static void applyNumeric(Doc doc, Op op, boolean subtract) {
        Object cur = doc.fields().get(op.field);
        double num = 0;
        boolean isInt = true;
        long inum = 0;
        if (cur instanceof Long l) {
            inum = l;
            num = l;
        } else if (cur instanceof Integer i) {
            inum = i;
            num = i;
        } else if (cur instanceof Double d) {
            isInt = false;
            num = d;
        } else if (cur instanceof Float f) {
            isInt = false;
            num = f;
        }
        /* other types behave like 0 (python raises; we heal) */
        if (isInt && op.amount == Math.rint(op.amount)
                && !Double.isInfinite(op.amount)) {
            long delta = (long) op.amount;
            doc.setInt(op.field, inum + (subtract ? -delta : delta));
        } else {
            double amount = subtract ? -op.amount : op.amount;
            doc.setDbl(op.field, (isInt ? inum : num) + amount);
        }
    }

    private static void applyMinMax(Doc doc, Op op, boolean isMax) {
        Object val = normalizeValue(op.value);
        Object cur = doc.fields().get(op.field);
        if (cur == null) {
            doc.setValue(op.field, val);
            return;
        }
        boolean replace;
        double va = numValue(val);
        double vb = numValue(cur);
        if (isNumeric(val) && isNumeric(cur)) {
            replace = isMax ? (va > vb) : (va < vb);
        } else if (val instanceof String sa
                && cur instanceof String sb) {
            int cmp = sa.compareTo(sb);
            replace = isMax ? (cmp > 0) : (cmp < 0);
        } else {
            return;                 /* mixed types: python TypeError */
        }
        if (replace) {
            doc.setValue(op.field, val);
        }
    }

    private static boolean isNumeric(Object v) {
        return v instanceof Long || v instanceof Integer
                || v instanceof Double || v instanceof Float;
    }

    private static double numValue(Object v) {
        if (v instanceof Long l) return l;
        if (v instanceof Integer i) return i;
        if (v instanceof Double d) return d;
        if (v instanceof Float f) return f;
        return 0;
    }

    private static void applyPush(Doc doc, Op op, boolean onlyIfAbsent) {
        Object cur = doc.fields().get(op.field);
        java.util.List<Object> list;
        boolean created = false;
        if (cur instanceof java.util.List<?> l) {
            @SuppressWarnings("unchecked")
            java.util.List<Object> raw = (java.util.List<Object>) l;
            list = raw;
        } else if (cur == null) {
            list = new java.util.ArrayList<>();
            created = true;
        } else {
            return;                 /* not a list -> no-op (python) */
        }
        Object val = normalizeValue(op.value);
        if (onlyIfAbsent) {
            for (Object e : list) {
                if (valEq(e, val)) {
                    return;
                }
            }
        }
        list.add(val);
        if (created) {
            doc.setValue(op.field, list);
        }
    }

    private static void applyPull(Doc doc, Op op) {
        Object cur = doc.fields().get(op.field);
        if (!(cur instanceof java.util.List<?> l)) {
            return;
        }
        @SuppressWarnings("unchecked")
        java.util.List<Object> raw = (java.util.List<Object>) l;
        Object val = normalizeValue(op.value);
        raw.removeIf(e -> valEq(e, val));
    }

    private static void applyToggle(Doc doc, Op op) {
        Object cur = doc.fields().get(op.field);
        boolean truthy;
        if (cur == null) {
            truthy = false;         /* missing -> set true */
        } else if (cur instanceof Boolean b) {
            truthy = b;
        } else if (isNumeric(cur)) {
            truthy = numValue(cur) != 0;
        } else if (cur instanceof String s) {
            truthy = !s.isEmpty();
        } else {
            truthy = true;          /* maps / lists */
        }
        doc.setBool(op.field, !truthy);
    }
}
