package utinydb;

/**
 * Import modes (python: "merge" | "upsert" | "replace").
 *
 * <ul>
 *   <li>{@link #MERGE} — skip rows whose {@code _id} already exists
 *       (missing ids are inserted).</li>
 *   <li>{@link #UPSERT} — update existing docs by {@code _id},
 *       insert the rest.</li>
 *   <li>{@link #REPLACE} — clear the target first, then insert every
 *       row.</li>
 * </ul>
 */
public enum ImportMode {
    MERGE,
    UPSERT,
    REPLACE
}
