<?php
declare(strict_types=1);

namespace UtinyDB;

/**
 * JSON parser / writer for the UTinyDB file format.
 *
 * Format (identical across the Python, C, C++, Java and PHP builds):
 *
 * {
 *   "_meta": { "version": 1 },
 *   "users": [ {"_id": 1, "name": "Alice"}, ... ],
 *   "logs": []
 * }
 *
 * Values are scalars plus nested objects/arrays (stored as PHP
 * arrays — associative = object, list = array). Documents
 * missing an _id are repaired with the next auto-increment value;
 * duplicate or out-of-range _ids reject the file.
 *
 * @internal
 */
final class Json
{
    private function __construct()
    {
    }

    /* ============================================================ */
    /* Writer                                                        */
    /* ============================================================ */

    public static function write(Database $db, bool $pretty): string
    {
        $buf = '';

        $buf .= '{';
        $buf .= self::nl($pretty);

        // _meta — format version (always written first)
        $buf .= self::indent(1, $pretty);
        $buf .= '"_meta": {';
        $buf .= self::nl($pretty);
        $buf .= self::indent(2, $pretty);
        $buf .= '"version": ' . $db->version . ',';
        $buf .= self::nl($pretty);
        $buf .= self::indent(2, $pretty);
        $buf .= '"indexes": {';
        $buf .= self::nl($pretty);
        $first = true;
        for ($c = 0; $c < $db->collectionCount(); $c++) {
            $col = $db->collectionAt($c);
            $infos = $col->indexes();
            if ($infos === []) {
                continue;
            }
            if (!$first) {
                $buf .= ',';
            }
            $first = false;
            $buf .= self::nl($pretty);
            $buf .= self::indent(3, $pretty);
            /* C/Java shape: {"users": [{"fields": [...],
             * "unique": bool}]} — names are NOT persisted */
            $buf .= self::writeString($col->name()) . ': [';
            foreach ($infos as $i => $info) {
                if ($i > 0) {
                    $buf .= ', ';
                }
                if ($pretty) {
                    $buf .= self::nl($pretty);
                    $buf .= self::indent(4, $pretty);
                }
                $buf .= '{"fields": [';
                foreach ($info->fields as $fi => $fv) {
                    if ($fi > 0) {
                        $buf .= ', ';
                    }
                    $buf .= self::writeString($fv);
                }
                $buf .= '], "unique": ' . ($info->unique ? 'true' : 'false');
                $buf .= '}';
            }
            if ($pretty) {
                $buf .= self::nl($pretty);
                $buf .= self::indent(3, $pretty);
            }
            $buf .= ']';
        }
        $buf .= self::nl($pretty);
        $buf .= self::indent(2, $pretty);
        $buf .= '}';
        $buf .= self::nl($pretty);
        $buf .= self::indent(1, $pretty);
        $buf .= '}';

        for ($c = 0; $c < $db->collectionCount(); $c++) {
            $col = $db->collectionAt($c);
            $buf .= ',';
            $buf .= self::nl($pretty);
            $buf .= self::indent(1, $pretty);
            $buf .= self::writeString($col->name());
            $buf .= $pretty ? ': [' : ':[';
            $buf .= self::nl($pretty);

            for ($d = 0; $d < $col->docCount(); $d++) {
                if ($d > 0) {
                    $buf .= ',';
                    $buf .= self::nl($pretty);
                }
                $buf .= self::indent(2, $pretty);
                $buf .= self::writeDoc($col->docAt($d), 2, $pretty);
            }

            $buf .= self::nl($pretty);
            $buf .= self::indent(1, $pretty);
            $buf .= ']';
        }

        $buf .= self::nl($pretty);
        $buf .= '}';
        $buf .= self::nl($pretty);
        return $buf;
    }

    private static function indent(int $level, bool $pretty): string
    {
        return $pretty ? str_repeat(' ', $level * 2) : '';
    }

    private static function nl(bool $pretty): string
    {
        return $pretty ? "\n" : '';
    }

