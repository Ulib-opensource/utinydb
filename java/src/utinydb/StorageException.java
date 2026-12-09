package utinydb;

/**
 * Thrown when the file lock is already held by another opener
 * (java analogue of python StorageError).
 */
public class StorageException extends RuntimeException {
    public StorageException(String message) {
        super(message);
    }
}
