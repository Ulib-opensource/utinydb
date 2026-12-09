<?php
declare(strict_types=1);

namespace UtinyDB;

/**
 * Raised when an update would modify the immutable "_id" field
 * (or violates another hard constraint).
 */
class ConstraintError extends \RuntimeException
{
}