    private static function writeString(string $s): string
    {
        $out = '"';
        $len = strlen($s);
        for ($i = 0; $i < $len; $i++) {
            $c = $s[$i];
            $ord = ord($c);
            $out .= match ($c) {
                '"' => '\\"',
                '\\' => '\\\\',
                "\n" => '\\n',
                "\r" => '\\r',
                "\t" => '\\t',
                "\x08" => '\\b',
                "\x0c" => '\\f',
                default => $ord < 0x20 ? sprintf('\\u%04x', $ord) : $c,
            };
        }
        return $out . '"';
    }

    private static function writeValue(mixed $v, int $level = 0,
                                       bool $pretty = false): string
    {
        if (is_array($v)) {
            if ($v === []) {
                return '[]';
            }
            $isList = \array_is_list($v);
            $buf = $isList ? '[' : '{';
            $first = true;
            foreach ($v as $k => $item) {
                if (!$first) {
                    $buf .= ',';
                }
                if ($pretty) {
                    $buf .= self::nl(true);
                    $buf .= self::indent($level + 1, true);
                }
                if (!$isList) {
                    $buf .= self::writeString((string)$k);
                    $buf .= $pretty ? ': ' : ':';
                }
                $buf .= self::writeValue($item, $level + 1, $pretty);
                $first = false;
            }
            if ($pretty) {
                $buf .= self::nl(true);
                $buf .= self::indent($level, true);
            }
            $buf .= $isList ? ']' : '}';
            return $buf;
        }
        if ($v === null) {
            return 'null';
        }
        if (is_bool($v)) {
            return $v ? 'true' : 'false';
        }
        if (is_int($v)) {
            return (string) $v;
        }
        if (is_float($v)) {
            if (!is_finite($v)) {
                return 'null';   // non-finite: not representable in JSON
            }
            // shortest round-trip representation (serialize_precision=-1)
            return json_encode($v);
        }
        if (is_string($v)) {
            return self::writeString($v);
        }
        return 'null';
    }

    private static function writeDoc(Doc $doc, int $indentLevel, bool $pretty): string
    {
        $buf = '{';
        $buf .= self::nl($pretty);

        $first = true;
        foreach ($doc->fields() as $k => $v) {
            if (!$first) {
                $buf .= ',';
                $buf .= self::nl($pretty);
            }
            $buf .= self::indent($indentLevel + 1, $pretty);
            $buf .= self::writeString($k);
            $buf .= $pretty ? ': ' : ':';
            $buf .= self::writeValue($v, $indentLevel + 1, $pretty);
            $first = false;
        }

        $buf .= self::nl($pretty);
        $buf .= self::indent($indentLevel, $pretty);
        $buf .= '}';
        return $buf;
    }

    /* ============================================================ */
    /* Parser                                                        */
    /* ============================================================ */

    public static function parse(Database $db, string $json): bool
    {
        $p = new JsonParser($json);
        /** @var list<array{string, list<string>, bool}> $indexes */
        $indexes = [];

        // empty / whitespace-only input = empty database
        $p->skipWs();
        if ($p->eof()) {
            return true;
        }

        if (!$p->expect('{')) {
            return false;
        }

        if ($p->peek() === '}') {
            $p->pos++;
            return true;
        }

        for (;;) {
            $c = $p->peek();
            if ($c === '}') {
                break;
            }
            if ($c !== '"') {
                return false;
            }
            $colName = $p->parseString();
            if ($colName === null) {
                return false;
            }
            if (!$p->expect(':')) {
                return false;
            }

            if ($colName === '_meta') {
                if (!self::parseMeta($p, $db, $indexes)) {
                    return false;
                }
            } else {
                // validate BEFORE db.collection() (which throws) so a
                // bad name fails the parse as a normal parse error
                if (!Database::validName($colName)) {
                    return false;
                }
                $col = $db->collection($colName);
                if (!self::parseArray($p, $col)) {
                    return false;
                }
            }

            if ($p->peek() === ',') {
                $p->pos++;
            } else {
                break;
            }
        }

        if (!$p->expect('}')) {
            return false;
        }
        // eager index restore: documents are all loaded — a unique
        // violation surfaces here (java restoreIndexes / C++ policy)
        try {
            self::restoreIndexes($db, $indexes);
        } catch (UniqueError $e) {
            return false;
        }
        // refuse trailing garbage
        $p->skipWs();
        return $p->eof();
    }

