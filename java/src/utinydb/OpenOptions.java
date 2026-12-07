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
    /** Load guard: refuse files bigger than this (bytes). */
    public long maxFileBytes = Database.DEFAULT_MAX_FILE_BYTES;

    public OpenOptions() {
    }

    public OpenOptions pretty(boolean v) { this.pretty = v; return this; }
    public OpenOptions autoSave(boolean v) { this.autoSave = v; return this; }
    public OpenOptions backup(boolean v) { this.backup = v; return this; }
    public OpenOptions readOnly(boolean v) { this.readOnly = v; return this; }
    public OpenOptions maxFileBytes(long v) { this.maxFileBytes = v; return this; }
}
