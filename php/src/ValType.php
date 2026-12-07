<?php
declare(strict_types=1);

namespace UtinyDB;

/**
 * Runtime type of a document field value.
 *
 * UTinyDB stores flat scalar values only (like the C / C++ / Java
 * builds): null, bool, int, float, string. Nested objects and arrays
 * are skipped by the parser.
 */
enum ValType
{
    case Null;
    case Bool;
    case Int;
    case Double;
    case String;
}
