package utinydb;

/**
 * Raised when an update would modify the immutable {@code _id} field
 * (or violates another hard constraint).
 */
public class ConstraintException extends RuntimeException {
    public ConstraintException(String message) {
        super(message);
    }
}
