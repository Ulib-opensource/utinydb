<?php
declare(strict_types=1);

namespace UtinyDB;

/**
 * A named collection of documents.
 *
 * Insert clones the given document and assigns it the next
 * auto-increment id. Returned Doc objects are live references into
 * the collection: mutating them directly bypasses update()
 * validation and auto-save (documented escape hatch, same policy as
 * the C++/Java builds) — prefer update() for writes. Handles are
 * invalidated by remove(), clear(), reload() and drop().
 */
final class Collection
{
    private string $name;
    private Database $db;
    /** @var list<Doc> */
    private array $docs = [];
    private int $nextId = 1;

    public function __construct(string $name, Database $db)
    {
        $this->name = $name;
        $this->db = $db;
    }

    /* ---------------------------------------------------------- */
    /* Insert                                                      */
    /* ---------------------------------------------------------- */

    /**
     * Insert a copy of $doc. Returns the stored copy (live handle).
     * A user-supplied "_id" is ignored.
     */
    public function insert(Doc $doc): Doc
    {
        $clone = $doc->copy();
        $clone->assignId($this->nextId++);
        $clone->setValue('_id', $clone->getId());
        $this->docs[] = $clone;
        $this->autoSave();
        return $clone;
    }

    /**
     * Insert many documents with ONE save at the end (not one save
     * per insert). Returns the created ids, in order.
     *
     * @param list<Doc> $batch
     * @return list<int>
     */
    public function insertMany(array $batch): array
    {
        $ids = [];
        $wrap = false;
        if ($this->db->isAutoSave() && $this->db->batchDepth() === 0 && !$this->db->isReadOnly()) {
            $this->db->beginBatch();
            $wrap = true;
        }
        foreach ($batch as $doc) {
            $ids[] = $this->insert($doc)->getId();
        }
        if ($wrap) {
            $this->db->endBatch();
        }
        return $ids;
    }

    /* ---------------------------------------------------------- */
    /* Find — live handles                                         */
    /* ---------------------------------------------------------- */

    /** Document by id, or null. */
    public function get(int $id): ?Doc
    {
        foreach ($this->docs as $d) {
            if ($d->getId() === $id) {
                return $d;
            }
        }
        return null;
    }

    /** First document matching the query (empty query matches all), or null. */
    public function findOne(Doc $query): ?Doc
    {
        foreach ($this->docs as $d) {
            if (self::matches($d, $query)) {
                return $d;
            }
        }
        return null;
    }

    /**
     * All documents matching the query (fresh list of live handles).
     * With $opts: sort / offset / limit on top of the match.
     *
     * @return list<Doc>
     */
    public function find(Doc $query, ?FindOptions $opts = null): array
    {
        $results = [];
        foreach ($this->docs as $d) {
            if (self::matches($d, $query)) {
                $results[] = $d;
            }
        }
        if ($opts === null) {
            return $results;
        }
        if ($opts->sortBy !== '' && count($results) > 1) {
            $key = $opts->sortBy;
            usort($results, static function (Doc $a, Doc $b) use ($key, $opts): int {
                $c = self::cmpTotal($a, $b, $key);
                return $opts->sortDesc ? -$c : $c;
            });
        }
        $offset = max(0, min($opts->offset, count($results)));
        $length = $opts->limit >= 0 ? $opts->limit : null;
        return array_slice($results, $offset, $length);
    }

    /** All documents (fresh list of live handles). @return list<Doc> */
    public function findAll(): array
    {
        return $this->docs;
    }

    /** Whether at least one document matches. */
    public function exists(Doc $query): bool
    {
        return $this->findOne($query) !== null;
    }

    /** Whether a document with this id exists (no get() !== null noise). */
    public function existsId(int $id): bool
    {
        return $this->get($id) !== null;
    }

    /* ---------------------------------------------------------- */
    /* Simple comparisons (never throw; wrong type = no match)     */
    /* ---------------------------------------------------------- */

    /** Int AND float fields, compared numerically, > $bound. @return list<Doc> */
    public function findGt(string $field, float $bound): array
    {
        return $this->collect(static fn (Doc $d): bool => self::numMatch($d, $field, $bound, 0));
    }

