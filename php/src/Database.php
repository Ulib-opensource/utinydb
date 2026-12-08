<?php
declare(strict_types=1);

namespace UtinyDB;

/**
 * UTinyDB — main database (one JSON file, RAII-style via close() /
 * __destruct).
 *
 * ## Error policy — one rule per situation
 * - empty / "_meta" / invalid-charset collection name -> throws
 *   InvalidArgumentException
 * - requireCollection() on a missing name -> throws OutOfBoundsException
 * - open() returns NULL only when the PATH itself is unusable
 *   (directory, missing parent dir, unreadable, bigger than
 *   maxFileBytes)
 * - open() on invalid CONTENT (bad JSON / bad version / bad _id)
 *   loads as an EMPTY database (best-effort, documented)
 * - save() / reload() / exportTo() / compact() / endBatch() return
 *   bool and never throw (I/O error, disk full, permission denied,
 *   read-only refusal -> false)
 * - auto-save failures (incl. __destruct) are silent by design;
 *   check save() / lastSaveOk() in normal flow
 *
 * ## Concurrency
 * Single-threaded: no internal locking. Do not use one Database from
 * several threads. Multi-process access is NOT supported (last writer
 * wins); saves are atomic (tmp + fsync + rename) so a reader always
 * sees a complete old or new file, never a torn one.
 */
final class Database
{
    /** File format version written/understood by this build. */
    public const FORMAT_VERSION = 1;
    /** Default load guard: refuse files bigger than this. */
    public const DEFAULT_MAX_FILE_BYTES = 268435456;   // 256 MiB

    private const LOAD_OK = 0;
    private const LOAD_INVALID = 1;
    private const LOAD_UNUSABLE = 2;

    private string $path = '';
    /** @var list<Collection> */
    private array $collections = [];
    private ?QueryCache $queryCache = null;
    private bool $autoSave = true;
    private bool $pretty = true;
    private bool $backup = false;
    private bool $readOnly = false;
    private bool $dirty = false;
    private int $batchDepth = 0;
    private bool $lastSaveOk = true;
    private int $maxFileBytes = self::DEFAULT_MAX_FILE_BYTES;
    private bool $closed = false;

    private function __construct()
    {
    }

    /* ---------------------------------------------------------- */
    /* Factories                                                   */
    /* ---------------------------------------------------------- */

    /**
     * Open (or create) a database file. Returns null only when the
     * PATH itself is unusable; invalid content loads as an empty
     * database.
     */
    public static function open(string $path, ?OpenOptions $opts = null): ?self
    {
        $opts ??= new OpenOptions();
        $db = new self();
        $db->path = $path;
        $db->pretty = $opts->pretty;
        $db->autoSave = $opts->autoSave;
        $db->backup = $opts->backup;
        $db->readOnly = $opts->readOnly;
        $db->maxFileBytes = $opts->maxFileBytes > 0 ? $opts->maxFileBytes : self::DEFAULT_MAX_FILE_BYTES;
        $r = $db->loadFromFile();
        if ($r === self::LOAD_UNUSABLE) {
            return null;
        }
        $db->dirty = false;
        return $db;
    }

    /** In-memory database: no file, auto-save off. */
    public static function memory(): self
    {
        $db = new self();
        $db->autoSave = false;
        return $db;
    }

    /* ---------------------------------------------------------- */
    /* Collection access                                            */
    /* ---------------------------------------------------------- */

    /**
     * Collection access — creates on first use.
     *
     * @throws InvalidArgumentException for empty / "_meta" / invalid-charset names
     */
    public function collection(string $name): Collection
    {
        if (!self::validName($name)) {
            throw new \InvalidArgumentException(
                'invalid collection name (empty, reserved, or bad charset): ' . $name
            );
        }
        foreach ($this->collections as $c) {
            if ($c->name() === $name) {
                return $c;
            }
        }
        $c = new Collection($name, $this);
        $this->collections[] = $c;
        $this->dirty = true;   // a new collection must survive close()
        return $c;
    }

    /**
     * Read access that never creates — the const-correct equivalent
     * of the C++ const collection().
     *
     * @throws OutOfBoundsException if the collection does not exist
     */
    public function requireCollection(string $name): Collection
    {
        $c = $this->findCollection($name);
        if ($c === null) {
            throw new \OutOfBoundsException('collection does not exist: ' . $name);
        }
        return $c;
    }

    /** No-throw lookup, never creates (null if absent). */
    public function findCollection(string $name): ?Collection
    {
        foreach ($this->collections as $c) {
            if ($c->name() === $name) {
                return $c;
            }
        }
        return null;
    }

    /** Remove a whole collection. */
    public function drop(string $name): void
    {
        foreach ($this->collections as $i => $c) {
            if ($c->name() === $name) {
                array_splice($this->collections, $i, 1);
                $this->invalidateCache($name);
                $this->dirty = true;
                if ($this->autoSave && $this->batchDepth === 0 && !$this->readOnly) {
                    $this->save();
                }
                return;
            }
        }
    }

