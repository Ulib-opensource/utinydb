package utinydb;

import java.util.ArrayList;
import java.util.List;
import java.util.Map;

/**
 * RFC 4180 CSV engine (utdb-csv spec v1) — parsing and cell
 * formatting shared by {@link Collection}'s CSV entry points.
 */
final class Csv {

    private Csv() {
    }

    /** One parsed cell: raw text + whether it was quoted. */
    static final class Cell {
        final String val;
        final boolean quoted;

        Cell(String val, boolean quoted) {
            this.val = val;
            this.quoted = quoted;
        }
    }

    /* ------------------------------------------------------------ */
    /* Number grammar / scalar lookalikes                            */
    /* ------------------------------------------------------------ */

    /**
     * JSON-style number scan: {@code -?(0|[1-9][0-9]*)(.\d+)?([eE][+-]?\d+)?}.
     * Returns 0 = not a number, 1 = integer, 2 = float (fraction or
     * exponent present). Leading zeros are NOT numbers.
     */
    static int scanNumber(String s) {
        int n = s.length();
        int i = 0;
        if (i < n && s.charAt(i) == '-') i++;
        if (i >= n) return 0;
        char c = s.charAt(i);
        if (c == '0') {
            i++;
            if (i < n && Character.isDigit(s.charAt(i))) return 0;
        } else if (c >= '1' && c <= '9') {
            while (i < n && Character.isDigit(s.charAt(i))) i++;
        } else {
            return 0;
        }
        boolean isFloat = false;
        if (i < n && s.charAt(i) == '.') {
            i++;
            if (i >= n || !Character.isDigit(s.charAt(i))) return 0;
            while (i < n && Character.isDigit(s.charAt(i))) i++;
            isFloat = true;
        }
        if (i < n && (s.charAt(i) == 'e' || s.charAt(i) == 'E')) {
            i++;
            if (i < n && (s.charAt(i) == '+' || s.charAt(i) == '-')) i++;
            if (i >= n || !Character.isDigit(s.charAt(i))) return 0;
            while (i < n && Character.isDigit(s.charAt(i))) i++;
            isFloat = true;
        }
        if (i != n) return 0;
        return isFloat ? 2 : 1;
    }

    /** Would an UNQUOTED cell with this text fail to stay a string? */
    static boolean looksScalar(String s) {
        if (s.isEmpty()) return true;
        if (s.equals("true") || s.equals("True") ||
            s.equals("false") || s.equals("False"))
            return true;
        if (scanNumber(s) != 0) return true;
        char c = s.charAt(0);
        return c == '{' || c == '[' || c == '\'';
    }

    /* ------------------------------------------------------------ */
    /* Cell formatting (export)                                      */
    /* ------------------------------------------------------------ */

    static char delimiterOf(CsvOptions o) {
        return (o.delimiter == null || o.delimiter.isEmpty())
                ? ',' : o.delimiter.charAt(0);
    }

