<?php
declare(strict_types=1);

namespace UtinyDB;

/**
 * RFC 4180 CSV engine (utdb-csv spec v1) — parsing and cell
 * formatting shared by Collection's CSV entry points.
 *
 * PHP strings are byte strings: the parser and the writer operate on
 * raw bytes, so UTF-8 content (and the UTF-8 BOM EF BB BF) passes
 * through untouched.
 */
final class Csv
{
    private function __construct()
    {
    }

    /**
     * JSON-style number scan: -?(0|[1-9][0-9]*)(.\d+)?([eE][+-]?\d+)?.
     * Returns 0 = not a number, 1 = integer, 2 = float (fraction or
     * exponent present). Leading zeros are NOT numbers.
     */
    public static function scanNumber(string $s): int
    {
        $n = strlen($s);
        $i = 0;
        if ($i < $n && $s[$i] === '-') {
            $i++;
        }
        if ($i >= $n) {
            return 0;
        }
        $c = $s[$i];
        if ($c === '0') {
            $i++;
            if ($i < $n && ctype_digit($s[$i])) {
                return 0;
            }
        } elseif ($c >= '1' && $c <= '9') {
            while ($i < $n && ctype_digit($s[$i])) {
                $i++;
            }
        } else {
            return 0;
        }
        $isFloat = false;
        if ($i < $n && $s[$i] === '.') {
            $i++;
            if ($i >= $n || !ctype_digit($s[$i])) {
                return 0;
            }
            while ($i < $n && ctype_digit($s[$i])) {
                $i++;
            }
            $isFloat = true;
        }
        if ($i < $n && ($s[$i] === 'e' || $s[$i] === 'E')) {
            $i++;
            if ($i < $n && ($s[$i] === '+' || $s[$i] === '-')) {
                $i++;
            }
            if ($i >= $n || !ctype_digit($s[$i])) {
                return 0;
            }
            while ($i < $n && ctype_digit($s[$i])) {
                $i++;
            }
            $isFloat = true;
        }
        if ($i !== $n) {
            return 0;
        }
        return $isFloat ? 2 : 1;
    }

    /** Would an UNQUOTED cell with this text fail to stay a string? */
    public static function looksScalar(string $s): bool
    {
        if ($s === '') {
            return true;
        }
        if ($s === 'true' || $s === 'True' ||
            $s === 'false' || $s === 'False') {
            return true;
        }
        if (self::scanNumber($s) !== 0) {
            return true;
        }
        return $s[0] === '{' || $s[0] === '[' || $s[0] === "'";
    }

    /** First byte of the delimiter (',' when empty). */
    public static function delimiterOf(CsvOptions $o): string
    {
        return $o->delimiter === '' ? ',' : $o->delimiter[0];
    }

    /**
     * One string value as a (possibly quoted) CSV cell.
     *
     * @param string $out accumulated cell text (by reference)
     */
    public static function putString(
        string &$out, string $s, string $d, bool $escape
    ): void {
        if ($escape && $s !== '') {
            $c = $s[0];
            if ($c === '=' || $c === '+' || $c === '-' || $c === '@' ||
                $c === "\t" || $c === "\r" || $c === "\n") {
                $s = "'" . $s;                 /* OWASP ASVS V1.2.10 */
            }
        }
        $quote = str_contains($s, $d) || str_contains($s, '"') ||
                 str_contains($s, "\n") || str_contains($s, "\r") ||
                 self::looksScalar($s);
        if (!$quote) {
            $out .= $s;
            return;
        }
        $out .= '"' . str_replace('"', '""', $s) . '"';
    }

    /**
     * One value as a CSV cell (null/missing → empty).
     *
     * @param string $out accumulated cell text (by reference)
     */
    public static function putValue(
        string &$out, mixed $v, string $d, bool $escape
    ): void {
        if ($v === null) {
            return;                             /* null -> empty cell */
        }
        if (is_bool($v)) {
            $out .= $v ? 'true' : 'false';
        } elseif (is_int($v)) {
            $out .= (string)$v;
        } elseif (is_array($v)) {
            /* nested value: JSON cell, quoted like any string */
            self::putString($out, json_encode($v) ?: '', $d, $escape);
        } elseif (is_float($v)) {
            if (is_finite($v)) {
                /* json_encode uses serialize_precision=-1: shortest
                 * round-trip form, always keeping ".0" or an exponent
                 * so the text re-parses as a float. */
                $out .= json_encode($v, JSON_PRESERVE_ZERO_FRACTION);
            }
            /* non-finite -> empty cell */
        } elseif (is_string($v)) {
            self::putString($out, $v, $d, $escape);
        } else {
            self::putString($out, json_encode($v) ?: '', $d, $escape);
        }
    }