    /** The _meta object: validates "version" against FORMAT_VERSION. */
    private static function parseMeta(JsonParser $p, Database $db,
                                      array &$indexes): bool
    {
        if (!$p->expect('{')) {
            return false;
        }
        if ($p->peek() === '}') {
            $p->pos++;
            return true;
        }
        $version = 1;
        for (;;) {
            $key = $p->parseString();
            if ($key === null) {
                return false;
            }
            if (!$p->expect(':')) {
                return false;
            }
            if ($key === 'indexes') {
                if (!self::parseMetaIndexes($p, $indexes)) {
                    return false;
                }
            } elseif ($key === 'version') {
                $c = $p->peek();
                if ($c === '-' || ($c >= '0' && $c <= '9')) {
                    $neg = false;
                    if ($c === '-') {
                        $neg = true;
                        $p->pos++;
                    }
                    $v = 0;
                    $any = false;
                    while (!$p->eof() && $p->src[$p->pos] >= '0' && $p->src[$p->pos] <= '9') {
                        $v = $v * 10 + (ord($p->src[$p->pos]) - 48);
                        $p->pos++;
                        $any = true;
                    }
                    if (!$any) {
                        return false;
                    }
                    $version = $neg ? -$v : $v;
                } else {
                    return false;
                }
            } else {
                self::skipValue($p);
            }
            if ($p->peek() === ',') {
                $p->pos++;
            } else {
                break;
            }
        }
        if (!$p->expect('}')) {
            return false;
        }
        if ($version < 1 || $version > Database::maxSupportedVersion()) {
            return false;
        }
        $db->version = $version;          // live version (python version)
        return true;
    }

    /**
     * _meta.indexes = {"users": [{"fields": [...], "unique": bool}]}
     * (C/Java file shape — index NAMES are not persisted). The
     * specs are collected here and applied by restoreIndexes() once
     * EVERY document of the file is loaded, so a unique violation
     * fails the whole parse (java/C++ policy).
     *
     * @param list<array{string, list<string>, bool}> $indexes
     */
    private static function parseMetaIndexes(JsonParser $p,
                                             array &$indexes): bool
    {
        if (!$p->expect('{')) {
            return false;
        }
        if ($p->peek() === '}') {
            $p->pos++;
            return true;
        }
        for (;;) {
            $colName = $p->parseString();
            if ($colName === null || !$p->expect(':') || !$p->expect('[')) {
                return false;
            }
            if ($p->peek() !== ']') {
                for (;;) {
                    if (!$p->expect('{')) {
                        return false;
                    }
                    $fields = [];
                    $unique = false;
                    if ($p->peek() !== '}') {
                        for (;;) {
                            $k = $p->parseString();
                            if ($k === null || !$p->expect(':')) {
                                return false;
                            }
                            if ($k === 'unique') {
                                $c = $p->peek();
                                if ($c === 't'
                                        && substr($p->src, $p->pos, 4) === 'true') {
                                    $p->pos += 4;
                                    $unique = true;
                                } elseif ($c === 'f'
                                        && substr($p->src, $p->pos, 5) === 'false') {
                                    $p->pos += 5;
                                    $unique = false;
                                } else {
                                    return false;
                                }
                            } elseif ($k === 'fields') {
                                if (!$p->expect('[')) {
                                    return false;
                                }
                                if ($p->peek() !== ']') {
                                    for (;;) {
                                        $f = $p->parseString();
                                        if ($f === null) {
                                            return false;
                                        }
                                        $fields[] = $f;
                                        if ($p->peek() === ',') {
                                            $p->pos++;
                                        } else {
                                            break;
                                        }
                                    }
                                }
                                if (!$p->expect(']')) {
                                    return false;
                                }
                            } else {
                                self::skipValue($p);
                            }
                            if ($p->peek() === ',') {
                                $p->pos++;
                            } else {
                                break;
                            }
                        }
                    }
                    if (!$p->expect('}')) {
                        return false;
                    }
                    if ($fields !== []) {
                        $indexes[] = [$colName, $fields, $unique];
                    }
                    if ($p->peek() === ',') {
                        $p->pos++;
                    } else {
                        break;
                    }
                }
            }
            if (!$p->expect(']')) {
                return false;
            }
            if ($p->peek() === ',') {
                $p->pos++;
            } else {
                break;
            }
        }
        return $p->expect('}');
    }

