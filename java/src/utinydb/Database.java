package utinydb;

import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.channels.FileChannel;
import java.io.RandomAccessFile;
import java.nio.channels.FileChannel;
import java.nio.channels.FileLock;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.concurrent.TimeUnit;
import java.nio.file.Paths;
import java.nio.file.StandardCopyOption;
import java.nio.file.StandardOpenOption;
import java.util.ArrayList;
import java.util.List;
import java.util.NoSuchElementException;

/**
 * UTinyDB — main database (one JSON file, RAII-style via {@link #close()}).
 *
 * <h2>Error policy — one rule per situation</h2>
 * <table border="1">
 *   <tr><th>Situation</th><th>Behaviour</th></tr>
 *   <tr><td>empty / {@code _meta} / invalid-charset collection name</td>
 *       <td>throws {@link IllegalArgumentException}</td></tr>
 *   <tr><td>{@link #requireCollection(String)} on a missing name</td>
 *       <td>throws {@link NoSuchElementException}</td></tr>
 *   <tr><td>{@code open()} — path unusable (directory, missing parent
 *       dir, unreadable, bigger than {@code maxFileBytes})</td>
 *       <td>returns {@code null}</td></tr>
 *   <tr><td>{@code open()} — invalid <b>content</b> (bad JSON / bad
 *       version / bad {@code _id})</td>
 *       <td>loads as an <b>empty</b> database (best-effort)</td></tr>
 *   <tr><td>{@link #save()} / {@link #reload()} / {@link #exportTo(String)}
 *       / {@link #compact()} / {@link #endBatch()}</td>
 *       <td>{@code boolean}, never throw (I/O error, disk full,
 *       permission denied, read-only refusal → {@code false})</td></tr>
 *   <tr><td>auto-save failure (incl. {@link #close()})</td>
 *       <td>silent by design; check {@link #save()} /
 *       {@link #lastSaveOk()} in normal flow</td></tr>
 * </table>
 *
 * <h2>Concurrency</h2>
 * Single-threaded: no internal locking. Do not use one Database from
 * several threads. Multi-process access is NOT supported (last writer
 * wins); saves are atomic (tmp + fsync + rename) so a reader always
 * sees a complete old or new file, never a torn one.
 */
public final class Database implements AutoCloseable {
    /** File format version written/understood by this build. */
    public static final int FORMAT_VERSION = 1;
    /** Default load guard: refuse files bigger than this. */
    public static final long DEFAULT_MAX_FILE_BYTES = 268435456L;  // 256 MiB

    private String path = "";
    private final List<Collection> collections = new ArrayList<>();
    private QueryCache queryCache;
    private boolean autoSave = true;
    private boolean pretty = true;
    private boolean backup = false;
    private boolean readOnly = false;
    boolean dirty = false;               // package: Transaction commit
    /** Live file-format version (python version; written as _meta.version). */
    int version = FORMAT_VERSION;
    private RandomAccessFile lockRaf = null;   // held <path>.lock (python FileLock)
    private FileChannel lockCh = null;
    private FileLock fileLockHeld = null;
    private boolean stampValid = false;
    private long stampMtimeNs = 0;
    private long stampSize = 0;
    private Codec codec = Codec.NONE;      // content codec (file flow)
    private String passphrase = null;      // Encrypt codec passphrase
    private Storage storage = null;        // custom backend (null = file)
    /** 1 while an outermost transaction is active (python _tx_depth). */
    int txDepth = 0;
    Transaction activeTx = null;
    private int batchDepth = 0;
    private boolean lastSaveOk = true;
    private long maxFileBytes = DEFAULT_MAX_FILE_BYTES;
    private boolean closed = false;

    private Database() {
    }

    /* ------------------------------------------------------------ */
    /* Factories                                                     */
    /* ------------------------------------------------------------ */

    /**
     * Open (or create) a database file. Returns {@code null} only when
     * the <b>path</b> itself is unusable; invalid content loads as an
     * empty database.
     */
    public static Database open(String path) {
        return open(path, new OpenOptions());
    }

