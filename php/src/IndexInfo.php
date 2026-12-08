<?php
declare(strict_types=1);

namespace UtinyDB;

/**
 * Public descriptor of a collection index (name + fields + unique
 * flag) — what Collection::indexes() returns.
 */
final class IndexInfo
{
    /** @param list<string> $fields */
    public function __construct(
        public readonly string $name,
        public readonly array $fields,
        public readonly bool $unique,
    ) {
    }
}
