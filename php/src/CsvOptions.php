<?php
declare(strict_types=1);

namespace UtinyDB;

/**
 * CSV options — RFC 4180 import/export (utdb-csv spec v1).
 *
 * Writing: UTF-8, CRLF record endings (final CRLF included), minimal
 * quoting (delimiter/quote/CR/LF only, internal quotes doubled),
 * optional header row, columns = union of fields with "_id" first.
 * Reading: CR/LF/CRLF accepted, BOM ignored, blank lines skipped, last
 * record may lack its terminator, quoted content preserved verbatim.
 *
 * inferTypes: unquoted empty → null, true/false → bool, integer
 * without leading zeros → int, number with fraction or exponent →
 * float, else string. A QUOTED field is always a string ("007", ""
 * and "30" round-trip as strings).
 *
 * escapeFormulas prefixes a single quote on strings starting with
 * = + - @ TAB CR LF (OWASP ASVS V1.2.10; numbers are never touched).
 * Import is atomic: any structural error leaves the collection
 * unchanged and returns -1, and valid unique _id values preserved.
 */
final class CsvOptions
{
    /** First byte used as field separator; empty means ','. */
    public string $delimiter = ',';
    /** Write / require a header row. */
    public bool $header = true;
    /** Infer bool/int/float types on import. */
    public bool $inferTypes = true;
    /** Prefix ' on dangerous strings at export time. */
    public bool $escapeFormulas = false;
    /** Write a UTF-8 BOM (export only). */
    public bool $bom = false;
}
