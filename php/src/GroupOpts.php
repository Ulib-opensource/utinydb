<?php
declare(strict_types=1);

namespace UtinyDB;

/**
 * Options for Collection::groupBy() — numeric aggregates only;
 * a null field = aggregate off.
 *
 * Rows hold the group key under the grouping field plus "count" and
 * avg_/sum_/min_/max_<field> (int when every value was an int,
 * null for an empty aggregate).
 */
final class GroupOpts
{
    /** Add an int "count" field to every row. */
    public bool $withCount = false;

    /** Aggregate this field as "avg_<field>" (float). */
    public ?string $avgField = null;

    /** Aggregate this field as "sum_<field>". */
    public ?string $sumField = null;

    /** Aggregate this field as "min_<field>". */
    public ?string $minField = null;

    /** Aggregate this field as "max_<field>". */
    public ?string $maxField = null;
}
