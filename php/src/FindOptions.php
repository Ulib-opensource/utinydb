<?php
declare(strict_types=1);

namespace UtinyDB;

/**
 * Sort / limit / offset options for Collection::find($query, $opts).
 *
 * The sort is a total order and deterministic across runs:
 * missing/null < bool < numbers (int and float compare numerically)
 * < string, ties broken by _id.
 */
final class FindOptions
{
    /** Max rows to return; negative = unlimited. */
    public int $limit = -1;
    /** Rows to skip after matching and sorting. */
    public int $offset = 0;
    /** Field to sort on; empty = keep insertion order. */
    public string $sortBy = '';
    /** Sort direction (only used when sortBy is set). */
    public bool $sortDesc = false;

    public function limit(int $limit): self
    {
        $this->limit = $limit;
        return $this;
    }

    public function offset(int $offset): self
    {
        $this->offset = $offset;
        return $this;
    }

    public function sortBy(string $field): self
    {
        $this->sortBy = $field;
        return $this;
    }

    public function sortDesc(bool $desc): self
    {
        $this->sortDesc = $desc;
        return $this;
    }
}
