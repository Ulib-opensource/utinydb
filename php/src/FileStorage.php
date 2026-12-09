<?php
declare(strict_types=1);
namespace UtinyDB;

/**
 * File backend with atomic writes (php analogue of python JSONStorage).
 * Codec-free: content codecs are configured through OpenOptions on the
 * plain-path open flow.
 */
class FileStorage implements Storage
{
    public function __construct(
        private string $path,
        private bool $backup = false,
    ) {
    }

    public function load(): ?string
    {
        if ($this->path === '' || !is_file($this->path)) {
            return null;
        }
        $text = @file_get_contents($this->path);
        if ($text === false || $text === '') {
            return null;
        }
        return $text;
    }

    public function save(string $json): bool
    {
        if ($this->path === '') {
            return false;
        }
        return Database::writeAtomic($this->path, $json, $this->backup);
    }

    public function stamp(): int
    {
        if ($this->path === '' || !is_file($this->path)) {
            return 0;
        }
        $st = @stat($this->path);
        if ($st === false) {
            return 0;
        }
        $mtimeNs = (int)($st['mtime'] * 1000000000);
        return $mtimeNs ^ ((int)$st['size'] << 24);
    }
}