    /** Open with pretty / auto_save toggles (compat with the C++ API). */
    public static Database open(String path, boolean pretty, boolean autoSave) {
        OpenOptions o = new OpenOptions();
        o.pretty = pretty;
        o.autoSave = autoSave;
        return open(path, o);
    }

    /** Open with full options. */
    public static Database open(String path, OpenOptions opts) {
        if (opts.codec == Codec.ENCRYPT
                && (opts.passphrase == null || opts.passphrase.isEmpty())) {
            return null;   // EncryptionMiddleware requires a passphrase
        }
        Database db = new Database();
        db.path = path;
        db.codec = opts.codec;
        db.passphrase = opts.passphrase;
        db.pretty = opts.pretty;
        db.autoSave = opts.autoSave;
        db.backup = opts.backup;
        db.readOnly = opts.readOnly;
        db.maxFileBytes = opts.maxFileBytes > 0 ? opts.maxFileBytes : DEFAULT_MAX_FILE_BYTES;
        if (opts.fileLock && db.path != null) {
            try {
                db.lockRaf = new RandomAccessFile(db.path + ".lock", "rw");
                db.lockCh = db.lockRaf.getChannel();
                db.fileLockHeld = db.lockCh.tryLock();
            } catch (IOException | java.nio.channels.OverlappingFileLockException e) {
                db.releaseLock();
                // held by another opener or this JVM (python StorageError)
                throw new StorageException(
                        "storage: file lock unavailable: " + db.path + ".lock");
            }
            if (db.fileLockHeld == null) {
                db.releaseLock();
                throw new StorageException(
                        "storage: file lock held: " + db.path + ".lock");
            }
        }
        LoadResult r = db.loadFromFile();
        if (r == LoadResult.UNUSABLE) return null;
        db.dirty = false;
        db.stampRefresh();
        if (opts.autoMigrate) {
            /* Walk the registered chain as far as it goes (python
             * auto_migrate=True with FORMAT_VERSION = chain end; no
             * registrations = no-op). A bad step fails the open. */
            try {
                for (;;) {
                    int[] st = findMigration(db.version);
                    if (st == null) break;
                    if (st[1] <= db.version) {
                        throw new MigrationException("bad migration step");
                    }
                    db.migrate(st[1], null);
                }
            } catch (MigrationException e) {
                return null;              // open fails (python)
            }
        }
        return db;
    }

    /**
     * Open on a custom storage backend instead of a file (python
     * UTinyDB(storage=backend)). Codecs are file-only: opts.codec
     * != NONE is rejected (python codec_requires_json_storage).
     */
    public static Database open(Storage storage, OpenOptions opts) {
        if (storage == null) return null;
        if (opts.codec != Codec.NONE) {
            return null;   // codecs are file-only
        }
        Database db = new Database();
        db.storage = storage;
        db.path = "";
        db.pretty = opts.pretty;
        db.autoSave = opts.autoSave;
        db.backup = opts.backup;
        db.readOnly = opts.readOnly;
        db.maxFileBytes = opts.maxFileBytes > 0 ? opts.maxFileBytes : DEFAULT_MAX_FILE_BYTES;
        LoadResult r = db.loadFromFile();
        if (r == LoadResult.UNUSABLE) return null;
        db.dirty = false;
        if (opts.autoMigrate) {
            try {
                for (;;) {
                    int[] st = findMigration(db.version);
                    if (st == null) break;
                    if (st[1] <= db.version) {
                        throw new MigrationException("bad migration step");
                    }
                    db.migrate(st[1], null);
                }
            } catch (MigrationException e) {
                return null;
            }
        }
        return db;
    }

    /** True when backed by a custom storage (python storage=...). */
    boolean hasStorage() {
        return storage != null;
    }

    /** In-memory database: no file, auto-save off. */
    private void releaseLock() {
        try {
            if (fileLockHeld != null) fileLockHeld.release();
        } catch (IOException ignored) {
        }
        fileLockHeld = null;
        try {
            if (lockCh != null) lockCh.close();
        } catch (IOException ignored) {
        }
        lockCh = null;
        try {
            if (lockRaf != null) lockRaf.close();
        } catch (IOException ignored) {
        }
        lockRaf = null;
    }

