package utinydb;

/**
 * Thrown when a migration is refused: downwards, missing link, bad
 * step, or a callback that failed.
 *
 * <p>Python parity: {@code UTinyDBError} with the same messages.</p>
 */
public class MigrationException extends RuntimeException {
    public MigrationException(String message) {
        super(message);
    }
}
