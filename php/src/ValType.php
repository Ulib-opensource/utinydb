<?php
declare(strict_types=1);

namespace UtinyDB;

/**
 * Runtime type of a document field value.
 *
 * Scalars: null, bool, int, float, string. Nested values are stored
 * as PHP arrays: an associative array is an Object, a list is an
 * Array (JSON round-trips both).
 */
enum ValType
{
    case Null;
    case Bool;
    case Int;
    case Double;
    case String;
    case Object;
    case Array;
}
