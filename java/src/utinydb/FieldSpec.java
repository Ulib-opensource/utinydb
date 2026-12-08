package utinydb;

import java.util.ArrayList;
import java.util.List;
import java.util.function.Predicate;

/**
 * One field rule for {@link Collection#schema} (python FieldRule
 * parity). Session-level: schemas are NOT persisted in the file
 * format.
 *
 * <pre>
 * users.schema(Map.of(
 *     "age",  FieldSpec.of(ValType.INT),
 *     "name", FieldSpec.of(ValType.STRING).required(),
 *     "plan", FieldSpec.of(ValType.STRING).defaultValue("free"),
 *     "role", FieldSpec.in("admin", "user"),
 *     "score", FieldSpec.of(ValType.DOUBLE)));
 * </pre>
 *
 * Rules: {@code required} (missing/None rejected), {@code default}
 * (insert only — checked against the type at declaration,
 * python QueryError -&gt; IllegalArgumentException), {@code type}
 * (bool is NOT accepted for int fields; int IS accepted for double
 * fields), {@code in} (allowed list), {@code check} (predicate).
 * Violations raise {@link ConstraintException}.
 */
public final class FieldSpec {

    /** Empty = any type is accepted. */
    final List<ValType> types = new ArrayList<>();
    boolean required;
    boolean hasDefault;
    Object defaultValue;
    List<Object> allowed;
    Predicate<Object> check;

    private FieldSpec() {
    }

    /** Type constraint (one or several allowed types). */
    public static FieldSpec of(ValType... ts) {
        FieldSpec fs = new FieldSpec();
        for (ValType t : ts) {
            fs.types.add(t);
        }
        return fs;
    }

    /** No type constraint (any value accepted). */
    public static FieldSpec any() {
        return new FieldSpec();
    }

    /** Missing/None value is rejected (default false). */
    public FieldSpec required() {
        required = true;
        return this;
    }

    /** Applied when the field is absent on INSERT (never on update). */
    public FieldSpec defaultValue(Object v) {
        defaultValue = v;
        hasDefault = true;
        return this;
    }

    /** Allowed values ("in" list), no type constraint —
     *  FieldSpec.in("admin", "user"). */
    public static FieldSpec in(Object... vs) {
        FieldSpec fs = new FieldSpec();
        fs.allowed = new ArrayList<>(List.of(vs));
        return fs;
    }

    /** Arbitrary predicate — must return true (python check callable). */
    public FieldSpec check(Predicate<Object> fn) {
        check = fn;
        return this;
    }
}