    private void stampRefresh() {
        if (path == null || path.isEmpty()) {
            stampValid = false;
            return;
        }
        try {
            stampMtimeNs = Files.getLastModifiedTime(Path.of(path))
                    .to(TimeUnit.NANOSECONDS);
            stampSize = Files.size(Path.of(path));
            stampValid = true;
        } catch (IOException e) {
            stampValid = false;
        }
    }

    /** Backing-file size in bytes (0 = in-memory / missing) — python size(). */
    public long size() {
        if (path == null || path.isEmpty()) return 0;
        try {
            return Files.size(Path.of(path));
        } catch (IOException e) {
            return 0;
        }
    }

    /** True when the file changed on disk since this handle last loaded or
     * saved it — python changed_externally(). */
    public boolean changedExternally() {
        if (path == null || path.isEmpty() || !stampValid) return false;
        try {
            long mtimeNs = Files.getLastModifiedTime(Path.of(path))
                    .to(TimeUnit.NANOSECONDS);
            return mtimeNs != stampMtimeNs
                    || Files.size(Path.of(path)) != stampSize;
        } catch (IOException e) {
            return true;   /* vanished = changed */
        }
    }

    public static Database memory() {
        Database db = new Database();
        db.autoSave = false;
        return db;
    }

    /* ------------------------------------------------------------ */
    /* Collection access                                              */
    /* ------------------------------------------------------------ */

    /**
     * Collection access — <b>creates</b> on first use.
     *
     * @throws IllegalArgumentException for empty / {@code _meta} /
     *         invalid-charset names
     */
    public Collection collection(String name) {
        if (!validName(name)) {
            throw new IllegalArgumentException(
                    "invalid collection name (empty, reserved, or bad charset): " + name);
        }
        for (Collection c : collections) {
            if (c.name().equals(name)) return c;
        }
        Collection c = new Collection(name, this);
        collections.add(c);
        dirty = true;   // a new collection must survive close()
        return c;
    }

    /**
     * Read access that never creates — the const-correct equivalent of
     * the C++ {@code const collection()}.
     *
     * @throws NoSuchElementException if the collection does not exist
     */
    public Collection requireCollection(String name) {
        Collection c = findCollection(name);
        if (c == null) throw new NoSuchElementException("collection does not exist: " + name);
        return c;
    }

    /** No-throw lookup, never creates ({@code null} if absent). */
    public Collection findCollection(String name) {
        for (Collection c : collections) {
            if (c.name().equals(name)) return c;
        }
        return null;
    }

    /** Remove a whole collection. */
    public void drop(String name) {
        for (int i = 0; i < collections.size(); i++) {
            if (collections.get(i).name().equals(name)) {
                collections.remove(i);
        invalidateCache(name);
                dirty = true;
                if (autoSave && batchDepth == 0 && !readOnly) save();
                return;
            }
        }
    }

    /** Number of collections. */
    public int collectionCount() {
        return collections.size();
    }

    /** Collection by position (for the JSON writer). */
    public Collection collectionAt(int i) {
        return collections.get(i);
    }

    /* ------------------------------------------------------------ */
    /* Persistence — boolean status, never throw                      */
    /* ------------------------------------------------------------ */

    /** Save to disk (atomic). {@code false} on I/O error or read-only. */
    /** Exchange collection lists with another handle (transaction
     *  commit/rollback) and rebind every incoming collection to THIS
     *  database (Collection::db drives auto-save and back-refs). */
    void swapCollections(Database other) {
        List<Collection> incoming = new ArrayList<>(other.collections);
        other.collections.clear();
        other.collections.addAll(collections);
        collections.clear();
        collections.addAll(incoming);
        for (Collection c : collections) {
            c.rebindDb(this);
        }
    }

