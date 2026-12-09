<?php
declare(strict_types=1);
namespace UtinyDB;

/**
 * Pluggable storage backend (php analogue of python StorageBase).
 * A backend exchanges the serialized JSON *text* with the database:
 * load() returns null when there is no data yet.
 */
interface Storage
{
    /** JSON text of the stored database, or null when none exists. */
    public function load(): ?string;

    /** Persist the JSON text (true = ok). */
    public function save(string $json): bool;

    /** Opaque freshness stamp for the caching wrapper (PHP_INT_MIN = never). */
    public function stamp(): int;
}
