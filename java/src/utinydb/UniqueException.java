package utinydb;

/**
 * Duplicate value on a unique index (python {@code UniqueError}).
 *
 * <p>IS-A {@link ConstraintException}: catching the base type covers
 * schema, foreign-key and unique violations together, exactly like
 * python's {@code UniqueError < ConstraintError}.</p>
 */
public class UniqueException extends ConstraintException {
    public UniqueException(String message) {
        super(message);
    }
}