    /**
     * Parse CSV text into records of cells.
     *
     * Returns null on an unterminated quoted field (structural error).
     * UTF-8 BOM ignored, blank lines skipped, last record may lack its
     * terminator.
     *
     * @return list<list<array{0: string, 1: bool}>>|null
     */
    public static function parse(string $text, string $d): ?array
    {
        $out = [];
        $n = strlen($text);
        $i = 0;
        if ($n >= 3 && substr($text, 0, 3) === "\xEF\xBB\xBF") {
            $i = 3;
        }
        while ($i < $n) {
            $c = $text[$i];
            if ($c === "\r" || $c === "\n") {   /* blank line: skip */
                if ($c === "\r") {
                    $i++;
                    if ($i < $n && $text[$i] === "\n") {
                        $i++;
                    }
                } else {
                    $i++;
                }
                continue;
            }
            $rec = [];
            while (true) {
                if ($i < $n && $text[$i] === '"') {
                    $i++;
                    $buf = '';
                    $closed = false;
                    while ($i < $n) {
                        $q = $text[$i];
                        if ($q === '"') {
                            if ($i + 1 < $n && $text[$i + 1] === '"') {
                                $buf .= '"';
                                $i += 2;
                                continue;
                            }
                            $i++;
                            $closed = true;
                            break;
                        }
                        $buf .= $q;
                        $i++;
                    }
                    if (!$closed) {
                        return null;            /* unterminated quote */
                    }
                    /* lenient: swallow stray chars after the quote */
                    while ($i < $n && $text[$i] !== $d &&
                           $text[$i] !== "\r" && $text[$i] !== "\n") {
                        $i++;
                    }
                    $rec[] = [$buf, true];
                } else {
                    $start = $i;
                    while ($i < $n && $text[$i] !== $d &&
                           $text[$i] !== "\r" && $text[$i] !== "\n") {
                        $i++;
                    }
                    $rec[] = [substr($text, $start, $i - $start), false];
                }
                if ($i < $n && $text[$i] === $d) {
                    $i++;
                    continue;
                }
                break;
            }
            $out[] = $rec;
            if ($i < $n) {
                if ($text[$i] === "\r") {
                    $i++;
                    if ($i < $n && $text[$i] === "\n") {
                        $i++;
                    }
                } elseif ($text[$i] === "\n") {
                    $i++;
                }
            }
        }
        return $out;
    }

    /**
     * Cell -> value (inference policy of the spec).
     */
    public static function setCell(
        Doc $doc, string $key, string $val, bool $quoted, bool $infer
    ): void {
        if ($quoted) {                          /* quoted -> always str */
            $doc->setStr($key, $val);
            return;
        }
        if ($val === '') {                      /* unquoted empty -> null */
            $doc->setNull($key);
            return;
        }
        if (!$infer) {
            $doc->setStr($key, $val);
            return;
        }
        if ($val === 'true' || $val === 'True') {
            $doc->setBool($key, true);
            return;
        }
        if ($val === 'false' || $val === 'False') {
            $doc->setBool($key, false);
            return;
        }
        $kind = self::scanNumber($val);
        if ($kind === 1) {
            $int = filter_var(
                $val, FILTER_VALIDATE_INT,
                ['options' => ['flags' => FILTER_NULL_ON_FAILURE]]
            );
            if ($int !== null && $int !== false) {
                $doc->setInt($key, $int);
                return;
            }
        } elseif ($kind === 2) {
            $f = (float)$val;
            if (is_finite($f)) {
                $doc->setDbl($key, $f);
                return;
            }
        }
        $doc->setStr($key, $val);
    }

    /**
     * Column names: union of fields in first-appearance order, "_id"
     * first when the collection is non-empty.
     *
     * @param list<Doc> $docs
     * @return list<string>
     */
    public static function columns(array $docs): array
    {
        $cols = [];
        if ($docs === []) {
            return $cols;
        }
        $cols[] = '_id';
        foreach ($docs as $doc) {
            foreach ($doc->fields() as $k => $_) {
                if ($k !== '_id' && !in_array($k, $cols, true)) {
                    $cols[] = $k;
                }
            }
        }
        return $cols;
    }

    /** Value of a column in a doc (null when missing). */
    public static function valueOf(Doc $doc, string $col): mixed
    {
        if ($col === '_id') {
            return $doc->getId();
        }
        $fields = $doc->fields();
        return $fields[$col] ?? null;
    }
}
