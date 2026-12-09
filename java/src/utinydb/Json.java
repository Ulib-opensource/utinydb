package utinydb;

import java.util.Map;

/**
 * JSON parser / writer for the UTinyDB file format.
 *
 * <p>Format (identical across the Python, C, C++ and Java builds):</p>
 * <pre>
 * {
 *   "_meta": { "version": 1 },
 *   "users": [ {"_id": 1, "name": "Alice"}, ... ],
 *   "logs": []
 * }
 * </pre>
 *
 * <p>Values are scalars plus nested objects/arrays (Map = object,
 * List = array). Documents missing an
 * {@code _id} are repaired with the next auto-increment value;
 * duplicate or out-of-range {@code _id}s reject the file.</p>
 */
public final class Json {
    private Json() {
    }

    /* ============================================================ */
    /* Writer                                                        */
    /* ============================================================ */

    public static String write(Database db, boolean pretty) {
        StringBuilder buf = new StringBuilder(1024);

        buf.append('{');
        nl(buf, pretty);

        // _meta — format version (always written first)
        indent(buf, 1, pretty);
        buf.append("\"_meta\": {");
        nl(buf, pretty);
        indent(buf, 2, pretty);
        buf.append("\"version\": ").append(db.version).append(',');
        nl(buf, pretty);
        indent(buf, 2, pretty);
        buf.append("\"indexes\": {");
        {
            boolean first = true;
            for (int c = 0; c < db.collectionCount(); c++) {
                Collection col = db.collectionAt(c);
                java.util.List<Collection.IndexInfo> infos = col.indexes();
                if (infos.isEmpty()) continue;
                if (!first) buf.append(',');
                first = false;
                nl(buf, pretty);
                indent(buf, 3, pretty);
                writeString(buf, col.name());
                buf.append(": [");
                for (int i = 0; i < infos.size(); i++) {
                    if (i > 0) buf.append(", ");
                    buf.append("{\"fields\": [");
                    java.util.List<String> fs = infos.get(i).fields();
                    for (int j = 0; j < fs.size(); j++) {
                        if (j > 0) buf.append(", ");
                        writeString(buf, fs.get(j));
                    }
                    buf.append("], \"unique\": ");
                    buf.append(infos.get(i).unique() ? "true" : "false");
                    buf.append('}');
                }
                buf.append(']');
            }
            if (!first) {
                nl(buf, pretty);
                indent(buf, 2, pretty);
            }
        }
        buf.append('}');
        nl(buf, pretty);
        indent(buf, 1, pretty);
        buf.append('}');

        for (int c = 0; c < db.collectionCount(); c++) {
            Collection col = db.collectionAt(c);
            buf.append(',');
            nl(buf, pretty);
            indent(buf, 1, pretty);
            writeString(buf, col.name());
            buf.append(pretty ? ": [" : ":[");
            nl(buf, pretty);

            for (int d = 0; d < col.docCount(); d++) {
                if (d > 0) {
                    buf.append(',');
                    nl(buf, pretty);
                }
                indent(buf, 2, pretty);
                writeDoc(buf, col.docAt(d), 2, pretty);
            }

            nl(buf, pretty);
            indent(buf, 1, pretty);
            buf.append(']');
        }

        nl(buf, pretty);
        buf.append('}');
        nl(buf, pretty);
        return buf.toString();
    }

    private static void indent(StringBuilder buf, int level, boolean pretty) {
        if (!pretty) return;
        for (int i = 0; i < level * 2; i++) buf.append(' ');
    }

    private static void nl(StringBuilder buf, boolean pretty) {
        if (pretty) buf.append('\n');
    }

