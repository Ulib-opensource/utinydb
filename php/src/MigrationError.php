<?php
declare(strict_types=1);

namespace UtinyDB;

/**
 * Thrown when a migration is refused: downwards, missing link, bad
 * step, or a callback that failed.
 *
 * <p>Python parity: UTinyDBError with the same messages.</p>
 */
class MigrationError extends \RuntimeException
{
}