    /* ---- Transactions (python db.transaction() / db.begin()) ---- */
    /* Snapshot semantics: begin() snapshots into a private in-memory
     * shadow; Transaction.collection() handles write to the shadow.
     * commit() swaps + saves once (failed write restores state and
     * throws TransactionException); rollback() discards the shadow.
     * Nested begin() joins the outermost transaction; closing an
     * unfinished outermost transaction rolls it back. */
    public Transaction begin() {
        return new Transaction(this);
    }

    /** Scope helper: commit on clean exit, rollback + rethrow on
     *  exception (python {@code with db.transaction():}). */
    public void transaction(java.util.function.Consumer<Transaction> fn) {
        Transaction tx = begin();
        try {
            fn.accept(tx);
        } catch (RuntimeException | Error e) {
            if (tx.active()) {
                tx.rollback();
            }
            throw e;
        }
        if (tx.active()) {
            tx.commit();                  // may throw TransactionException
        }
    }

    /** 1 while an outermost transaction is active. */
    public boolean inTransaction() {
        return txDepth > 0;
    }

    /* ---- Migrations (python db.migrate / @UTinyDB.migration) ---- */
    /* The instance carries its format version ({@link #version()},
     * written as _meta.version on save). Migrations upgrade the LIVE
     * data (collections/documents — the Java shape of python's
     * fn(data)) and bump the version. */

    /** Current file-format version (1 for a legacy file without _meta). */
    public int version() {
        return version;
    }

    /**
     * Upgrade to target: {@code fn != null} = one-shot (fn runs once,
     * version = target); {@code fn == null} = walk the registered
     * chain. target == version is a no-op; target &lt; version throws
     * {@link MigrationException}. Returns the new version.
     */
    public int migrate(int target, java.util.function.Consumer<Database> fn) {
        if (target < version) {
            throw new MigrationException(
                "cannot migrate downwards (v" + version + " -> v" + target + ")");
        }
        if (target == version) {
            return version;
        }
        if (fn != null) {
            fn.accept(this);
            version = target;
            dirty = true;                 // persisted on save/close
            return target;
        }
        int current = version;
        while (current < target) {
            int[] st = findMigration(current);
            if (st == null) {
                throw new MigrationException(
                    "no migration registered from v" + current
                    + " (target v" + target + ")");
            }
            if (st[1] <= current || st[1] > target) {
                throw new MigrationException(
                    "bad migration step v" + current + " -> v" + st[1]
                    + " for target v" + target);
            }
            MIGRATIONS.get(st[2]).fn.accept(this);
            current = st[1];
            version = current;
            dirty = true;
        }
        return version;
    }

    /** Chain variant (python migrate(target)). */
    public int migrate(int target) {
        return migrate(target, null);
    }

    /**
     * Register a chain step from -&gt; to (replaces a step from the
     * same version; must be from &lt; to). Mainly for {@link #migrate}.
     */
    public static void registerMigration(int fromV, int toV,
            java.util.function.Consumer<Database> fn) {
        if (fn == null || fromV < 1 || toV <= fromV) {
            throw new IllegalArgumentException(
                "bad migration step declaration (need 1 <= from < to)");
        }
        for (MigStep st : MIGRATIONS) {
            if (st.fromV == fromV) {       // replace (python dict)
                st.toV = toV;
                st.fn = fn;
                return;
            }
        }
        MIGRATIONS.add(new MigStep(fromV, toV, fn));
    }

    /** Drop every registered step (test isolation / reset). */
    public static void clearMigrations() {
        MIGRATIONS.clear();
    }

    /** Highest version this process can read: FORMAT_VERSION or the
     *  highest registered migration target (python V2DB analogue). */
    static int maxSupportedVersion() {
        int maxV = FORMAT_VERSION;
        for (MigStep st : MIGRATIONS) {
            if (st.toV > maxV) maxV = st.toV;
        }
        return maxV;
    }

    /** {from, to, index} for a step starting at from, or null. */
    private static int[] findMigration(int fromV) {
        for (int i = 0; i < MIGRATIONS.size(); i++) {
            MigStep st = MIGRATIONS.get(i);
            if (st.fromV == fromV) {
                return new int[]{st.fromV, st.toV, i};
            }
        }
        return null;
    }