    /** One string value as a (possibly quoted) CSV cell. */
    static void putString(StringBuilder out, String s, char d, boolean escape) {
        if (escape && !s.isEmpty()) {
            char c = s.charAt(0);
            if (c == '=' || c == '+' || c == '-' || c == '@' ||
                c == '\t' || c == '\r' || c == '\n')
                s = "'" + s;                    /* OWASP ASVS V1.2.10 */
        }
        boolean quote = s.indexOf(d) >= 0 || s.indexOf('"') >= 0 ||
                        s.indexOf('\n') >= 0 || s.indexOf('\r') >= 0 ||
                        looksScalar(s);
        if (!quote) {
            out.append(s);
            return;
        }
        out.append('"');
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            if (c == '"') out.append('"');
            out.append(c);
        }
        out.append('"');
    }

    /** One value as a CSV cell (null/missing → empty). */
    static void putValue(StringBuilder out, Object v, char d, boolean escape) {
        if (v == null) return;                  /* null -> empty cell */
        if (v instanceof Boolean) {
            out.append(((Boolean) v) ? "true" : "false");
        } else if (v instanceof Double) {
            double f = (Double) v;
            if (Double.isFinite(f)) out.append(Double.toString(f));
                                    /* non-finite -> empty cell */
        } else if (v instanceof Float) {
            double f = ((Float) v).doubleValue();
            if (Double.isFinite(f)) out.append(Double.toString(f));
        } else if (v instanceof Number) {
            out.append(v.toString());           /* Long / integral types */
        } else if (v instanceof String) {
            putString(out, (String) v, d, escape);
        } else if (v instanceof Map || v instanceof Iterable) {
            /* nested value: JSON cell, quoted like any string */
            StringBuilder t = new StringBuilder();
            jsonVal(t, v);
            putString(out, t.toString(), d, escape);
        } else {
            putString(out, String.valueOf(v), d, escape);
        }
    }

    /* ------------------------------------------------------------ */
    /* Parser                                                        */
    /* ------------------------------------------------------------ */

    /**
     * Parse CSV text into records of cells. Returns {@code null} on an
     * unterminated quoted field (structural error). UTF-8 BOM ignored,
     * blank lines skipped, last record may lack its terminator.
     */
    static List<List<Cell>> parse(String text, char d) {
        List<List<Cell>> out = new ArrayList<>();
        int n = text.length();
        int i = 0;
        if (n > 0 && text.charAt(0) == '\uFEFF')   /* UTF-8 BOM decoded */
            i = 1;
        while (i < n) {
            char c = text.charAt(i);
            if (c == '\r' || c == '\n') {        /* blank line: skip */
                if (c == '\r') {
                    i++;
                    if (i < n && text.charAt(i) == '\n') i++;
                } else {
                    i++;
                }
                continue;
            }
            List<Cell> rec = new ArrayList<>();
            out.add(rec);
            for (;;) {
                if (i < n && text.charAt(i) == '"') {
                    i++;
                    StringBuilder buf = new StringBuilder();
                    boolean closed = false;
                    while (i < n) {
                        char q = text.charAt(i);
                        if (q == '"') {
                            if (i + 1 < n && text.charAt(i + 1) == '"') {
                                buf.append('"');
                                i += 2;
                                continue;
                            }
                            i++;
                            closed = true;
                            break;
                        }
                        buf.append(q);
                        i++;
                    }
                    if (!closed) return null;    /* unterminated quote */
                    /* lenient: swallow stray chars after the quote */
                    while (i < n && text.charAt(i) != d &&
                           text.charAt(i) != '\r' && text.charAt(i) != '\n')
                        i++;
                    rec.add(new Cell(buf.toString(), true));
                } else {
                    int start = i;
                    while (i < n && text.charAt(i) != d &&
                           text.charAt(i) != '\r' && text.charAt(i) != '\n')
                        i++;
                    rec.add(new Cell(text.substring(start, i), false));
                }
                if (i < n && text.charAt(i) == d) {
                    i++;
                    continue;
                }
                break;
            }
            if (i < n) {
                if (text.charAt(i) == '\r') {
                    i++;
                    if (i < n && text.charAt(i) == '\n') i++;
                } else if (text.charAt(i) == '\n') {
                    i++;
                }
            }
        }
        return out;
    }

    /* ------------------------------------------------------------ */
    /* Cell -> value (inference)                                     */
    /* ------------------------------------------------------------ */

    static void setCell(Doc doc, String key, String val, boolean quoted,
                        boolean infer) {
        if (quoted) {                           /* quoted -> always string */
            doc.setStr(key, val);
            return;
        }
        if (val.isEmpty()) {                    /* unquoted empty -> null  */
            doc.setNull(key);
            return;
        }
        if (!infer) {
            doc.setStr(key, val);
            return;
        }
        if (val.equals("true") || val.equals("True")) {
            doc.setBool(key, true);
            return;
        }
        if (val.equals("false") || val.equals("False")) {
            doc.setBool(key, false);
            return;
        }
        int kind = scanNumber(val);
        if (kind == 1) {
            try {
                doc.setInt(key, Long.parseLong(val));
                return;
            } catch (NumberFormatException ignore) {
                /* out of int64 range -> fall through to string */
            }
        } else if (kind == 2) {
            try {
                double v = Double.parseDouble(val);
                if (Double.isFinite(v)) {
                    doc.setDbl(key, v);
                    return;
                }
            } catch (NumberFormatException ignore) {
                /* not parseable -> string */
            }
        }
        doc.setStr(key, val);
    }

    /* ------------------------------------------------------------ */
    /* Column order (union, _id first)                               */
    /* ------------------------------------------------------------ */

    static List<String> columns(List<Doc> docs) {
        List<String> cols = new ArrayList<>();
        if (docs.isEmpty()) return cols;
        cols.add("_id");
        for (Doc doc : docs)
            for (String k : doc.fields().keySet())
                if (!k.equals("_id") && !cols.contains(k))
                    cols.add(k);
        return cols;
    }

    /** Value of a column in a doc (null when missing). */
    static Object valueOf(Doc doc, String col) {
        if (col.equals("_id")) return (long) doc.getId();
        return doc.fields().get(col);
    }

    /** Map/List and other exotic values rendered as JSON text. */
    static String jsonish(Object v) {
        StringBuilder sb = new StringBuilder();
        jsonVal(sb, v);
        return sb.toString();
    }

    @SuppressWarnings("unchecked")
    private static void jsonVal(StringBuilder sb, Object v) {
        if (v == null) {
            sb.append("null");
        } else if (v instanceof Boolean) {
            sb.append(((Boolean) v) ? "true" : "false");
        } else if (v instanceof Number) {
            sb.append(v.toString());
        } else if (v instanceof String) {
            sb.append('"');
            String s = (String) v;
            for (int i = 0; i < s.length(); i++) {
                char c = s.charAt(i);
                if (c == '"' || c == '\\') {
                    sb.append('\\').append(c);
                } else if (c == '\n') {
                    sb.append("\\n");
                } else if (c == '\r') {
                    sb.append("\\r");
                } else if (c == '\t') {
                    sb.append("\\t");
                } else if (c < 0x20) {
                    sb.append(String.format("\\u%04x", (int) c));
                } else {
                    sb.append(c);
                }
            }
            sb.append('"');
        } else if (v instanceof Map) {
            sb.append('{');
            boolean first = true;
            for (Map.Entry<String, Object> e :
                    ((Map<String, Object>) v).entrySet()) {
                if (!first) sb.append(',');
                first = false;
                jsonVal(sb, e.getKey());
                sb.append(':');
                jsonVal(sb, e.getValue());
            }
            sb.append('}');
        } else if (v instanceof Iterable) {
            sb.append('[');
            boolean first = true;
            for (Object o : (Iterable<?>) v) {
                if (!first) sb.append(',');
                first = false;
                jsonVal(sb, o);
            }
            sb.append(']');
        } else {
            jsonVal(sb, String.valueOf(v));
        }
    }
}
