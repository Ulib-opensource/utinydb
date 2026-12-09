package utinydb;

/**
 * Thrown when a transaction is already finished, or when a commit
 * fails and the transaction has been rolled back.
 *
 * <p>Python parity: {@code TransactionError}.</p>
 */
public class TransactionException extends RuntimeException {
    public TransactionException(String message) {
        super(message);
    }
}
