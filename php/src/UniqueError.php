<?php
declare(strict_types=1);

namespace UtinyDB;

/**
 * Raised when an insert or update would violate a UNIQUE index.
 *
 * <p>Extends {@see ConstraintError} so callers can catch either
 * (python parity: UniqueError &lt; ConstraintError).</p>
 */
class UniqueError extends ConstraintError
{
}
