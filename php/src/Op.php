<?php
declare(strict_types=1);

namespace UtinyDB;

/**
 * Atomic update operation — python operations.py parity.
 *
 * Fields are top-level names for now (dot-path ops land with the
 * paths feature, like the C build). $value is shared by reference
 * with the operation (python does the same).
 */
final class Op
{
    public const INCREMENT = 'increment';
    public const DECREMENT = 'decrement';
    public const SET = 'set';
    public const UNSET = 'unset';
    public const PUSH = 'push';
    public const PULL = 'pull';
    public const ADD_TO_SET = 'add_to_set';
    public const MIN = 'min';
    public const MAX = 'max';
    public const TOGGLE = 'toggle';
    public const CURRENT_TIMESTAMP = 'current_timestamp';
    public const REMOVE_FIELD = 'remove_field';
    public const RENAME_FIELD = 'rename_field';

    public string $type;
    /** Target field (never "_id"). */
    public ?string $field;
    /** New name, RENAME_FIELD only. */
    public ?string $field2;
    /** Value for Set/Push/Pull/AddToSet/Min/Max. */
    public mixed $value;
    /** Amount for Increment/Decrement. */
    public float $amount;

    private function __construct(string $type, ?string $field,
                                 ?string $field2 = null,
                                 mixed $value = null,
                                 float $amount = 0.0)
    {
        $this->type = $type;
        $this->field = $field;
        $this->field2 = $field2;
        $this->value = $value;
        $this->amount = $amount;
    }

    public static function increment(string $field, float $amount): self
    {
        return new self(self::INCREMENT, $field, null, null, $amount);
    }

    public static function decrement(string $field, float $amount): self
    {
        return new self(self::DECREMENT, $field, null, null, $amount);
    }

    public static function set(string $field, mixed $value): self
    {
        return new self(self::SET, $field, null, $value);
    }

    public static function unset(string $field): self
    {
        return new self(self::UNSET, $field);
    }

    public static function push(string $field, mixed $value): self
    {
        return new self(self::PUSH, $field, null, $value);
    }

    public static function pull(string $field, mixed $value): self
    {
        return new self(self::PULL, $field, null, $value);
    }

    public static function addToSet(string $field, mixed $value): self
    {
        return new self(self::ADD_TO_SET, $field, null, $value);
    }

    public static function min(string $field, mixed $value): self
    {
        return new self(self::MIN, $field, null, $value);
    }

    public static function max(string $field, mixed $value): self
    {
        return new self(self::MAX, $field, null, $value);
    }

    public static function toggle(string $field): self
    {
        return new self(self::TOGGLE, $field);
    }

    public static function currentTimestamp(string $field): self
    {
        return new self(self::CURRENT_TIMESTAMP, $field);
    }

    public static function removeField(string $field): self
    {
        return new self(self::REMOVE_FIELD, $field);
    }

    public static function renameField(string $oldName,
                                       string $newName): self
    {
        return new self(self::RENAME_FIELD, $oldName, $newName);
    }
}
