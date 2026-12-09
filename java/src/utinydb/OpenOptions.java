package utinydb;

/**
 * Options for {@link Database#open(String, OpenOptions)}.
 *
 * <p>Plain option bag (public fields, like the C++ struct): fill it,
 * pass it, done.</p>
 */
public final class OpenOptions {
    /** Write indented JSON (true) or compact JSON (false). */
    public boolean pretty = true;
    /** Save after every mutation when no batch is open. */
    public boolean autoSave = true;
    /** Keep {@code <file>.bak} of the previous version on each overwrite. */
    public boolean backup = false;
    /** Refuse all disk writes: save()/exportTo()/compact() return false. */
    public boolean readOnly = false;
    /** Walk the registered migration chain on open; a bad step makes
     *  the open itself fail (null — python auto_migrate=True). */
    public boolean autoMigrate = false;
    public boolean fileLock = false;   // exclusive <path>.lock until close (python file_lock)
    public Codec codec = Codec.NONE;   // content codec for the file (python middlewares)
    public String passphrase = null;   // Encrypt codec requires it
    /** Load guard: refuse files bigger than this (bytes). */
    public long maxFileBytes = Database.DEFAULT_MAX_FILE_BYTES;

    public OpenOptions() {
    }

    public OpenOptions pretty(boolean v) { this.pretty = v; return this; }
    public OpenOptions autoSave(boolean v) { this.autoSave = v; return this; }
    public OpenOptions backup(boolean v) { this.backup = v; return this; }
    public OpenOptions readOnly(boolean v) { this.readOnly = v; return this; }
    public OpenOptions autoMigrate(boolean v) { this.autoMigrate = v; return this; }
    public OpenOptions fileLock(boolean v) { this.fileLock = v; return this; }
    public OpenOptions codec(Codec c) { this.codec = c; return this; }
    public OpenOptions passphrase(String p) { this.passphrase = p; return this; }
    public OpenOptions maxFileBytes(long v) { this.maxFileBytes = v; return this; }
}
