package utinydb;

import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.channels.FileChannel;
import java.nio.file.Files;
import java.nio.file.Path;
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
    private boolean dirty = false;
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
        Database db = new Database();
        db.path = path;
        db.pretty = opts.pretty;
        db.autoSave = opts.autoSave;
        db.backup = opts.backup;
        db.readOnly = opts.readOnly;
        db.maxFileBytes = opts.maxFileBytes > 0 ? opts.maxFileBytes : DEFAULT_MAX_FILE_BYTES;
        LoadResult r = db.loadFromFile();
        if (r == LoadResult.UNUSABLE) return null;
        db.dirty = false;
        return db;
    }

    /** In-memory database: no file, auto-save off. */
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
    public boolean save() {
        if (path.isEmpty()) {
            dirty = false;
            lastSaveOk = true;
            return true;
        }
        if (readOnly) {
            lastSaveOk = false;
            return false;
        }
        String json = Json.write(this, pretty);
        boolean ok = writeAtomic(path, json, backup);
        if (ok) dirty = false;
        lastSaveOk = ok;
        return ok;
    }

    /**
     * Re-read the file. On invalid content the collections are cleared
     * first, so the predictable state after a failed reload is an empty
     * database.
     */
    public boolean reload() {
        if (path.isEmpty()) {
            dirty = false;
            return true;
        }
        collections.clear();
        invalidateCache(null);   // everything (python reload)
        LoadResult r = loadFromFile();
        if (r == LoadResult.OK) {
            dirty = false;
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
        if (path.isEmpty()) {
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
        if (batchDepth == 0 && dirty && autoSave && !readOnly && !path.isEmpty()) {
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
        if (!path.isEmpty() && dirty && !readOnly) save();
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
    private static boolean writeAtomic(String target, String content, boolean backup) {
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
