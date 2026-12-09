<?php
declare(strict_types=1);

namespace UtinyDB;

/**
 * Thrown when a transaction is already finished, or when a commit
 * fails and the transaction has been rolled back.
 *
 * <p>Python parity: {@see \UtinyDB\TransactionError} maps to python's
 * TransactionError.</p>
 */
class TransactionError extends \RuntimeException
{
}