    /** >= $bound — see findGt(). @return list<Doc> */
    public function findGte(string $field, float $bound): array
    {
        return $this->collect(static fn (Doc $d): bool => self::numMatch($d, $field, $bound, 1));
    }

    /** < $bound — see findGt(). @return list<Doc> */
    public function findLt(string $field, float $bound): array
    {
        return $this->collect(static fn (Doc $d): bool => self::numMatch($d, $field, $bound, 2));
    }

    /** <= $bound — see findGt(). @return list<Doc> */
    public function findLte(string $field, float $bound): array
    {
        return $this->collect(static fn (Doc $d): bool => self::numMatch($d, $field, $bound, 3));
    }

    /** String fields containing the given substring. @return list<Doc> */
    public function findContains(string $field, string $substr): array
    {
        return $this->collect(static function (Doc $d) use ($field, $substr): bool {
            $s = $d->getStr($field);
            return $s !== null && str_contains($s, $substr);
        });
    }

    /** Documents where the field is present (any type). @return list<Doc> */
    public function findHas(string $field): array
    {
        return $this->collect(static fn (Doc $d): bool => $d->has($field));
    }

    private static function numMatch(Doc $d, string $field, float $bound, int $op): bool
    {
        $t = $d->getType($field);
        if ($t !== ValType::Int && $t !== ValType::Double) {
            return false;
        }
        $v = (float) $d->getInt($field);
        // getInt truncates floats: use the raw float for comparisons
        if ($t === ValType::Double) {
            $v = $d->getDbl($field);
        }
        return match ($op) {
            0 => $v > $bound,
            1 => $v >= $bound,
            2 => $v < $bound,
            default => $v <= $bound,
        };
    }

    /**
     * @param callable(Doc): bool $p
     * @return list<Doc>
     */
    private function collect(callable $p): array
    {
        $out = [];
        foreach ($this->docs as $d) {
            if ($p($d)) {
                $out[] = $d;
            }
        }
        return $out;
    }

    /* ---------------------------------------------------------- */
    /* Total-order sort (deterministic, _id tiebreak)              */
    /* ---------------------------------------------------------- */

    private static function rank(mixed $v): int
    {
        if ($v === null) {
            return 0;   // missing or explicit null
        }
        if (is_bool($v)) {
            return 1;
        }
        if (is_int($v) || is_float($v)) {
            return 2;
        }
        if (is_string($v)) {
            return 3;
        }
        return 0;
    }

    private static function cmpTotal(Doc $a, Doc $b, string $field): int
    {
        $va = $a->fields()[$field] ?? null;
        $vb = $b->fields()[$field] ?? null;
        // note: a present null must rank 0 like a missing field
        $ra = array_key_exists($field, $a->fields()) ? self::rank($va) : 0;
        $rb = array_key_exists($field, $b->fields()) ? self::rank($vb) : 0;
        if ($ra !== $rb) {
            return $ra <=> $rb;
        }
        $c = 0;
        if ($ra === 1) {
            $c = ((int) $va) <=> ((int) $vb);
        } elseif ($ra === 2) {
            $c = ((float) $va) <=> ((float) $vb);
        } elseif ($ra === 3) {
            $c = $va <=> $vb;
        }
        if ($c === 0) {
            $c = $a->getId() <=> $b->getId();
        }
        return $c;
    }

    /* ---------------------------------------------------------- */
    /* Count / update / delete                                     */
    /* ---------------------------------------------------------- */

    public function count(): int
    {
        return count($this->docs);
    }

    /**
     * Merge $data into every matching document. Returns the number of
     * updated documents. An "_id" field in $data is never applied.
     */
    public function update(Doc $query, Doc $data): int
    {
        $updated = 0;
        foreach ($this->docs as $d) {
            if (self::matches($d, $query)) {
                self::merge($d, $data);
                $updated++;
            }
        }
        if ($updated > 0) {
            $this->autoSave();
        }
        return $updated;
    }

    /** Update one document by id. Returns false if no such id. */
    public function updateById(int $id, Doc $data): bool
    {
        $d = $this->get($id);
        if ($d === null) {
            return false;
        }
        self::merge($d, $data);
        $this->autoSave();
        return true;
    }