    private static void writeString(StringBuilder buf, String s) {
        buf.append('"');
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            switch (c) {
                case '"': buf.append("\\\""); break;
                case '\\': buf.append("\\\\"); break;
                case '\n': buf.append("\\n"); break;
                case '\r': buf.append("\\r"); break;
                case '\t': buf.append("\\t"); break;
                case '\b': buf.append("\\b"); break;
                case '\f': buf.append("\\f"); break;
                default:
                    if (c < 0x20) {
                        buf.append(String.format("\\u%04x", (int) c));
                    } else {
                        buf.append(c);
                    }
            }
        }
        buf.append('"');
    }

    private static void writeValue(StringBuilder buf, Object v,
                                   int level, boolean pretty) {
        if (v instanceof java.util.Map<?, ?> map) {
            buf.append('{');
            boolean first = true;
            for (Map.Entry<?, ?> e : map.entrySet()) {
                if (!first) buf.append(',');
                if (pretty) {
                    nl(buf, true);
                    indent(buf, level + 1, true);
                }
                writeString(buf, String.valueOf(e.getKey()));
                buf.append(pretty ? ": " : ":");
                writeValue(buf, e.getValue(), level + 1, pretty);
                first = false;
            }
            if (pretty) {
                nl(buf, true);
                indent(buf, level, true);
            }
            buf.append('}');
            return;
        }
        if (v instanceof java.util.List<?> list) {
            buf.append('[');
            boolean first = true;
            for (Object o : list) {
                if (!first) buf.append(',');
                if (pretty) {
                    nl(buf, true);
                    indent(buf, level + 1, true);
                }
                writeValue(buf, o, level + 1, pretty);
                first = false;
            }
            if (pretty) {
                nl(buf, true);
                indent(buf, level, true);
            }
            buf.append(']');
            return;
        }
        if (v == null) {
            buf.append("null");
        } else if (v instanceof Boolean) {
            buf.append((Boolean) v ? "true" : "false");
        } else if (v instanceof Long) {
            buf.append(((Long) v).longValue());
        } else if (v instanceof Double) {
            double d = (Double) v;
            if (Double.isNaN(d) || Double.isInfinite(d)) {
                buf.append("null");   // non-finite: not representable in JSON
            } else {
                buf.append(Double.toString(d));
            }
        } else if (v instanceof String) {
            writeString(buf, (String) v);
        } else {
            buf.append("null");
        }
    }

    private static void writeDoc(StringBuilder buf, Doc doc, int indentLevel, boolean pretty) {
        buf.append('{');
        nl(buf, pretty);

        boolean first = true;
        for (Map.Entry<String, Object> e : doc.fields().entrySet()) {
            if (!first) {
                buf.append(',');
                nl(buf, pretty);
            }
            indent(buf, indentLevel + 1, pretty);
            writeString(buf, e.getKey());
            buf.append(pretty ? ": " : ":");
            writeValue(buf, e.getValue(), indentLevel + 1, pretty);
            first = false;
        }

        nl(buf, pretty);
        indent(buf, indentLevel, pretty);
        buf.append('}');
    }

    /* ============================================================ */
    /* Parser                                                        */
    /* ============================================================ */

    public static boolean parse(Database db, String json) {
        Jp p = new Jp(json);
        java.util.ArrayList<IdxSpec> idxSpecs = new java.util.ArrayList<>();

        // empty / whitespace-only input = empty database
        p.skipWs();
        if (p.eof()) return true;

        if (!p.expect('{')) return false;

        if (p.peek() == '}') {
            p.pos++;
            return true;
        }

        for (;;) {
            char c = p.peek();
            if (c == '}') break;
            if (c != '"') return false;
            String colName = p.parseString();
            if (colName == null) return false;
            if (!p.expect(':')) return false;

            if (colName.equals("_meta")) {
                if (!parseMeta(p, db, idxSpecs)) return false;
            } else {
                // validate BEFORE db.collection() (which throws) so a bad
                // name fails the parse as a normal parse error
                if (!Database.validName(colName)) return false;
                Collection col = db.collection(colName);
                if (!parseArray(p, col)) return false;
            }

            if (p.peek() == ',') {
                p.pos++;
            } else {
                break;
            }
        }

        if (!p.expect('}')) return false;
        // refuse trailing garbage
        p.skipWs();
        if (!p.eof()) return false;

        // eager index restore (python Collection._restore_indexes) —
        // a unique violation throws UniqueException; loadFromFile
        // maps that to an empty database (documented policy)
        for (IdxSpec s : idxSpecs) {
            Collection col = db.collection(s.col());
            if (s.unique()) {
                col.createUniqueIndex(s.fields().toArray(new String[0]));
            } else {
                col.createIndex(s.fields().toArray(new String[0]));
            }
        }
        return true;
    }

    /** One raw _meta.indexes entry, applied after the full parse. */
    private record IdxSpec(String col, java.util.List<String> fields,
                           boolean unique) {}

    /** The _meta object: validates "version" against
     *  Database.maxSupportedVersion(), stores it on {@code db} and
     *  collects _meta.indexes declarations into {@code out}. */
    private static boolean parseMeta(Jp p, Database db,
                                     java.util.List<IdxSpec> out) {
        if (!p.expect('{')) return false;
        if (p.peek() == '}') {
            p.pos++;
            return true;
        }
        long version = 1;
        for (;;) {
            String key = p.parseString();
            if (key == null) return false;
            if (!p.expect(':')) return false;
            if (key.equals("version")) {
                char c = p.peek();
                if (c == '-' || (c >= '0' && c <= '9')) {
                    boolean neg = false;
                    if (c == '-') {
                        neg = true;
                        p.pos++;
                    }
                    long v = 0;
                    boolean any = false;
                    while (!p.eof() && p.src.charAt(p.pos) >= '0' && p.src.charAt(p.pos) <= '9') {
                        v = v * 10 + (p.src.charAt(p.pos) - '0');
                        p.pos++;
                        any = true;
                    }
                    if (!any) return false;
                    version = neg ? -v : v;
                } else {
                    return false;
                }
            } else if (key.equals("indexes")) {
                if (!parseMetaIndexes(p, out)) return false;
            } else {
                skipValue(p);
            }
            if (p.peek() == ',') {
                p.pos++;
            } else {
                break;
            }
        }
        if (!p.expect('}')) return false;
        if (version < 1 || version > Database.maxSupportedVersion()) {
            return false;
        }
        db.version = (int) version;       // live version (python version)
        return true;
    }

    /** _meta.indexes: {"users": [{"fields": [...], "unique": bool}]} */
    private static boolean parseMetaIndexes(Jp p, java.util.List<IdxSpec> out) {
        if (!p.expect('{')) return false;
        if (p.peek() == '}') {
            p.pos++;
            return true;
        }
        for (;;) {
            String col = p.parseString();
            if (col == null) return false;
            if (!p.expect(':') || !p.expect('[')) return false;
            if (p.peek() != ']') {
                for (;;) {
                    if (!p.expect('{')) return false;
                    java.util.ArrayList<String> fs = new java.util.ArrayList<>();
                    boolean uniq = false;
                    if (p.peek() != '}') {
                        for (;;) {
                            String k = p.parseString();
                            if (k == null) return false;
                            if (!p.expect(':')) return false;
                            if (k.equals("fields")) {
                                if (!p.expect('[')) return false;
                                if (p.peek() != ']') {
                                    for (;;) {
                                        String f = p.parseString();
                                        if (f == null) return false;
                                        fs.add(f);
                                        if (p.peek() == ',') p.pos++;
                                        else break;
                                    }
                                }
                                if (!p.expect(']')) return false;
                            } else if (k.equals("unique")) {
                                char c = p.peek();
                                if (c == 't') {
                                    if (!p.expect('t') || !p.expect('r')
                                            || !p.expect('u') || !p.expect('e')) {
                                        return false;
                                    }
                                    uniq = true;
                                } else if (c == 'f') {
                                    if (!p.expect('f') || !p.expect('a')
                                            || !p.expect('l') || !p.expect('s')
                                            || !p.expect('e')) {
                                        return false;
                                    }
                                    uniq = false;
                                } else {
                                    return false;
                                }
                            } else {
                                skipValue(p);
                            }
                            if (p.peek() == ',') p.pos++;
                            else break;
                        }
                    }
                    if (!p.expect('}')) return false;
                    if (!fs.isEmpty()) out.add(new IdxSpec(col, fs, uniq));
                    if (p.peek() == ',') p.pos++;
                    else break;
                }
            }
            if (!p.expect(']')) return false;
            if (p.peek() == ',') p.pos++;
            else break;
        }
        return p.expect('}');
    }

    /**
     * Parse a JSON array of objects into a collection. Enforces the
     * _id policy: positive unique integers; documents missing an _id
     * are repaired (auto-assigned).
     */
    private static boolean parseArray(Jp p, Collection col) {
        if (!p.expect('[')) return false;

        if (p.peek() == ']') {
            p.pos++;
            return true;
        }

        for (;;) {
            Doc doc = parseObject(p);
            if (doc == null) return false;

            // _id policy
            if (doc.has("_id")) {
                if (doc.getType("_id") != ValType.INT) return false;
                long idv = doc.getInt("_id");
                if (idv < 1 || idv > 2147483647L) return false;
                for (int i = 0; i < col.docCount(); i++) {
                    if (col.docAt(i).getId() == (int) idv) {
                        return false;   // duplicate _id (file edited by hand?)
                    }
                }
                doc.syncIdFromField();
            } else {
                // repair: missing _id gets the next auto-increment value
                doc.setInt("_id", col.peekNextId());
                doc.syncIdFromField();
            }

            // add directly (not via insert, to preserve _id)
            col.addDocRaw(doc);

            if (p.peek() == ',') {
                p.pos++;
            } else {
                break;
            }
        }
        return p.expect(']');
    }

    /** Parse a JSON object into a Doc (flat scalar values only). */
    private static Doc parseObject(Jp p) {
        if (!p.expect('{')) return null;
        Doc doc = new Doc();

        if (p.peek() == '}') {
            p.pos++;
            return doc;
        }

        for (;;) {
            String key = p.parseString();
            if (key == null) break;
            if (!p.expect(':')) break;

            parseValueInto(p, doc, key);

            if (p.peek() == ',') {
                p.pos++;
            } else {
                break;
            }
        }
        return p.expect('}') ? doc : null;
    }

    /** Parse a JSON value and set it on a doc. */
    private static void parseValueInto(Jp p, Doc doc, String key) {
        char c = p.peek();

        if (c == '"') {
            String s = p.parseString();
            if (s != null) doc.setStr(key, s);
        } else if (c == '-' || (c >= '0' && c <= '9')) {
            p.parseNumberInto(doc, key);
        } else if (c == 't') {
            p.pos += 4;   // true
            doc.setBool(key, true);
        } else if (c == 'f') {
            p.pos += 5;   // false
            doc.setBool(key, false);
        } else if (c == 'n') {
            p.pos += 4;   // null
            doc.setNull(key);
        } else if (c == '{' || c == '[') {
            doc.setValue(key, parseAny(p));
        } else {
            // unknown token: skip to the value boundary
            while (!p.eof()) {
                char ch = p.src.charAt(p.pos);
                if (ch == ',' || ch == '}' || ch == ']') break;
                p.pos++;
            }
        }
    }

    /** Parse any JSON value (scalars, objects -> Map, arrays -> List). */
    private static Object parseAny(Jp p) {
        p.skipWs();
        char c = p.peek();
        if (c == '"') {
            return p.parseString();
        }
        if (c == '-' || (c >= '0' && c <= '9')) {
            return p.parseNumberValue();
        }
        if (c == 't') {
            p.pos += 4;
            return Boolean.TRUE;
        }
        if (c == 'f') {
            p.pos += 5;
            return Boolean.FALSE;
        }
        if (c == 'n') {
            p.pos += 4;
            return null;
        }
        if (c == '{') {
            p.pos++;
            java.util.Map<String, Object> map = new java.util.LinkedHashMap<>();
            p.skipWs();
            if (p.peek() == '}') {
                p.pos++;
                return map;
            }
            for (;;) {
                p.skipWs();
                String key = p.parseString();
                if (key == null) return map;
                p.skipWs();
                if (p.peek() == ':') p.pos++;
                Object val = parseAny(p);
                map.put(key, val);
                p.skipWs();
                if (p.peek() == ',') {
                    p.pos++;
                    continue;
                }
                if (p.peek() == '}') p.pos++;
                break;
            }
            return map;
        }
        if (c == '[') {
            p.pos++;
            java.util.List<Object> list = new java.util.ArrayList<>();
            p.skipWs();
            if (p.peek() == ']') {
                p.pos++;
                return list;
            }
            for (;;) {
                list.add(parseAny(p));
                p.skipWs();
                if (p.peek() == ',') {
                    p.pos++;
                    continue;
                }
                if (p.peek() == ']') p.pos++;
                break;
            }
            return list;
        }
        return null;
    }

    /** Skip any JSON value (used for unknown _meta members). */
    private static void skipValue(Jp p) {
        char c = p.peek();
        if (c == '"') {
            p.parseString();
            return;
        }
        if (c == '{' || c == '[') {
            char open = c;
            char close = (c == '{') ? '}' : ']';
            int depth = 0;
            while (!p.eof()) {
                char ch = p.src.charAt(p.pos);
                if (ch == open) {
                    depth++;
                } else if (ch == close) {
                    depth--;
                    p.pos++;
                    if (depth == 0) return;
                    continue;
                }
                p.pos++;
            }
            return;
        }
        // primitives: number / true / false / null
        while (!p.eof()) {
            char ch = p.src.charAt(p.pos);
            if (ch == ',' || ch == '}' || ch == ']' || ch == ' '
                    || ch == '\t' || ch == '\n' || ch == '\r') {
                break;
            }
            p.pos++;
        }
    }

    /* ============================================================ */
    /* Parser state                                                  */
    /* ============================================================ */

    private static final class Jp {
        final String src;
        int pos;
        final int len;

        Jp(String src) {
            this.src = src;
            this.len = src.length();
        }

        boolean eof() {
            return pos >= len;
        }

        char peek() {
            skipWs();   // like the C++ jp_peek: whitespace is insignificant
            return pos < len ? src.charAt(pos) : '\0';
        }

        void skipWs() {
            while (pos < len) {
                char c = src.charAt(pos);
                if (c == ' ' || c == '\t' || c == '\n' || c == '\r') pos++;
                else break;
            }
        }

        boolean expect(char c) {
            skipWs();
            if (pos < len && src.charAt(pos) == c) {
                pos++;
                return true;
            }
            return false;
        }

        /** Parse a JSON string (between quotes); null on error. */
        String parseString() {
            skipWs();
            if (pos >= len || src.charAt(pos) != '"') return null;
            pos++;   // skip opening quote

            StringBuilder out = new StringBuilder();
            while (pos < len && src.charAt(pos) != '"') {
                char c = src.charAt(pos);
                if (c == '\\') {
                    pos++;
                    if (pos >= len) return null;
                    char e = src.charAt(pos);
                    switch (e) {
                        case '"': out.append('"'); break;
                        case '\\': out.append('\\'); break;
                        case '/': out.append('/'); break;
                        case 'n': out.append('\n'); break;
                        case 'r': out.append('\r'); break;
                        case 't': out.append('\t'); break;
                        case 'b': out.append('\b'); break;
                        case 'f': out.append('\f'); break;
                        case 'u': {
                            if (pos + 4 >= len) return null;
                            String hex = src.substring(pos + 1, pos + 5);
                            try {
                                out.append((char) Integer.parseInt(hex, 16));
                            } catch (NumberFormatException nfe) {
                                return null;
                            }
                            pos += 4;
                            break;
                        }
                        default:
                            out.append(e);   // lenient, like the C++ parser
                    }
                } else {
                    out.append(c);
                }
                pos++;
            }
            if (pos >= len) return null;
            pos++;   // skip closing quote
            return out.toString();
        }

        /** Parse a JSON number and set it on the doc (int when integral). */
        void parseNumberInto(Doc doc, String key) {
            Object v = parseNumberValue();
            if (v instanceof Long l) {
                doc.setInt(key, l);
            } else {
                doc.setDbl(key, (Double) v);
            }
        }

        /** Scan a JSON number -> Long (int) or Double (float). */
        Object parseNumberValue() {
            skipWs();
            int start = pos;
            boolean isFloat = false;

            if (pos < len && src.charAt(pos) == '-') pos++;
            while (pos < len && src.charAt(pos) >= '0' && src.charAt(pos) <= '9') pos++;
            if (pos < len && src.charAt(pos) == '.') {
                isFloat = true;
                pos++;
                while (pos < len && src.charAt(pos) >= '0' && src.charAt(pos) <= '9') pos++;
            }
            if (pos < len && (src.charAt(pos) == 'e' || src.charAt(pos) == 'E')) {
                isFloat = true;
                pos++;
                if (pos < len && (src.charAt(pos) == '+' || src.charAt(pos) == '-')) pos++;
                while (pos < len && src.charAt(pos) >= '0' && src.charAt(pos) <= '9') pos++;
            }

            String tmp = src.substring(start, pos);
            if (isFloat) {
                try {
                    return Double.parseDouble(tmp);
                } catch (NumberFormatException nfe) {
                    return 0.0;
                }
            }
            try {
                return Long.parseLong(tmp);
            } catch (NumberFormatException nfe) {
                // integer overflow: clamp like strtoll() (LLONG_MAX/MIN)
                return tmp.startsWith("-") ? Long.MIN_VALUE : Long.MAX_VALUE;
            }
        }
    }

    /* ============================================================ */
    /* JSONL single-document helpers                                */
    /* ============================================================ */

    /** Compact JSON rendering of one document (a JSONL line). */
    public static String writeDocLine(Doc doc) {
        StringBuilder buf = new StringBuilder(256);
        writeDoc(buf, doc, 0, false);
        return buf.toString();
    }

    /**
     * Parse ONE JSON object (a JSONL line). Returns null on any
     * error (invalid JSON, trailing garbage, non-object) — the
     * caller decides how to fail the whole import.
     */
    public static Doc parseDoc(String s) {
        Jp p = new Jp(s);
        p.skipWs();
        if (p.eof()) return null;
        Doc doc = parseObject(p);
        if (doc == null) return null;
        p.skipWs();
        if (!p.eof()) return null;          // trailing garbage
        return doc;
    }
}