    /**
     * Apply the pending _meta.indexes declarations now that every
     * document of the file has been loaded. A unique violation
     * throws UniqueError — loadFromFile() maps it to an empty
     * database (documented policy, same as C++/Java).
     */
    private static function restoreIndexes(Database $db,
                                           array $pending): void
    {
        foreach ($pending as [$colName, $fields, $unique]) {
            $col = $db->collection($colName);
            /* names are not part of the file — regenerate them
             * (C/Java: indexes are identified by their fields) */
            $name = 'idx_' . \count($col->indexes());
            if ($unique) {
                $col->createUniqueIndex($name, $fields);
            } else {
                $col->createIndex($name, $fields);
            }
        }
    }

    /**
     * Parse a JSON array of objects into a collection. Enforces the
     * _id policy: positive unique integers; documents missing an _id
     * are repaired (auto-assigned).
     */
    private static function parseArray(JsonParser $p, Collection $col): bool
    {
        if (!$p->expect('[')) {
            return false;
        }

        if ($p->peek() === ']') {
            $p->pos++;
            return true;
        }

        for (;;) {
            $doc = self::parseObject($p);
            if ($doc === null) {
                return false;
            }

            // _id policy
            if ($doc->has('_id')) {
                if ($doc->getType('_id') !== ValType::Int) {
                    return false;
                }
                $idv = $doc->getInt('_id');
                if ($idv < 1 || $idv > 2147483647) {
                    return false;
                }
                for ($i = 0; $i < $col->docCount(); $i++) {
                    if ($col->docAt($i)->getId() === $idv) {
                        return false;   // duplicate _id (file edited by hand?)
                    }
                }
                $doc->syncIdFromField();
            } else {
                // repair: missing _id gets the next auto-increment value
                $doc->setInt('_id', $col->peekNextId());
                $doc->syncIdFromField();
            }

            // add directly (not via insert, to preserve _id)
            $col->addDocRaw($doc);

            if ($p->peek() === ',') {
                $p->pos++;
            } else {
                break;
            }
        }
        return $p->expect(']');
    }

    /** Parse a JSON object into a Doc (flat scalar values only). */
    private static function parseObject(JsonParser $p): ?Doc
    {
        if (!$p->expect('{')) {
            return null;
        }
        $doc = new Doc();

        if ($p->peek() === '}') {
            $p->pos++;
            return $doc;
        }

        for (;;) {
            $key = $p->parseString();
            if ($key === null) {
                break;
            }
            if (!$p->expect(':')) {
                break;
            }

            self::parseValueInto($p, $doc, $key);

            if ($p->peek() === ',') {
                $p->pos++;
            } else {
                break;
            }
        }
        return $p->expect('}') ? $doc : null;
    }

    /** Parse a JSON value and set it on a doc. */
    private static function parseValueInto(JsonParser $p, Doc $doc, string $key): void
    {
        $c = $p->peek();

        if ($c === '"') {
            $s = $p->parseString();
            if ($s !== null) {
                $doc->setStr($key, $s);
            }
        } elseif ($c === '-' || ($c >= '0' && $c <= '9')) {
            $p->parseNumberInto($doc, $key);
        } elseif ($c === 't') {
            $p->pos += 4;   // true
            $doc->setBool($key, true);
        } elseif ($c === 'f') {
            $p->pos += 5;   // false
            $doc->setBool($key, false);
        } elseif ($c === 'n') {
            $p->pos += 4;   // null
            $doc->setNull($key);
        } elseif ($c === '{' || $c === '[') {
            // nested object/array: capture the raw slice and decode it
            $start = $p->pos;
            $depth = 0;
            while (!$p->eof()) {
                $ch = $p->src[$p->pos];
                if ($ch === '"') {
                    $p->parseString();
                    continue;
                }
                if ($ch === '{' || $ch === '[') {
                    $depth++;
                } elseif ($ch === '}' || $ch === ']') {
                    $depth--;
                    if ($depth === 0) {
                        $p->pos++;
                        break;
                    }
                }
                $p->pos++;
            }
            $raw = substr($p->src, $start, $p->pos - $start);
            $decoded = json_decode($raw, true);
            if (json_last_error() === JSON_ERROR_NONE) {
                $doc->setValue($key, $decoded);
            }
        } else {
            // unknown token: skip it
            while (!$p->eof()) {
                $ch = $p->src[$p->pos];
                if ($ch === ',' || $ch === '}' || $ch === ']') {
                    break;
                }
                $p->pos++;
            }
        }
    }

