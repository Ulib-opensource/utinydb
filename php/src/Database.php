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
    /** @internal 1 while an outermost transaction is active (python _tx_depth) */
    public int $txDepth = 0;
    /** Live file-format version (python db.version; written as _meta.version). */
    public int $version = self::FORMAT_VERSION;
    /** @internal Transaction active on this handle (python _active_tx) */
    public ?Transaction $activeTx = null;
    private int $batchDepth = 0;
    private bool $lastSaveOk = true;
    private int $maxFileBytes = self::DEFAULT_MAX_FILE_BYTES;
    private bool $closed = false;
    /** @var resource|null held <path>.lock (python FileLock) */
    private $lockFh = null;
    private bool $stampValid = false;
    private int $stampMtimeNs = 0;
    private int $stampSize = 0;

    /** Content codec (file flow) — python middlewares=[Codec...]. */
    private Codec $codec = Codec::None;

    /** Encrypt codec passphrase. */
    private ?string $passphrase = null;

    /** Custom backend (null = file) — python UTinyDB(storage=...). */
    private ?Storage $storage = null;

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
    /** Refresh the freshness stamp from the file's current stat. */
    private function stampRefresh(): void
    {
        if ($this->path === '') {
            $this->stampValid = false;
            return;
        }
        $st = @stat($this->path);
        if ($st === false) {
            $this->stampValid = false;
            return;
        }
        $this->stampValid = true;
        $this->stampMtimeNs = (int)($st['mtime'] * 1000000000);
        $this->stampSize = (int)$st['size'];
    }

    private function releaseLock(): void
    {
        if (is_resource($this->lockFh)) {
            @flock($this->lockFh, LOCK_UN);
            fclose($this->lockFh);
        }
        $this->lockFh = null;
    }

    /** Backing-file size in bytes (0 = in-memory / missing) — python size(). */
    public function size(): int
    {
        if ($this->path === '') {
            return 0;
        }
        $st = @stat($this->path);
        return $st === false ? 0 : (int)$st['size'];
    }

    /** True when the file changed on disk since this handle last loaded or
     *  saved it — python changed_externally(). */
    public function changedExternally(): bool
    {
        if ($this->path === '' || !$this->stampValid) {
            return false;
        }
        $st = @stat($this->path);
        if ($st === false) {
            return true;   /* vanished = changed */
        }
        $mtimeNs = (int)($st['mtime'] * 1000000000);
        return $mtimeNs !== $this->stampMtimeNs
            || (int)$st['size'] !== $this->stampSize;
    }

    public static function open(string $path, ?OpenOptions $opts = null): ?self
    {
        $opts ??= new OpenOptions();
        if ($opts->codec === Codec::Encrypt
            && ($opts->passphrase === null || $opts->passphrase === '')) {
            return null;   /* EncryptionMiddleware requires a passphrase */
        }
        $db = new self();
        $db->path = $path;
        $db->codec = $opts->codec;
        $db->passphrase = $opts->passphrase;
        $db->pretty = $opts->pretty;
        $db->autoSave = $opts->autoSave;
        $db->backup = $opts->backup;
        $db->readOnly = $opts->readOnly;
        $db->maxFileBytes = $opts->maxFileBytes > 0 ? $opts->maxFileBytes : self::DEFAULT_MAX_FILE_BYTES;
        if ($opts->fileLock && $db->path !== '') {
            $fh = @fopen($db->path . '.lock', 'c+');
            if ($fh === false || !@flock($fh, LOCK_EX | LOCK_NB)) {
                if (is_resource($fh)) {
                    fclose($fh);
                }
                // held by another opener (python StorageError)
                throw new StorageError(
                    'storage: file lock unavailable: ' . $db->path . '.lock');
            }
            $db->lockFh = $fh;
        }
        $r = $db->loadFromFile();
        if ($r === self::LOAD_UNUSABLE) {
            return null;
        }
        $db->dirty = false;
        $db->stampRefresh();
        if ($opts->autoMigrate) {
            /* Walk the registered chain as far as it goes (python
             * auto_migrate=True with FORMAT_VERSION = chain end; no
             * registrations = no-op). A bad step fails the open. */
            try {
                while (true) {
                    $st = self::findMigration($db->version);
                    if ($st === null) {
                        break;
                    }
                    if ($st[1] <= $db->version) {
                        throw new MigrationError('bad migration step');
                    }
                    $db->migrate($st[1]);
                }
            } catch (MigrationError $e) {
                return null;              // open fails (python)
            }
        }
        return $db;
    }

    /**
     * Open on a custom storage backend instead of a file (python
     * UTinyDB(storage=backend)). Codecs are file-only: opts with a
     * codec != None are rejected (python codec_requires_json_storage).
     */
    public static function openStorage(Storage $storage, ?OpenOptions $opts = null): ?self
    {
        $opts ??= new OpenOptions();
        if ($opts->codec !== Codec::None) {
            return null;   /* codecs are file-only */
        }
        $db = new self();
        $db->storage = $storage;
        $db->path = '';
        $db->pretty = $opts->pretty;
        $db->autoSave = $opts->autoSave;
        $db->backup = $opts->backup;
        $db->readOnly = $opts->readOnly;
        $db->maxFileBytes = $opts->maxFileBytes > 0
            ? $opts->maxFileBytes : self::DEFAULT_MAX_FILE_BYTES;
        $r = $db->loadFromFile();
        if ($r === self::LOAD_UNUSABLE) {
            return null;
        }
        $db->dirty = false;
        if ($opts->autoMigrate) {
            try {
                while (true) {
                    $st = self::findMigration($db->version);
                    if ($st === null) {
                        break;
                    }
                    if ($st[1] <= $db->version) {
                        throw new MigrationError('bad migration step');
                    }
                    $db->migrate($st[1]);
                }
            } catch (MigrationError $e) {
                return null;              /* open fails (python) */
            }
        }
        return $db;
    }

    /** True when backed by a custom storage (python storage=...). */
    public function hasStorage(): bool
    {
        return $this->storage !== null;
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
    /* ---- Migrations (python db.migrate / @UTinyDB.migration) ---- */
    /* The instance carries its format version ($version, written as
     * _meta.version on save). Migrations upgrade the LIVE data
     * (collections/documents — the PHP shape of python's fn(data))
     * and bump the version. */

    /**
     * Upgrade to target: $fn != null = one-shot (fn runs once,
     * version = target); null = walk the registered chain.
     * target == version is a no-op; target < version throws
     * MigrationError. Returns the new version.
     */
    public function migrate(int $target, ?callable $fn = null): int
    {
        if ($target < $this->version) {
            throw new MigrationError(
                'cannot migrate downwards (v' . $this->version
                . ' -> v' . $target . ')');
        }
        if ($target === $this->version) {
            return $this->version;
        }
        if ($fn !== null) {
            $fn($this);
            $this->version = $target;
            $this->dirty = true;          // persisted on save/close
            return $target;
        }
        $current = $this->version;
        while ($current < $target) {
            $st = self::findMigration($current);
            if ($st === null) {
                throw new MigrationError(
                    'no migration registered from v' . $current
                    . ' (target v' . $target . ')');
            }
            if ($st[1] <= $current || $st[1] > $target) {
                throw new MigrationError(
                    'bad migration step v' . $current . ' -> v' . $st[1]
                    . ' for target v' . $target);
            }
            ($st[2])($this);
            $current = $st[1];
            $this->version = $current;
            $this->dirty = true;
        }
        return $this->version;
    }

    /**
     * Register a chain step from -> to (replaces a step from the
     * same version; must be from < to). Mainly for migrate().
     */
    public static function registerMigration(int $fromV, int $toV,
                                             callable $fn): void
    {
        if ($fromV < 1 || $toV <= $fromV) {
            throw new \InvalidArgumentException(
                'bad migration step declaration (need 1 <= from < to)');
        }
        foreach (self::$migrations as $i => $st) {
            if ($st[0] === $fromV) {       // replace (python dict)
                self::$migrations[$i] = [$fromV, $toV, $fn];
                return;
            }
        }
        self::$migrations[] = [$fromV, $toV, $fn];
    }

    /** Drop every registered step (test isolation / reset). */
    public static function clearMigrations(): void
    {
        self::$migrations = [];
    }

    /**
     * Highest version this process can read: FORMAT_VERSION or the
     * highest registered migration target (python V2DB analogue).
     */
    public static function maxSupportedVersion(): int
    {
        $maxV = self::FORMAT_VERSION;
        foreach (self::$migrations as $st) {
            if ($st[1] > $maxV) {
                $maxV = $st[1];
            }
        }
        return $maxV;
    }

    /** [from, to, fn] for a step starting at $from, or null. */
    private static function findMigration(int $from): ?array
    {
        foreach (self::$migrations as $st) {
            if ($st[0] === $from) {
                return $st;
            }
        }
        return null;
    }

    /** @var list<array{int, int, callable}> process-global (python class-level) */
    private static array $migrations = [];

    public function save(): bool
    {
        if ($this->path === '' && $this->storage === null) {
            $this->dirty = false;
            $this->lastSaveOk = true;
            return true;
        }
        if ($this->readOnly) {
            $this->lastSaveOk = false;
            return false;
        }
        $json = Json::write($this, $this->pretty);
        if ($this->storage !== null) {
            /* custom backend receives the raw JSON text (codecs are
             * file-only — python codec_requires_json_storage) */
            $ok = $this->storage->save($json);
        } elseif ($this->codec !== Codec::None) {
            $enc = $this->codec->encode($json, $this->passphrase);
            if ($enc === null) {
                $this->lastSaveOk = false;
                return false;
            }
            $ok = self::writeAtomic($this->path, $enc, $this->backup);
        } else {
            $ok = self::writeAtomic($this->path, $json, $this->backup);
        }
        if ($ok) {
            $this->dirty = false;
            $this->stampRefresh();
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
        if ($this->path === '' && $this->storage === null) {
            $this->dirty = false;
            return true;
        }
        $this->collections = [];
        $this->invalidateCache(null);   // everything (python reload)
        $r = $this->loadFromFile();
        if ($r === self::LOAD_OK) {
            $this->dirty = false;
            $this->stampRefresh();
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
        if ($this->path === '' && $this->storage === null) {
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
                && !$this->readOnly
                && ($this->path !== '' || $this->storage !== null)) {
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
    /* ---- Transactions (python db.transaction() / db.begin()) ---- */
    /* Snapshot semantics: begin() snapshots into a private in-memory
     * shadow; Transaction::collection() / $tx['name'] handles write
     * to the shadow. commit() swaps + saves once (failed write
     * restores state and throws TransactionError); rollback()
     * discards the shadow. Nested begin() joins the outermost
     * transaction; destroying an unfinished outermost transaction
     * rolls it back. */
    public function begin(): Transaction
    {
        return new Transaction($this);
    }

    /**
     * Scope helper: commit on clean exit, rollback + rethrow on
     * exception (python `with db.transaction():`). Returns the
     * callback's result.
     */
    public function transaction(callable $fn): mixed
    {
        $tx = $this->begin();
        try {
            $r = $fn($tx);
        } catch (\Throwable $e) {
            if ($tx->active()) {
                $tx->rollback();
            }
            throw $e;
        }
        if ($tx->active()) {
            $tx->commit();                // may throw TransactionError
        }
        return $r;
    }

    /** True while an outermost transaction is active. */
    public function inTransaction(): bool
    {
        return $this->txDepth > 0;
    }

    /**
     * Exchange collection lists with another handle (transaction
     * commit/rollback) and rebind every incoming collection to THIS
     * database (Collection::$db drives auto-save and back-refs).
     *
     * @internal
     */
    public function swapCollections(Database $other): void
    {
        $incoming = $other->collections;
        $other->collections = $this->collections;
        $this->collections = $incoming;
        foreach ($this->collections as $c) {
            $c->rebindDb($this);
        }
    }

    /** @internal transaction commit restores the pre-tx dirty flag. */
    public function setDirty(bool $v): void
    {
        $this->dirty = $v;
    }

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
        if (($this->path !== '' || $this->storage !== null)
            && $this->dirty && !$this->readOnly) {
            $this->save();
        }
        $this->releaseLock();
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
        if ($this->storage !== null) {
            $text = $this->storage->load();
            if ($text === null || $text === '') {
                return self::LOAD_OK;   /* no data -> empty db */
            }
            try {
                $ok = Json::parse($this, $text);
            } catch (UniqueError $e) {
                $ok = false;
            }
            return $ok ? self::LOAD_OK : self::LOAD_INVALID;
        }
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
        if ($this->codec !== Codec::None) {
            $dec = $this->codec->decode($json, $this->passphrase);
            if ($dec === null) {
                return self::LOAD_INVALID;   /* decode failed */
            }
            $json = $dec;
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
    public static function writeAtomic(string $target, string $content, bool $backup): bool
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