    /** Delete every matching document. Returns the number deleted. */
    public function remove(Doc $query): int
    {
        $deleted = 0;
        $kept = [];
        foreach ($this->docs as $d) {
            if (self::matches($d, $query)) {
                $deleted++;
            } else {
                $kept[] = $d;
            }
        }
        if ($deleted > 0) {
            $this->docs = $kept;
            $this->autoSave();
        }
        return $deleted;
    }

    /** Delete one document by id. Returns false if no such id. */
    public function removeById(int $id): bool
    {
        foreach ($this->docs as $i => $d) {
            if ($d->getId() === $id) {
                array_splice($this->docs, $i, 1);
                $this->autoSave();
                return true;
            }
        }
        return false;
    }

    /** Delete every document (keeps the collection). */
    public function clear(): void
    {
        if ($this->docs === []) {
            return;
        }
        $this->docs = [];
        $this->autoSave();
    }

    /* ---------------------------------------------------------- */
    /* Matching / merging                                          */
    /* ---------------------------------------------------------- */

    private static function matches(Doc $doc, Doc $query): bool
    {
        $q = $query->fields();
        if ($q === []) {
            return true;
        }
        $f = $doc->fields();
        foreach ($q as $k => $v) {
            if (!array_key_exists($k, $f)) {
                return false;
            }
            // strict: int 1 and float 1.0 are different values
            if ($f[$k] !== $v) {
                return false;
            }
        }
        return true;
    }

    private static function merge(Doc $target, Doc $data): void
    {
        foreach ($data->fields() as $k => $v) {
            if ($k === '_id') {
                continue;   // _id is immutable
            }
            $target->setValue($k, $v);
        }
    }

    private function autoSave(): void
    {
        $this->db->markDirty();
        if ($this->db->isAutoSave() && $this->db->batchDepth() === 0
                && !$this->db->isReadOnly() && $this->db->path() !== '') {
            $this->db->save();
        }
    }

    /* ---------------------------------------------------------- */
    /* Aggregations                                                */
    /* ---------------------------------------------------------- */

    /** Smallest int/float field value; 0 when none. */
    public function minInt(string $field): int
    {
        $found = false;
        $result = 0;
        foreach ($this->docs as $d) {
            $t = $d->getType($field);
            if ($t !== ValType::Int && $t !== ValType::Double) {
                continue;
            }
            $v = $d->getInt($field);
            if (!$found || $v < $result) {
                $result = $v;
                $found = true;
            }
        }
        return $result;
    }

    /** Largest int/float field value; 0 when none. */
    public function maxInt(string $field): int
    {
        $found = false;
        $result = 0;
        foreach ($this->docs as $d) {
            $t = $d->getType($field);
            if ($t !== ValType::Int && $t !== ValType::Double) {
                continue;
            }
            $v = $d->getInt($field);
            if (!$found || $v > $result) {
                $result = $v;
                $found = true;
            }
        }
        return $result;
    }

    /** Average of int/float field values; 0.0 when none. */
    public function avg(string $field): float
    {
        $sum = 0.0;
        $n = 0;
        foreach ($this->docs as $d) {
            $t = $d->getType($field);
            if ($t === ValType::Int || $t === ValType::Double) {
                $sum += $d->getDbl($field);
                $n++;
            }
        }
        return $n > 0 ? $sum / $n : 0.0;
    }

    /** Sum of int/float field values; 0 when none. */
    public function sumInt(string $field): int
    {
        $sum = 0;
        foreach ($this->docs as $d) {
            $t = $d->getType($field);
            if ($t === ValType::Int || $t === ValType::Double) {
                $sum += $d->getInt($field);
            }
        }
        return $sum;
    }

    /* ---------------------------------------------------------- */
    /* Metadata / parser hooks                                     */
    /* ---------------------------------------------------------- */

    public function name(): string
    {
        return $this->name;
    }

    /** Next auto-increment id (used by the JSON parser to repair missing _id). */
    public function peekNextId(): int
    {
        return $this->nextId;
    }

    /**
     * Add a pre-built document directly, preserving its id (used by
     * the JSON parser — not part of the public mutation API).
     */
    public function addDocRaw(Doc $doc): void
    {
        if ($doc->getId() >= $this->nextId) {
            $this->nextId = $doc->getId() + 1;
        }
        $this->docs[] = $doc;
    }

    /** Number of documents (for the JSON writer). */
    public function docCount(): int
    {
        return count($this->docs);
    }