    private static final class MigStep {
        int fromV;
        int toV;
        java.util.function.Consumer<Database> fn;
        MigStep(int fromV, int toV, java.util.function.Consumer<Database> fn) {
            this.fromV = fromV;
            this.toV = toV;
            this.fn = fn;
        }
    }

    /** Process-global like python's class-level UTinyDB._migrations. */
    private static final java.util.List<MigStep> MIGRATIONS =
        new java.util.ArrayList<>();

    public boolean save() {
        if (path.isEmpty() && storage == null) {
            dirty = false;
            lastSaveOk = true;
            return true;
        }
        if (readOnly) {
            lastSaveOk = false;
            return false;
        }
        String json = Json.write(this, pretty);
        boolean ok;
        if (storage != null) {
            // custom backend receives the raw JSON text (codecs are
            // file-only — python codec_requires_json_storage)
            ok = storage.save(json);
        } else if (codec != Codec.NONE) {
            String enc = codec.encode(json, passphrase);
            if (enc == null) {
                lastSaveOk = false;
                return false;
            }
            ok = writeAtomic(path, enc, backup);
        } else {
            ok = writeAtomic(path, json, backup);
        }
        if (ok) {
            dirty = false;
            stampRefresh();
        }
        lastSaveOk = ok;
        return ok;
    }

    /**
     * Re-read the file. On invalid content the collections are cleared
     * first, so the predictable state after a failed reload is an empty
     * database.
     */
    public boolean reload() {
        if (path.isEmpty() && storage == null) {
            dirty = false;
            return true;
        }
        collections.clear();
        invalidateCache(null);   // everything (python reload)
        LoadResult r = loadFromFile();
        if (r == LoadResult.OK) {
            dirty = false;
            stampRefresh();
            return true;
        }
        return false;
    }

    /** Write the current state to another file (atomic). */
    public boolean exportTo(String target) {
        if (readOnly) return false;
        String json = Json.write(this, pretty);
        return writeAtomic(target, json, backup);
    }

    /**
     * Rewrite the file in canonical compact form (and, on success,
     * drop the dirty flag). No-op {@code true} for in-memory databases.
     */
    /**
     * Import another UTinyDB JSON file (python {@code import_from}).
     * The incoming file's {@code _meta} is ignored (indexes/version
     * stay local). {@code REPLACE} clears every table first; the row
     * mode is {@link ImportMode#UPSERT} when {@code mode} is UPSERT,
     * otherwise merge. Rows keep their valid {@code _id} values.
     *
     * @return true on success, false on bad args / I/O / parse error
     */
    /* ============================================================ */
    /* Query cache (python QueryCache parity)                       */
    /* ============================================================ */

    /** {@code null} until {@link #enableQueryCache()} is called. */
    public QueryCache queryCache() {
        return queryCache;
    }

    /** Create the cache ({@code max_size >= 1}, python default 128)
     *  or re-enable an existing one (size kept, as python does).
     *  @throws IllegalArgumentException when {@code maxSize < 1}
     *          on creation (python {@code ValueError}). */
    public QueryCache enableQueryCache(int maxSize) {
        if (queryCache == null) {
            queryCache = new QueryCache(maxSize);
        } else {
            queryCache.enabled = true;
        }
        return queryCache;
    }

    /** Same with python's default size (128). */
    public QueryCache enableQueryCache() {
        return enableQueryCache(128);
    }

    /** Disable lookups/puts but keep entries and counters. */
    public void disableQueryCache() {
        if (queryCache != null) {
            queryCache.enabled = false;
        }
    }

    /** Drop cached entries for one collection; {@code null}/empty
     *  drops everything. */
    public void invalidateCache(String collection) {
        if (queryCache != null) {
            queryCache.invalidate(collection);
        }
    }