    public function collectionCount(): int
    {
        return count($this->collections);
    }

    /** Collection by position (for the JSON writer). */
    public function collectionAt(int $i): Collection
    {
        return $this->collections[$i];
    }

    /* ---------------------------------------------------------- */
    /* Persistence — bool status, never throw                       */
    /* ---------------------------------------------------------- */

    /** Save to disk (atomic). false on I/O error or read-only. */
    public function save(): bool
    {
        if ($this->path === '') {
            $this->dirty = false;
            $this->lastSaveOk = true;
            return true;
        }
        if ($this->readOnly) {
            $this->lastSaveOk = false;
            return false;
        }
        $json = Json::write($this, $this->pretty);
        $ok = self::writeAtomic($this->path, $json, $this->backup);
        if ($ok) {
            $this->dirty = false;
        }
        $this->lastSaveOk = $ok;
        return $ok;
    }

    /**
     * Re-read the file. On invalid content the collections are
     * cleared first, so the predictable state after a failed reload
     * is an empty database.
     */
    public function reload(): bool
    {
        if ($this->path === '') {
            $this->dirty = false;
            return true;
        }
        $this->collections = [];
        $this->invalidateCache(null);   // everything (python reload)
        $r = $this->loadFromFile();
        if ($r === self::LOAD_OK) {
            $this->dirty = false;
            return true;
        }
        return false;
    }

    /** Write the current state to another file (atomic). */
    public function exportTo(string $target): bool
    {
        if ($this->readOnly) {
            return false;
        }
        $json = Json::write($this, $this->pretty);
        return self::writeAtomic($target, $json, $this->backup);
    }

    /**
     * Rewrite the file in canonical compact form (and, on success,
     * drop the dirty flag). No-op true for in-memory databases.
     */
        /**
     * Import another UTinyDB JSON file (python {@code import_from}).
     * The incoming file's {@code _meta} is ignored (indexes/version
     * stay local). {@code 'replace'} clears every table first; the
     * row mode is {@code 'upsert'} when {@code $mode} is upsert,
     * otherwise merge. Rows keep their valid {@code _id} values.
     *
     * @return bool true on success, false on bad args / I/O / parse
     */
    /* ============================================================ */
    /* Query cache (python QueryCache parity)                       */
    /* ============================================================ */

    /** Null until enableQueryCache() is called. */
    public function queryCache(): ?QueryCache
    {
        return $this->queryCache;
    }

    /**
     * Create the cache (maxSize >= 1, python default 128) or
     * re-enable an existing one (size kept, as python does).
     *
     * @throws \InvalidArgumentException when maxSize < 1 on creation
     *         (python ValueError)
     */
    public function enableQueryCache(int $maxSize = 128): QueryCache
    {
        if ($this->queryCache === null) {
            $this->queryCache = new QueryCache($maxSize);
        } else {
            $this->queryCache->enabled = true;
        }
        return $this->queryCache;
    }

    /** Disable lookups/puts but keep entries and counters. */
    public function disableQueryCache(): void
    {
        if ($this->queryCache !== null) {
            $this->queryCache->enabled = false;
        }
    }

    /** Drop cached entries for one collection; null/'' drops
     *  everything. */
    public function invalidateCache(?string $collection): void
    {
        if ($this->queryCache !== null) {
            $this->queryCache->invalidate($collection);
        }
    }

    public function importFrom(string $path, string $mode): bool
    {
        if (!in_array($mode, ['merge', 'upsert', 'replace'], true)) {
            return false;
        }
        $text = @file_get_contents($path);
        if ($text === false) {
            return false;
        }

        // parse into a temporary in-memory database (the parser
        // enforces the _id policy; the incoming _meta stays local)
        $tmp = self::memory();
        if (!Json::parse($tmp, $text)) {
            return false;
        }

        if ($mode === 'replace') {
            while (!empty($this->collections)) {
                $last = $this->collections[array_key_last($this->collections)];
                $this->drop($last->name());
            }
            $this->invalidateCache(null);   // every cached entry
        }
        $rowMode = $mode === 'upsert' ? 'upsert' : 'merge';
        foreach ($tmp->collections as $src) {
            if ($src->name() === '_meta') {
                continue;
            }
            $dst = $this->collection($src->name()); // creates if missing
            $rows = [];
            for ($k = 0; $k < $src->docCount(); $k++) {
                $rows[] = $src->docAt($k)->copy();
            }
            $dst->importRows($rows, $rowMode, true);
        }
        return true;
    }

public function compact(): bool
    {
        if ($this->path === '') {
            $this->dirty = false;
            $this->lastSaveOk = true;
            return true;
        }
        if ($this->readOnly) {
            $this->lastSaveOk = false;
            return false;
        }
        $json = Json::write($this, false);
        $ok = self::writeAtomic($this->path, $json, $this->backup);
        if ($ok) {
            $this->dirty = false;
        }
        $this->lastSaveOk = $ok;
        return $ok;
    }

