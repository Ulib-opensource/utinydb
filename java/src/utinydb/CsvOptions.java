package utinydb;

/**
 * CSV options — RFC 4180 import/export (utdb-csv spec v1).
 *
 * <p>Writing: UTF-8, CRLF record endings (final CRLF included), minimal
 * quoting (delimiter/quote/CR/LF only, internal quotes doubled),
 * optional header row, columns = union of fields with {@code _id}
 * first. Reading: CR/LF/CRLF accepted, BOM ignored, blank lines
 * skipped, last record may lack its terminator, quoted content
 * preserved verbatim.</p>
 *
 * <p>{@code inferTypes}: unquoted empty → null, {@code true}/{@code
 * false} → boolean, integer without leading zeros → long, number with
 * fraction or exponent → double, else string. A <b>quoted</b> field is
 * always a string ({@code "007"}, {@code ""} and {@code "30"}
 * round-trip as strings).</p>
 *
 * <p>{@code escapeFormulas} prefixes a single quote on strings
 * starting with {@code = + - @ TAB CR LF} (OWASP ASVS V1.2.10; numbers
 * are never touched). Import is atomic: any structural error leaves the
 * collection unchanged and returns -1, and valid unique {@code _id}
 * values are preserved.</p>
 */
public final class CsvOptions {
    /** First byte used as field separator; empty means {@code ','}. */
    public String delimiter = ",";
    /** Write / require a header row. */
    public boolean header = true;
    /** Infer bool/int/float types on import. */
    public boolean inferTypes = true;
    /** Prefix {@code '} on dangerous strings at export time. */
    public boolean escapeFormulas = false;
    /** Write a UTF-8 BOM (export only). */
    public boolean bom = false;

    public CsvOptions() {
    }
}
