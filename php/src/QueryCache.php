<?php
declare(strict_types=1);

namespace Utinydb;

/**
 * Small LRU-ish query result cache keyed by
 * (collection, condition, options) — python `QueryCache` parity.
 *
 * Enabled with `Database::enableQueryCache()`; only document
 * conditions are cached (`findAll()`/null condition mirrors
 * python's non-dict condition: never cached). Entries borrow the
 * live `Doc` handles `find()` already returns and are dropped on
 * any mutation of the affected collection — a hit is always
 * exactly what a fresh find would return.
 *
 * Python deep-copies results because python `find()` returns
 * copies; here `find()` returns live handles by contract, so
 * mutating a hit mutates the stored document (the usual
 * live-handle caveat).
 */
final class QueryCache
{
    private const SEP = "\x1F";

    /** Lookups/puts are skipped while false (python parity:
     *  entries and counters are kept). */
    public bool $enabled = true;

    private int $maxSize;
    private int $hits = 0;
    private int $misses = 0;

    /** @var list<array{key: string, refs: list<Doc>}> LRU order */
    private array $entries = [];

    /**
     * @throws \InvalidArgumentException when maxSize < 1
     *         (python ValueError)
     */
    public function __construct(int $maxSize = 128)
    {
        if ($maxSize < 1) {
            throw new \InvalidArgumentException(
                'cache_size must be >= 1');
        }
        $this->maxSize = $maxSize;
    }

    public function hits(): int
    {
        return $this->hits;
    }

    public function misses(): int
    {
        return $this->misses;
    }

    public function size(): int
    {
        return count($this->entries);
    }

    /** Drop entries for one collection; null/'' drops everything. */
    public function invalidate(?string $collection): void
    {
        if ($collection === null || $collection === '') {
            $this->entries = [];
            return;
        }
        $prefix = $collection . self::SEP;
        $this->entries = array_values(array_filter(
            $this->entries,
            static fn(array $e): bool => !str_starts_with($e['key'], $prefix)
        ));
    }

    /** Drop every entry (counters untouched). */
    public function clear(): void
    {
        $this->entries = [];
    }

    /* ---- internal (used by Collection::find) ---- */

    public function get(string $coll, string $key, array &$out): bool
    {
        if (!$this->enabled) {
            return false;
        }
        $full = $coll . self::SEP . $key;
        foreach ($this->entries as $i => $e) {
            if ($e['key'] === $full) {
                /* move to LRU end */
                $entry = $this->entries[$i];
                array_splice($this->entries, $i, 1);
                $this->entries[] = $entry;
                $this->hits++;
                foreach ($entry['refs'] as $d) {
                    $out[] = $d;
                }
                return true;
            }
        }
        $this->misses++;
        return false;
    }

    public function put(string $coll, string $key, array $refs): void
    {
        if (!$this->enabled) {
            return;
        }
        $full = $coll . self::SEP . $key;
        $this->entries = array_values(array_filter(
            $this->entries,
            static fn(array $e): bool => $e['key'] !== $full
        ));
        $this->entries[] = ['key' => $full, 'refs' => $refs];
        while (count($this->entries) > $this->maxSize) {
            array_shift($this->entries);        // oldest first
        }
    }
}
