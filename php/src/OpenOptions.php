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
    /** Walk the registered migration chain on open; a bad step makes
     *  the open itself fail (null — python auto_migrate=True). */
    public bool $autoMigrate = false;
    /** Exclusive non-blocking <path>.lock held until close (python
     *  file_lock=True); the second opener throws StorageError. */
    public bool $fileLock = false;

    /** Content codec for the file (python middlewares=[...]). */
    public Codec $codec = Codec::None;

    /** Encrypt codec requires a passphrase. */
    public ?string $passphrase = null;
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

    public function autoMigrate(bool $v): self
    {
        $this->autoMigrate = $v;
        return $this;
    }

    public function fileLock(bool $v): self
    {
        $this->fileLock = $v;
        return $this;
    }

    public function codec(Codec $c): self
    {
        $this->codec = $c;
        return $this;
    }

    public function passphrase(string $p): self
    {
        $this->passphrase = $p;
        return $this;
    }

    public function maxFileBytes(int $v): self
    {
        $this->maxFileBytes = $v;
        return $this;
    }
}