    /** Skip any JSON value (used for unknown _meta members). */
    private static function skipValue(JsonParser $p): void
    {
        $c = $p->peek();
        if ($c === '"') {
            $p->parseString();
            return;
        }
        if ($c === '{' || $c === '[') {
            $open = $c;
            $close = $c === '{' ? '}' : ']';
            $depth = 0;
            while (!$p->eof()) {
                $ch = $p->src[$p->pos];
                if ($ch === $open) {
                    $depth++;
                } elseif ($ch === $close) {
                    $depth--;
                    $p->pos++;
                    if ($depth === 0) {
                        return;
                    }
                    continue;
                }
                $p->pos++;
            }
            return;
        }
        // primitives: number / true / false / null
        while (!$p->eof()) {
            $ch = $p->src[$p->pos];
            if ($ch === ',' || $ch === '}' || $ch === ']' || $ch === ' '
                    || $ch === "\t" || $ch === "\n" || $ch === "\r") {
                break;
            }
            $p->pos++;
        }
    }

    /* ============================================================ */
    /* JSONL single-document helpers                                */
    /* ============================================================ */

    /** Compact JSON rendering of one document (a JSONL line). */
    public static function writeDocLine(Doc $doc): string
    {
        return self::writeDoc($doc, 0, false);
}

    /**
     * Parse ONE JSON object (a JSONL line). Returns null on any
     * error (invalid JSON, trailing garbage, non-object) — the
     * caller decides how to fail the whole import.
     */
    public static function parseDoc(string $s): ?Doc
    {
        $p = new JsonParser($s);
        $p->skipWs();
        if ($p->eof()) {
            return null;
        }
        $doc = self::parseObject($p);
        if ($doc === null) {
            return null;
        }
        $p->skipWs();
        if (!$p->eof()) {
            return null;                     // trailing garbage
        }
        return $doc;
    }
}

/**
 * Parser state for one JSON document (byte-string based, like the
 * C++ parser; \uXXXX escapes are decoded to UTF-8).
 *
 * @internal
 */
final class JsonParser
{
    public string $src;
    public int $pos = 0;
    public int $len;

    public function __construct(string $src)
    {
        $this->src = $src;
        $this->len = strlen($src);
    }

    public function eof(): bool
    {
        return $this->pos >= $this->len;
    }

    /** Peek the next non-whitespace char (like the C++ jp_peek). */
    public function peek(): string
    {
        $this->skipWs();
        return $this->pos < $this->len ? $this->src[$this->pos] : "\0";
    }

    public function skipWs(): void
    {
        $len = $this->len;
        $src = $this->src;
        while ($this->pos < $len) {
            $c = $src[$this->pos];
            if ($c === ' ' || $c === "\t" || $c === "\n" || $c === "\r") {
                $this->pos++;
            } else {
                break;
            }
        }
    }

    public function expect(string $c): bool
    {
        $this->skipWs();
        if ($this->pos < $this->len && $this->src[$this->pos] === $c) {
            $this->pos++;
            return true;
        }
        return false;
    }

