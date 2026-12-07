<?php
declare(strict_types=1);

namespace UtinyDB;

/**
 * Options for Database::open($path, $opts).
 *
 * Plain option bag: fill it, pass it, done.
 */
final class OpenOptions
{
    /** Write indented JSON (true) or compact JSON (false). */
    public bool $pretty = true;
    /** Save after every mutation when no batch is open. */
    public bool $autoSave = true;
    /** Keep <file>.bak of the previous version on each overwrite. */
    public bool $backup = false;
    /** Refuse all disk writes: save()/exportTo()/compact() return false. */
    public bool $readOnly = false;
    /** Load guard: refuse files bigger than this (bytes). */
    public int $maxFileBytes = Database::DEFAULT_MAX_FILE_BYTES;

    public function pretty(bool $v): self
    {
        $this->pretty = $v;
        return $this;
    }

    public function autoSave(bool $v): self
    {
        $this->autoSave = $v;
        return $this;
    }

    public function backup(bool $v): self
    {
        $this->backup = $v;
        return $this;
    }

    public function readOnly(bool $v): self
    {
        $this->readOnly = $v;
        return $this;
    }

    public function maxFileBytes(int $v): self
    {
        $this->maxFileBytes = $v;
        return $this;
    }
}