    public boolean importFrom(String path, ImportMode mode) {
        if (path == null || mode == null) return false;
        String text;
        try {
            text = java.nio.file.Files.readString(
                    java.nio.file.Path.of(path));
        } catch (java.io.IOException | java.nio.file.InvalidPathException e) {
            return false;
        }

        // parse into a temporary in-memory database (the parser
        // enforces the _id policy; the incoming _meta stays local)
        Database tmp = Database.memory();
        if (!Json.parse(tmp, text)) return false;

        if (mode == ImportMode.REPLACE) {
            while (!collections.isEmpty()) {
                drop(collections.get(collections.size() - 1).name());
            }
            invalidateCache(null);   // every cached entry
        }
        ImportMode rowMode = (mode == ImportMode.UPSERT)
                ? ImportMode.UPSERT : ImportMode.MERGE;
        for (int i = 0; i < tmp.collectionCount(); i++) {
            Collection src = tmp.collectionAt(i);
            if (src.name().equals("_meta")) continue;
            Collection dst = collection(src.name()); // creates if missing
            java.util.ArrayList<Doc> rows = new java.util.ArrayList<>();
            for (int k = 0; k < src.docCount(); k++)
                rows.add(src.docAt(k).copy());
            dst.importRows(rows, rowMode, true);
        }
        return true;
    }

    public boolean compact() {
        if (path.isEmpty() && storage == null) {
            dirty = false;
            lastSaveOk = true;
            return true;
        }
        if (readOnly) {
            lastSaveOk = false;
            return false;
        }
        String json = Json.write(this, /* pretty= */ false);
        boolean ok = writeAtomic(path, json, backup);
        if (ok) dirty = false;
        lastSaveOk = ok;
        return ok;
    }

    /* ------------------------------------------------------------ */
    /* Batch mode                                                     */
    /* ------------------------------------------------------------ */

    /** Defer auto-save until the outermost {@link #endBatch()}. */
    public void beginBatch() {
        batchDepth++;
    }

    /**
     * Close one batch level; the outermost call flushes once if dirty.
     * Returns {@code false} only when a flush was needed and failed.
     */
    public boolean endBatch() {
        if (batchDepth > 0) batchDepth--;
        if (batchDepth == 0 && dirty && autoSave && !readOnly
                && (!path.isEmpty() || storage != null)) {
            return save();
        }
        return true;
    }

    /* ------------------------------------------------------------ */
    /* Status                                                        */
    /* ------------------------------------------------------------ */

    public boolean isAutoSave() {
        return autoSave;
    }

    public boolean isPretty() {
        return pretty;
    }

    /** Whether unsaved changes are pending. */
    public boolean isDirty() {
        return dirty;
    }

    public boolean isReadOnly() {
        return readOnly;
    }

    /** Status of the last save()/compact() (auto-save observability). */
    public boolean lastSaveOk() {
        return lastSaveOk;
    }

    /** The database file path ("" for in-memory databases). */
    public String path() {
        return path;
    }

    /**
     * Flush pending changes and release the database. Idempotent.
     * Like the C++ destructor: pending changes are written whatever the
     * auto_save mode, except in read-only mode; failures are silent
     * (a close must not throw) — call {@link #save()} explicitly when
     * it matters.
     */
    @Override
    public void close() {
        if (closed) return;
        closed = true;
        if ((!path.isEmpty() || storage != null) && dirty && !readOnly) save();
        releaseLock();
    }

    /* ------------------------------------------------------------ */
    /* Name validation                                                */
    /* ------------------------------------------------------------ */

    /**
     * Collection names must match {@code [A-Za-z_][A-Za-z0-9_-]{0,63}};
     * {@code _meta} is reserved for the file format.
     */
    public static boolean validName(String name) {
        if (name == null || name.isEmpty() || name.length() > 64) return false;
        if (name.equals("_meta")) return false;
        char c0 = name.charAt(0);
        boolean firstOk = (c0 >= 'a' && c0 <= 'z') || (c0 >= 'A' && c0 <= 'Z') || c0 == '_';
        if (!firstOk) return false;
        for (int i = 1; i < name.length(); i++) {
            char c = name.charAt(i);
            boolean ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
                    || (c >= '0' && c <= '9') || c == '_' || c == '-';
            if (!ok) return false;
        }
        return true;
    }

