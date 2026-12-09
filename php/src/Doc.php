<?php
declare(strict_types=1);

namespace UtinyDB;

/**
 * A document: an ordered set of flat key/value fields plus an id.
 *
 * ## _id immutability
 * Once a document carries a real id (assigned by Collection::insert()
 * or loaded from disk), writes to the "_id" field are ignored:
 * setInt('_id', ...), setStr('_id', ...) and removeField('_id') are
 * no-ops. Collection::update() never applies an "_id" field either.
 *
 * ## Values
 * PHP arrays preserve insertion order, so field order round-trips
 * through save/load. int and float are distinct types (strict
 * comparisons everywhere, like the C++ variant).
 */
final class Doc
{
    /** @var array<string, null|bool|int|float|string> */
    private array $fields = [];
    private int $id = -1;

    /* ---------------------------------------------------------- */
    /* Setters (ignored for "_id" once the doc has a real id)      */
    /* ---------------------------------------------------------- */

    public function setStr(string $key, string $val): void
    {
        if ($this->guarded($key)) {
            return;
        }
        $this->fields[$key] = $val;
    }

    public function setInt(string $key, int $val): void
    {
        if ($this->guarded($key)) {
            return;
        }
        $this->fields[$key] = $val;
    }

    public function setDbl(string $key, float $val): void
    {
        if ($this->guarded($key)) {
            return;
        }
        $this->fields[$key] = $val;
    }

    public function setBool(string $key, bool $val): void
    {
        if ($this->guarded($key)) {
            return;
        }
        $this->fields[$key] = $val;
    }

    public function setNull(string $key): void
    {
        if ($this->guarded($key)) {
            return;
        }
        $this->fields[$key] = null;
    }

    private function guarded(string $key): bool
    {
        return $key === '_id' && $this->id >= 0;
    }

    /* ---------------------------------------------------------- */
    /* Lenient getters (default when missing)                      */
    /* ---------------------------------------------------------- */

    /** Value as string, or null if missing or not a string. */
    public function getStr(string $key): ?string
    {
        $v = $this->fields[$key] ?? null;
        return is_string($v) ? $v : null;
    }

    /**
     * Value as int. Accepts int, float (truncated) and bool (1/0),
     * like the C/C++ builds. Returns 0 when missing. Use tryGetInt()
     * to distinguish "absent" from 0.
     */
    public function getInt(string $key): int
    {
        if (!array_key_exists($key, $this->fields)) {
            return 0;
        }
        $v = $this->fields[$key];
        if (is_int($v)) {
            return $v;
        }
        if (is_float($v)) {
            return (int) $v;
        }
        if (is_bool($v)) {
            return $v ? 1 : 0;
        }
        return 0;
    }

    /** Value as float. Accepts int and float fields. Returns 0.0 when missing. */
    public function getDbl(string $key): float
    {
        if (!array_key_exists($key, $this->fields)) {
            return 0.0;
        }
        $v = $this->fields[$key];
        if (is_float($v)) {
            return $v;
        }
        if (is_int($v)) {
            return (float) $v;
        }
        return 0.0;
    }

    /** Value as bool. Only a real bool field returns true. */
    public function getBool(string $key): bool
    {
        $v = $this->fields[$key] ?? null;
        return is_bool($v) ? $v : false;
    }

    public function getType(string $key): ValType
    {
        if (!array_key_exists($key, $this->fields)) {
            return ValType::Null;
        }
        return match (true) {
            is_null($this->fields[$key]) => ValType::Null,
            is_bool($this->fields[$key]) => ValType::Bool,
            is_int($this->fields[$key]) => ValType::Int,
            is_float($this->fields[$key]) => ValType::Double,
            is_string($this->fields[$key]) => ValType::String,
            is_array($this->fields[$key]) => \array_is_list($this->fields[$key])
                ? ValType::Array : ValType::Object,
            default => ValType::Null,
        };
    }

    /* ---------------------------------------------------------- */
    /* Strict getters — nullable (no silent defaults)              */
    /* ---------------------------------------------------------- */

    /** Strict string lookup: present AND exactly a string. */
    public function tryGetStr(string $key): ?string
    {
        $v = $this->fields[$key] ?? null;
        return is_string($v) ? $v : null;
    }

    /** Strict int lookup: present AND exactly an int field (no float coercion). */
    public function tryGetInt(string $key): ?int
    {
        $v = $this->fields[$key] ?? null;
        return is_int($v) ? $v : null;
    }

    /** Strict float lookup: present AND exactly a float field. */
    public function tryGetDbl(string $key): ?float
    {
        $v = $this->fields[$key] ?? null;
        return is_float($v) ? $v : null;
    }

    /** Strict bool lookup: present AND exactly a bool field. */
    public function tryGetBool(string $key): ?bool
    {
        $v = $this->fields[$key] ?? null;
        return is_bool($v) ? $v : null;
    }

    /* ---------------------------------------------------------- */
    /* Utilities                                                   */
    /* ---------------------------------------------------------- */

    /** Whether the field exists (a null value still counts). */
    public function has(string $key): bool
    {
        return array_key_exists($key, $this->fields);
    }

    /** The document id, or -1 before insertion. */
    public function getId(): int
    {
        return $this->id;
    }

    public function fieldCount(): int
    {
        return count($this->fields);
    }

    /**
     * Remove a field. Removing "_id" from a document that has a real
     * id is ignored (the id is immutable).
     */
    public function removeField(string $key): void
    {
        if ($this->guarded($key)) {
            return;
        }
        unset($this->fields[$key]);
    }

    /** Copy: same field values (PHP copies arrays), same id. */
    public function copy(): self
    {
        $out = new self();
        $out->fields = $this->fields;
        $out->id = $this->id;
        return $out;
    }

    /**
     * Fields as an array in insertion order. PHP arrays are values:
     * the returned copy is independent of this document.
     *
     * @return array<string, null|bool|int|float|string>
     */
    public function fields(): array
    {
        return $this->fields;
    }

    /* ---------------------------------------------------------- */
    /* @internal (used by Collection / Json)                       */
    /* ---------------------------------------------------------- */

    /** Re-read the "_id" field into the id slot (JSON parser). */
    public function syncIdFromField(): void
    {
        if ($this->has('_id')) {
            $this->id = (int) $this->getInt('_id');
        }
    }

    /** Bypasses the _id guard — for insert/parse repair only. */
    public function setValue(string $key, mixed $val): void
    {
        $this->fields[$key] = $val;
    }

    /** Assigns the id slot directly (no field write). */
    public function assignId(int $newId): void
    {
        $this->id = $newId;
    }
}
