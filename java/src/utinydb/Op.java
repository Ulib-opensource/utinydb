package utinydb;

/**
 * Atomic update operation — python operations.py parity.
 *
 * <p>Fields are top-level names for now (dot-path ops land with the
 * paths feature, like the C build). {@code value} is shared by
 * reference with the operation (python does the same).
 */
public final class Op {
    public enum Type {
        INCREMENT, DECREMENT, SET, UNSET, PUSH, PULL, ADD_TO_SET,
        MIN, MAX, TOGGLE, CURRENT_TIMESTAMP, REMOVE_FIELD,
        RENAME_FIELD
    }

    public final Type type;
    /** Target field (never {@code _id}). */
    public final String field;
    /** New name, {@link Type#RENAME_FIELD} only. */
    public final String field2;
    /** Value for Set/Push/Pull/AddToSet/Min/Max. */
    public final Object value;
    /** Amount for Increment/Decrement. */
    public final double amount;

    private Op(Type type, String field, String field2, Object value,
               double amount) {
        this.type = type;
        this.field = field;
        this.field2 = field2;
        this.value = value;
        this.amount = amount;
    }

    public static Op increment(String field, double amount) {
        return new Op(Type.INCREMENT, field, null, null, amount);
    }

    public static Op decrement(String field, double amount) {
        return new Op(Type.DECREMENT, field, null, null, amount);
    }

    public static Op set(String field, Object value) {
        return new Op(Type.SET, field, null, value, 0);
    }

    public static Op unset(String field) {
        return new Op(Type.UNSET, field, null, null, 0);
    }

    public static Op push(String field, Object value) {
        return new Op(Type.PUSH, field, null, value, 0);
    }

    public static Op pull(String field, Object value) {
        return new Op(Type.PULL, field, null, value, 0);
    }

    public static Op addToSet(String field, Object value) {
        return new Op(Type.ADD_TO_SET, field, null, value, 0);
    }

    public static Op min(String field, Object value) {
        return new Op(Type.MIN, field, null, value, 0);
    }

    public static Op max(String field, Object value) {
        return new Op(Type.MAX, field, null, value, 0);
    }

    public static Op toggle(String field) {
        return new Op(Type.TOGGLE, field, null, null, 0);
    }

    public static Op currentTimestamp(String field) {
        return new Op(Type.CURRENT_TIMESTAMP, field, null, null, 0);
    }

    public static Op removeField(String field) {
        return new Op(Type.REMOVE_FIELD, field, null, null, 0);
    }

    public static Op renameField(String oldName, String newName) {
        return new Op(Type.RENAME_FIELD, oldName, newName, null, 0);
    }
}
