package utinydb;

import java.util.Optional;

/**
 * Pluggable storage backend (java analogue of python StorageBase).
 * A backend exchanges the serialized JSON <em>text</em> with the database:
 * {@link #load()} returns empty when there is no data yet.
 */
public interface Storage {
    /** JSON text of the stored database, or empty when none exists. */
    Optional<String> load();

    /** Persist the JSON text (true = ok). */
    boolean save(String json);

    /** Opaque freshness stamp for the caching wrapper (-1 = never fresh). */
    default long stamp() {
        return -1;
    }
}
