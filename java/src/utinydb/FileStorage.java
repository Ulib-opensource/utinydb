package utinydb;

import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.Paths;
import java.util.Optional;

/**
 * File backend with atomic writes (java analogue of python JSONStorage).
 * Codec-free: content codecs are configured through {@link OpenOptions}
 * on the plain-path open flow.
 */
public class FileStorage implements Storage {
    private final String path;
    private final boolean backup;

    public FileStorage(String path) {
        this(path, false);
    }

    public FileStorage(String path, boolean backup) {
        this.path = path;
        this.backup = backup;
    }

    @Override
    public Optional<String> load() {
        Path p = Paths.get(path);
        try {
            if (path.isEmpty() || !Files.exists(p)) return Optional.empty();
            String text = new String(Files.readAllBytes(p), StandardCharsets.UTF_8);
            if (text.isEmpty()) return Optional.empty();
            return Optional.of(text);
        } catch (IOException e) {
            return Optional.empty();
        }
    }

    @Override
    public boolean save(String json) {
        if (path.isEmpty()) return false;
        return Database.writeAtomic(path, json, backup);
    }

    @Override
    public long stamp() {
        Path p = Paths.get(path);
        try {
            if (path.isEmpty() || !Files.exists(p)) return 0;
            long mtimeNs = Files.getLastModifiedTime(p).to(java.util.concurrent.TimeUnit.NANOSECONDS);
            long size = Files.size(p);
            return mtimeNs ^ (size << 24);
        } catch (IOException e) {
            return 0;
        }
    }
}