    /** Document by position (for the JSON writer). */
    public function docAt(int $i): Doc
    {
        return $this->docs[$i];
    }

    /* ---------------------------------------------------------- */
    /* CSV — RFC 4180 import/export (utdb-csv spec v1)             */
    /* ---------------------------------------------------------- */

    /** Export the collection as RFC 4180 CSV text (default options). */
    public function toCsv(?CsvOptions $opts = null): string
    {
        $opts ??= new CsvOptions();
        $d = Csv::delimiterOf($opts);
        $out = '';
        if ($opts->bom) {
            $out .= "\xEF\xBB\xBF";
        }
        $cols = Csv::columns($this->docs);
        if ($opts->header && $cols !== []) {
            foreach ($cols as $i => $col) {
                if ($i > 0) {
                    $out .= $d;
                }
                Csv::putString($out, $col, $d, false);
            }
            $out .= "\r\n";
        }
        foreach ($this->docs as $doc) {
            foreach ($cols as $i => $col) {
                if ($i > 0) {
                    $out .= $d;
                }
                Csv::putValue(
                    $out, Csv::valueOf($doc, $col), $d,
                    $opts->escapeFormulas
                );
            }
            $out .= "\r\n";
        }
        return $out;
    }

    /**
     * Write the collection to a CSV file. Returns false on I/O error.
     */
    public function exportCsv(string $path, ?CsvOptions $opts = null): bool
    {
        return file_put_contents($path, $this->toCsv($opts)) !== false;
    }

    /** Import CSV text (default options). */
    public function fromCsv(string $text, ?CsvOptions $opts = null): int
    {
        $opts ??= new CsvOptions();
        $d = Csv::delimiterOf($opts);
        $recs = Csv::parse($text, $d);
        if ($recs === null) {
            return -1;                          /* unterminated quote */
        }
        if ($recs === []) {
            return 0;                           /* empty file = 0 rows */
        }
        if (!$opts->header) {
            return -1;                          /* header required */
        }

        /* --- header --- */
        $cols = [];
        foreach ($recs[0] as $cell) {
            if ($cell[0] === '') {
                return -1;                      /* empty column name */
            }
            if (in_array($cell[0], $cols, true)) {
                return -1;                      /* duplicate column */
            }
            $cols[] = $cell[0];
        }

        /* --- build all documents (no mutation yet) --- */
        $built = [];
        $pending = [];
        $nrows = count($recs);
        for ($r = 1; $r < $nrows; $r++) {
            $cells = $recs[$r];
            if (count($cells) > count($cols)) {
                return -1;                      /* too many cells */
            }
            $doc = new Doc();
            $ncols = count($cols);
            for ($i = 0; $i < $ncols; $i++) {
                if ($i < count($cells)) {
                    Csv::setCell(
                        $doc, $cols[$i], $cells[$i][0], $cells[$i][1],
                        $opts->inferTypes
                    );
                } else {
                    $doc->setNull($cols[$i]);   /* short row -> null */
                }
            }
            $cand = $doc->tryGetInt('_id');
            $pending[] = ($cand !== null && $cand >= 1
                    && $cand <= 2147483647) ? $cand : null;
            $built[] = $doc;
        }

        /* --- apply: ids first, insert, one autoSave --- */
        $used = [];
        foreach ($built as $r => $doc) {
            $keep = $pending[$r];
            if ($keep !== null && !in_array($keep, $used, true)
                    && !$this->existsId($keep)) {
                $id = $keep;
                $doc->assignId($id);
                $doc->setValue('_id', $id);
                if ($id >= $this->nextId) {
                    $this->nextId = $id + 1;
                }
            } else {
                $doc->removeField('_id');       /* invalid/dup -> auto */
                $id = $this->nextId++;
                $doc->assignId($id);
                $doc->setValue('_id', $id);
            }
            $used[] = $id;
            $this->docs[] = $doc;
        }
        $this->autoSave();
        return count($built);
    }

    /**
     * Import a CSV file. Returns -1 on I/O or structural error.
     */
    public function importCsv(string $path, ?CsvOptions $opts = null): int
    {
        $text = @file_get_contents($path);
        if ($text === false) {
            return -1;
        }
        return $this->fromCsv($text, $opts);
    }
}
