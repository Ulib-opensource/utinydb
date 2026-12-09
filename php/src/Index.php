<?php
declare(strict_types=1);

namespace UtinyDB;

/**
 * Hash index over one or several fields of a collection.
 *
 * <p>Keys are canonical strings built by keyOf()/keyFrom() from the
 * declared fields, in declaration order. The key of a document with
 * a missing field is null and the document is not indexed.</p>
 *
 * <p>Non-unique indexes map a key to a list of documents (insertion
 * order). A unique index maps it to at most one; add() throws
 * {@see UniqueError} on a duplicate.</p>
 *
 * <p>The index does not own the documents (same policy as the query
 * cache): it holds references to live Docs; documents that leave the
 * collection must be removed via remove().</p>
 */
final class Index
{
    /** @var list<string> declared fields, in order */
    public readonly array $fields;
    public readonly bool $unique;

    /** canonical tag used in error messages */
    private string $tag;

    /** @var array<string, list<Doc>> canonical key -> documents */
    private array $entries = [];

    /** @param list<string> $fields */
    public function __construct(array $fields, bool $unique)
    {
        if ($fields === [] || \in_array('', $fields, true)) {
            throw new \InvalidArgumentException('index needs at least one field');
        }
        $this->fields = array_values($fields);
        $this->unique = $unique;
        $this->tag = $unique ? 'unique' : 'non-unique';
    }

    /* ---------------------------------------------------------- */
    /* Canonical keys                                              */
    /* ---------------------------------------------------------- */

    /** Resolve a (possibly dotted) field path. @return array{bool, mixed} */
    private static function resolve(Doc $doc, string $field): array
    {
        $fields = $doc->fields();
        if (!str_contains($field, '.')) {
            return array_key_exists($field, $fields)
                ? [true, $fields[$field]] : [false, null];
        }
        $cur = $fields;
        foreach (explode('.', $field) as $part) {
            if (is_array($cur) && !\array_is_list($cur)
                    && \array_key_exists($part, $cur)) {
                $cur = $cur[$part];
            } else {
                return [false, null];
            }
        }
        return [true, $cur];
    }

    /**
     * Canonical string of one value. Tags make type clashes explicit;
     * int/float share the D tag (5 == 5.0, python), strings carry
     * their byte length so concatenation cannot collide.
     */
    private static function canon(mixed $v): string
    {
        if ($v === null) {
            return 'N';
        }
        if (\is_bool($v)) {
            return $v ? 'T' : 'F';
        }
        if (\is_int($v) || \is_float($v)) {
            return 'D' . self::d2s((float) $v);
        }
        if (\is_string($v)) {
            return 'S' . \strlen($v) . ':' . $v;
        }
        if ($v instanceof Doc) {
            return self::canonMap($v->fields());
        }
        if (\is_array($v)) {
            return \array_is_list($v) ? self::canonList($v) : self::canonMap($v);
        }
        return 'S' . \strlen((string) $v) . ':' . (string) $v;
    }

    private static function canonList(array $a): string
    {
        $out = 'A';
        foreach ($a as $v) {
            $out .= self::canon($v);
        }
        return $out . 'a';
    }

    private static function canonMap(array $m): string
    {
        ksort($m);                       /* order-independent (python) */
        $out = 'O';
        foreach ($m as $k => $v) {
            $out .= self::canon((string) $k) . self::canon($v);
        }
        return $out . 'o';
    }

    /** Canonical decimal (double parity: 5 -> "5"). */
    private static function d2s(float $v): string
    {
        if (\is_nan($v)) {
            return 'nan';
        }
        if (\is_infinite($v)) {
            return $v > 0 ? 'inf' : '-inf';
        }
        $s = sprintf('%.17g', $v);
        $r = (float) $s;
        if ($r === $v) {
            foreach ([16, 15, 14, 13, 12, 11, 10] as $p) {
                $t = (float) sprintf('%.' . $p . 'g', $v);
                if ($t === $v) {
                    return sprintf('%.' . $p . 'g', $v);
                }
            }
        }
        return $s;
    }

    /**
     * Index key of a document: null when any declared field is
     * missing (the document is not indexed).
     */
    public function keyOf(Doc $doc): ?string
    {
        $parts = [];
        foreach ($this->fields as $f) {
            [$found, $val] = self::resolve($doc, $f);
            if (!$found) {
                return null;
            }
            $parts[] = self::canon($val);
        }
        return \implode("\x1E", $parts);
    }

    /**
     * Index key from already-resolved values (query side):
     * @param list<array{bool, mixed}> $pairs
     */
    public function keyFrom(array $pairs): ?string
    {
        $parts = [];
        foreach ($pairs as [$found, $val]) {
            if (!$found) {
                return null;
            }
            $parts[] = self::canon($val);
        }
        return \implode("\x1E", $parts);
    }

    /* ---------------------------------------------------------- */
    /* Maintenance                                                 */
    /* ---------------------------------------------------------- */

    /** Register a document; unique violation throws BEFORE storing. */
    public function add(Doc $doc): void
    {
        $key = $this->keyOf($doc);
        if ($key === null) {
            return; /* missing fields are simply not indexed */
        }
        if ($this->unique) {
            if (isset($this->entries[$key]) && $this->entries[$key] !== []) {
                throw new UniqueError(
                    'Duplicate key ' . $key . ' in ' . $this->tag
                    . ' index (' . \implode(', ', $this->fields) . ')');
            }
            $this->entries[$key] = [$doc];
            return;
        }
        $this->entries[$key][] = $doc;   /* auto-vivifies the list */
    }

    /** Drop a document (no-op when it is not in this index). */
    public function remove(Doc $doc): void
    {
        $key = $this->keyOf($doc);
        if ($key === null || !isset($this->entries[$key])) {
            return;
        }
        foreach ($this->entries[$key] as $i => $d) {
            if ($d === $doc) {
                unset($this->entries[$key][$i]);
                $this->entries[$key] = array_values($this->entries[$key]);
                if ($this->entries[$key] === []) {
                    unset($this->entries[$key]);
                }
                return;
            }
        }
    }

    /** Drop everything (collection cleared / rebuilt). */
    public function clear(): void
    {
        $this->entries = [];
    }

    /** Number of distinct keys. */
    public function count(): int
    {
        return \count($this->entries);
    }

    /**
     * Documents stored under a canonical key (null when absent) —
     * used by Collection's accelerated lookup.
     *
     * @return list<Doc>|null
     */
    public function entriesForKey(string $key): ?array
    {
        return isset($this->entries[$key]) ? $this->entries[$key] : null;
    }
}