    /* ---------------------------------------------------------- */
    /* Batch mode                                                   */
    /* ---------------------------------------------------------- */

    /** Defer auto-save until the outermost endBatch(). */
    public function beginBatch(): void
    {
        $this->batchDepth++;
    }

    /**
     * Close one batch level; the outermost call flushes once if
     * dirty. Returns false only when a flush was needed and failed.
     */
    public function endBatch(): bool
    {
        if ($this->batchDepth > 0) {
            $this->batchDepth--;
        }
        if ($this->batchDepth === 0 && $this->dirty && $this->autoSave
                && !$this->readOnly && $this->path !== '') {
            return $this->save();
        }
        return true;
    }

    /* ---------------------------------------------------------- */
    /* Status                                                      */
    /* ---------------------------------------------------------- */

    public function isAutoSave(): bool
    {
        return $this->autoSave;
    }

    public function isPretty(): bool
    {
        return $this->pretty;
    }

    /** Whether unsaved changes are pending. */
    public function isDirty(): bool
    {
        return $this->dirty;
    }

    public function isReadOnly(): bool
    {
        return $this->readOnly;
    }

    /** Status of the last save()/compact() (auto-save observability). */
    public function lastSaveOk(): bool
    {
        return $this->lastSaveOk;
    }

    /** The database file path ('' for in-memory databases). */
    public function path(): string
    {
        return $this->path;
    }

    /**
     * Flush pending changes and release the database. Idempotent.
     * Like the C++ destructor: pending changes are written whatever
     * the auto_save mode, except in read-only mode; failures are
     * silent (a close must not throw) — call save() explicitly when
     * it matters. __destruct() calls this automatically.
     */
    public function close(): void
    {
        if ($this->closed) {
            return;
        }
        $this->closed = true;
        if ($this->path !== '' && $this->dirty && !$this->readOnly) {
            $this->save();
        }
    }

    public function __destruct()
    {
        $this->close();
    }

    /* ---------------------------------------------------------- */
    /* Name validation                                              */
    /* ---------------------------------------------------------- */

    /**
     * Collection names must match [A-Za-z_][A-Za-z0-9_-]{0,63};
     * "_meta" is reserved for the file format.
     */
    public static function validName(mixed $name): bool
    {
        if (!is_string($name) || $name === '' || strlen($name) > 64) {
            return false;
        }
        if ($name === '_meta') {
            return false;
        }
        return preg_match('/^[A-Za-z_][A-Za-z0-9_-]{0,63}$/', $name) === 1;
    }

    /* ---------------------------------------------------------- */
    /* Internals                                                   */
    /* ---------------------------------------------------------- */

    private function loadFromFile(): int
    {
        if ($this->path === '') {
            return self::LOAD_OK;
        }
        if (!file_exists($this->path)) {
            // brand-new file: the parent directory must exist,
            // otherwise the path is unusable (open -> null, fail fast)
            $parent = dirname($this->path);
            if ($parent !== '' && $parent !== '.' && !is_dir($parent)) {
                return self::LOAD_UNUSABLE;
            }
            return self::LOAD_OK;
        }
        if (!is_file($this->path)) {
            return self::LOAD_UNUSABLE;
        }
        $size = @filesize($this->path);
        if ($size !== false && $size > $this->maxFileBytes) {
            return self::LOAD_UNUSABLE;
        }
        $json = @file_get_contents($this->path);
        if ($json === false) {
            return self::LOAD_UNUSABLE;
        }
        if ($json === '') {
            return self::LOAD_OK;
        }
        try {
            $ok = Json::parse($this, $json);
        } catch (UniqueError $e) {
            // index restore violation: same documented policy as a
            // parse error — predictable state = empty database
            $ok = false;
        }
        if (!$ok) {
            // invalid file: predictable state = empty database
            $this->collections = [];
            return self::LOAD_INVALID;
        }
        return self::LOAD_OK;
    }

    public function markDirty(): void
    {
        $this->dirty = true;
    }

    public function batchDepth(): int
    {
        return $this->batchDepth;
    }

    /**
     * Atomic file write — tmp file + fflush/fsync + rename. A crash
     * during save can never leave a truncated JSON file. Optional
     * .bak keeps the previous version.
     */
    private static function writeAtomic(string $target, string $content, bool $backup): bool
    {
        $tmp = $target . '.tmp';

        if ($backup && is_file($target)) {
            @copy($target, $target . '.bak');   // best-effort
        }

        $fh = @fopen($tmp, 'wb');
        if ($fh === false) {
            return false;
        }
        $len = strlen($content);
        $ok = fwrite($fh, $content) === $len;
        if ($ok) {
            $ok = fflush($fh);
        }
        if ($ok && function_exists('fsync')) {
            $ok = fsync($fh);   // PHP >= 8.1
        }
        fclose($fh);
        if (!$ok) {
            @unlink($tmp);
            return false;
        }

        if (!@rename($tmp, $target)) {
            @unlink($tmp);
            return false;
        }
        return true;
    }
}
