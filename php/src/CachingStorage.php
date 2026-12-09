<?php
declare(strict_types=1);
namespace UtinyDB;

/**
 * Read cache around an inner backend (php analogue of python
 * CachingMiddleware). The wrapper does NOT own $inner. A null inner is
 * unbound — load() then reports failure (python "not bound to a storage").
 */
class CachingStorage implements Storage
{
    private ?string $cache = null;
    private bool $has = false;
    private int $cachedStamp = 0;

    public function __construct(private ?Storage $inner = null)
    {
    }

    public function load(): ?string
    {
        if ($this->inner === null) {
            return null;   /* unbound (python error) */
        }
        $st = $this->inner->stamp();
        if ($this->has && $st === $this->cachedStamp) {
            return $this->cache;
        }
        $this->cache = $this->inner->load();
        $this->has = true;
        $this->cachedStamp = $this->inner->stamp();
        return $this->cache;
    }

    public function save(string $json): bool
    {
        if ($this->inner === null) {
            return false;   /* unbound (python error) */
        }
        if (!$this->inner->save($json)) {
            return false;
        }
        $this->cache = $json;
        $this->has = true;
        $this->cachedStamp = $this->inner->stamp();
        return true;
    }

    public function stamp(): int
    {
        if ($this->inner === null) {
            return PHP_INT_MIN;   /* never fresh */
        }
        return $this->inner->stamp();
    }

    /** Drop the cached copy (python CachingMiddleware.invalidate()). */
    public function invalidate(): void
    {
        $this->cache = null;
        $this->has = false;
        $this->cachedStamp = 0;
    }
}