    /** Parse a JSON string (between quotes); null on error. */
    public function parseString(): ?string
    {
        $this->skipWs();
        if ($this->pos >= $this->len || $this->src[$this->pos] !== '"') {
            return null;
        }
        $this->pos++;   // skip opening quote

        $out = '';
        $len = $this->len;
        $src = $this->src;
        while ($this->pos < $len && $src[$this->pos] !== '"') {
            $c = $src[$this->pos];
            if ($c === '\\') {
                $this->pos++;
                if ($this->pos >= $len) {
                    return null;
                }
                $e = $src[$this->pos];
                switch ($e) {
                    case '"':
                        $out .= '"';
                        break;
                    case '\\':
                        $out .= '\\';
                        break;
                    case '/':
                        $out .= '/';
                        break;
                    case 'n':
                        $out .= "\n";
                        break;
                    case 'r':
                        $out .= "\r";
                        break;
                    case 't':
                        $out .= "\t";
                        break;
                    case 'b':
                        $out .= "\x08";
                        break;
                    case 'f':
                        $out .= "\x0c";
                        break;
                    case 'u':
                        if ($this->pos + 4 >= $len) {
                            return null;
                        }
                        $hex = substr($src, $this->pos + 1, 4);
                        if (ctype_xdigit($hex) !== true) {
                            return null;
                        }
                        $cp = hexdec($hex);
                        $this->pos += 4;
                        // combine surrogate pairs into one code point
                        if ($cp >= 0xD800 && $cp <= 0xDBFF
                                && $this->pos + 6 < $len
                                && $src[$this->pos + 1] === '\\'
                                && $src[$this->pos + 2] === 'u') {
                            $hex2 = substr($src, $this->pos + 3, 4);
                            if (ctype_xdigit($hex2) === true) {
                                $lo = hexdec($hex2);
                                if ($lo >= 0xDC00 && $lo <= 0xDFFF) {
                                    $cp = 0x10000 + (($cp - 0xD800) << 10) + ($lo - 0xDC00);
                                    $this->pos += 6;
                                }
                            }
                        }
                        $out .= self::utf8($cp);
                        break;
                    default:
                        $out .= $e;   // lenient, like the C++ parser
                }
            } else {
                $out .= $c;
            }
            $this->pos++;
        }
        if ($this->pos >= $len) {
            return null;
        }
        $this->pos++;   // skip closing quote
        return $out;
    }

    /** Code point -> UTF-8 bytes. */
    private static function utf8(int $cp): string
    {
        if ($cp < 0x80) {
            return chr($cp);
        }
        if ($cp < 0x800) {
            return chr(0xC0 | ($cp >> 6)) . chr(0x80 | ($cp & 0x3F));
        }
        if ($cp < 0x10000) {
            return chr(0xE0 | ($cp >> 12))
                . chr(0x80 | (($cp >> 6) & 0x3F))
                . chr(0x80 | ($cp & 0x3F));
        }
        return chr(0xF0 | ($cp >> 18))
            . chr(0x80 | (($cp >> 12) & 0x3F))
            . chr(0x80 | (($cp >> 6) & 0x3F))
            . chr(0x80 | ($cp & 0x3F));
    }

    /** Parse a JSON number and set it on the doc (int when integral). */
    public function parseNumberInto(Doc $doc, string $key): void
    {
        $this->skipWs();
        $start = $this->pos;
        $isFloat = false;
        $len = $this->len;
        $src = $this->src;

        if ($this->pos < $len && $src[$this->pos] === '-') {
            $this->pos++;
        }
        while ($this->pos < $len && $src[$this->pos] >= '0' && $src[$this->pos] <= '9') {
            $this->pos++;
        }
        if ($this->pos < $len && $src[$this->pos] === '.') {
            $isFloat = true;
            $this->pos++;
            while ($this->pos < $len && $src[$this->pos] >= '0' && $src[$this->pos] <= '9') {
                $this->pos++;
            }
        }
        if ($this->pos < $len && ($src[$this->pos] === 'e' || $src[$this->pos] === 'E')) {
            $isFloat = true;
            $this->pos++;
            if ($this->pos < $len && ($src[$this->pos] === '+' || $src[$this->pos] === '-')) {
                $this->pos++;
            }
            while ($this->pos < $len && $src[$this->pos] >= '0' && $src[$this->pos] <= '9') {
                $this->pos++;
            }
        }

        $tmp = substr($src, $start, $this->pos - $start);
        if ($isFloat) {
            $doc->setDbl($key, (float) $tmp);
            return;
        }
        // integer: keep int when it fits (else clamp like strtoll, or fall back)
        if (preg_match('/^-?\d+$/', $tmp) === 1) {
            $int = filter_var($tmp, FILTER_VALIDATE_INT);
            if ($int !== false) {
                $doc->setInt($key, $int);
                return;
            }
            if (preg_match('/^-?0\d+$/', $tmp) === 1) {
                $doc->setInt($key, (int) $tmp);   // leading zeros (lenient)
                return;
            }
            $doc->setInt($key, str_starts_with($tmp, '-') ? PHP_INT_MIN : PHP_INT_MAX);
            return;
        }
        $doc->setDbl($key, (float) $tmp);   // malformed: best effort
    }

}
