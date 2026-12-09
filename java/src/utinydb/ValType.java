package utinydb;

/**
 * Runtime type of a document field value.
 *
 * <p>UTinyDB stores flat scalar values only (like the C / C++ builds):
 * null, boolean, integer (long), double, string. Nested objects and
 * arrays are skipped by the parser.</p>
 */
public enum ValType {
    NULL,
    BOOL,
    INT,
    DOUBLE,
    STRING,
    OBJECT,
    ARRAY
}
