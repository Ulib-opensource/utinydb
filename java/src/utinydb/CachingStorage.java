package utinydb;

import java.util.Optional;

/**
 * Read cache around an inner backend (java analogue of python
 * CachingMiddleware). The wrapper does <em>not</em> own {@code inner}.
 * A null inner is unbound — {@link #load()} then reports failure
 * (python "not bound to a storage").
 */
public class CachingStorage implements Storage {
    private final Storage inner;
    private Optional<String> cache = Optional.empty();
    private boolean has = false;
    private long cachedStamp = 0;

    public CachingStorage(Storage inner) {
        this.inner = inner;
    }

    @Override
    public Optional<String> load() {
        if (inner == null) return Optional.empty();   /* unbound */
        long st = inner.stamp();
        if (has && st == cachedStamp) return cache;
        cache = inner.load();
        has = true;
        cachedStamp = inner.stamp();
        return cache;
    }

    @Override
    public boolean save(String json) {
        if (inner == null) return false;              /* unbound */
        if (!inner.save(json)) return false;
        cache = Optional.of(json);
        has = true;
        cachedStamp = inner.stamp();
        return true;
    }

    @Override
    public long stamp() {
        if (inner == null) return -1;
        return inner.stamp();
    }

    /** Drop the cached copy (python CachingMiddleware.invalidate()). */
    public void invalidate() {
        cache = Optional.empty();
        has = false;
        cachedStamp = 0;
    }
}