    /* ------------------------------------------------------------ */
    /* Internals                                                     */
    /* ------------------------------------------------------------ */

    enum LoadResult { OK, INVALID_CONTENT, UNUSABLE }

    private LoadResult loadFromFile() {
        if (storage != null) {
            java.util.Optional<String> text = storage.load();
            if (text.isEmpty() || text.get().isEmpty()) return LoadResult.OK;
            boolean parsed;
            try {
                parsed = Json.parse(this, text.get());
            } catch (RuntimeException e) {
                parsed = false;
            }
            return parsed ? LoadResult.OK : LoadResult.INVALID_CONTENT;
        }
        if (path.isEmpty()) return LoadResult.OK;
        Path p = Paths.get(path);
        try {
            if (!Files.exists(p)) {
                // brand-new file: the parent directory must exist,
                // otherwise the path is unusable (open -> null, fail fast)
                Path parent = p.toAbsolutePath().getParent();
                if (parent != null && !Files.isDirectory(parent)) return LoadResult.UNUSABLE;
                return LoadResult.OK;
            }
            if (!Files.isRegularFile(p)) return LoadResult.UNUSABLE;
            long size = Files.size(p);
            if (size > maxFileBytes) return LoadResult.UNUSABLE;
            String json;
            try {
                json = new String(Files.readAllBytes(p), java.nio.charset.StandardCharsets.UTF_8);
            } catch (IOException e) {
                return LoadResult.UNUSABLE;
            }
            if (json.isEmpty()) return LoadResult.OK;
            if (codec != Codec.NONE) {
                java.util.Optional<String> dec = codec.decode(json, passphrase);
                if (dec.isEmpty()) return LoadResult.INVALID_CONTENT;
                json = dec.get();
            }
            boolean parsed;
            try {
                parsed = Json.parse(this, json);
            } catch (RuntimeException e) {
                /* index restore violation (UniqueException) follows the
                 * same documented policy as a parse error: predictable
                 * state = empty database */
                parsed = false;
            }
            if (!parsed) {
                // invalid file: predictable state = empty database
                collections.clear();
                return LoadResult.INVALID_CONTENT;
            }
            return LoadResult.OK;
        } catch (IOException e) {
            return LoadResult.UNUSABLE;
        }
    }

    void markDirty() {
        dirty = true;
    }

    int batchDepth() {
        return batchDepth;
    }

    /**
     * Atomic file write — tmp file + fsync + rename. A crash during
     * save can never leave a truncated JSON file. Optional {@code .bak}
     * keeps the previous version.
     */
    static boolean writeAtomic(String target, String content, boolean backup) {
        Path t = Paths.get(target);
        Path tmp = Paths.get(target + ".tmp");

        if (backup) {
            try {
                if (Files.isRegularFile(t)) {
                    Files.copy(t, Paths.get(target + ".bak"),
                            StandardCopyOption.REPLACE_EXISTING);
                }
            } catch (IOException ignored) {
                // backup is best-effort: never blocks the save itself
            }
        }

        try (FileChannel ch = FileChannel.open(tmp,
                StandardOpenOption.CREATE, StandardOpenOption.TRUNCATE_EXISTING,
                StandardOpenOption.WRITE)) {
            ByteBuffer buf = ByteBuffer.wrap(content.getBytes(java.nio.charset.StandardCharsets.UTF_8));
            while (buf.hasRemaining()) ch.write(buf);
            ch.force(true);   // fsync before rename
        } catch (IOException e) {
            try {
                Files.deleteIfExists(tmp);
            } catch (IOException ignored) {
            }
            return false;
        }

        try {
            try {
                Files.move(tmp, t, StandardCopyOption.ATOMIC_MOVE,
                        StandardCopyOption.REPLACE_EXISTING);
            } catch (java.nio.file.AtomicMoveNotSupportedException e) {
                Files.move(tmp, t, StandardCopyOption.REPLACE_EXISTING);
            }
            return true;
        } catch (IOException e) {
            try {
                Files.deleteIfExists(tmp);
            } catch (IOException ignored) {
            }
            return false;
        }
    }
}
