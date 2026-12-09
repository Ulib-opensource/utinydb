package utinydb;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.security.SecureRandom;
import java.util.Base64;
import java.util.Optional;
import java.util.zip.GZIPInputStream;
import java.util.zip.GZIPOutputStream;

/**
 * Content codecs (java analogue of python Compression/EncryptionMiddleware).
 *
 * <p>Wire format (identical across all five languages):
 * <ul>
 *   <li>{@code GZIP}: {@code UTDBZ1:} + base64(gzip(json))</li>
 *   <li>{@code ENCRYPT}: {@code UTDBE1:} + base64(nonce16 || xor) where the
 *       keystream is sha256(passphrase || nonce || counter_be64) blocks</li>
 * </ul>
 * {@code decode} passes non-prefixed content through unchanged, so plain
 * files load even when a codec is configured (python behaviour).
 */
public enum Codec {
    NONE, GZIP, ENCRYPT;

    static final String Z_PREFIX = "UTDBZ1:";
    static final String E_PREFIX = "UTDBE1:";

    /**
     * Encode JSON text for storage. Returns {@code null} for {@link #NONE}
     * (caller keeps the raw text) or on failure.
     */
    public String encode(String content, String passphrase) {
        if (this == NONE) return null;
        byte[] raw = content.getBytes(StandardCharsets.UTF_8);
        try {
            if (this == GZIP) {
                ByteArrayOutputStream bos = new ByteArrayOutputStream();
                try (GZIPOutputStream gz = new GZIPOutputStream(bos)) {
                    gz.write(raw);
                }
                return Z_PREFIX + Base64.getEncoder().encodeToString(bos.toByteArray());
            }
            // ENCRYPT
            if (passphrase == null || passphrase.isEmpty()) return null;
            byte[] nonce = new byte[16];
            new SecureRandom().nextBytes(nonce);
            byte[] ks = keystream(passphrase, nonce, raw.length);
            byte[] cipher = new byte[raw.length];
            for (int i = 0; i < raw.length; i++) cipher[i] = (byte) (raw[i] ^ ks[i]);
            byte[] blob = new byte[16 + raw.length];
            System.arraycopy(nonce, 0, blob, 0, 16);
            System.arraycopy(cipher, 0, blob, 16, raw.length);
            return E_PREFIX + Base64.getEncoder().encodeToString(blob);
        } catch (IOException | RuntimeException | NoSuchAlgorithmException e) {
            return null;
        }
    }

    /**
     * Decode stored content back to JSON text. Plain (non-prefixed) content
     * is returned unchanged; a malformed payload yields empty.
     */
    public Optional<String> decode(String content, String passphrase) {
        if (this == NONE) return Optional.of(content);
        try {
            if (this == GZIP) {
                if (!content.startsWith(Z_PREFIX)) return Optional.of(content);
                byte[] blob = Base64.getDecoder().decode(content.substring(Z_PREFIX.length()));
                try (GZIPInputStream in = new GZIPInputStream(new ByteArrayInputStream(blob))) {
                    return Optional.of(new String(readAll(in), StandardCharsets.UTF_8));
                }
            }
            // ENCRYPT
            if (!content.startsWith(E_PREFIX)) return Optional.of(content);
            if (passphrase == null || passphrase.isEmpty()) return Optional.empty();
            byte[] blob = Base64.getDecoder().decode(content.substring(E_PREFIX.length()));
            if (blob.length < 16) return Optional.empty();
            byte[] nonce = new byte[16];
            System.arraycopy(blob, 0, nonce, 0, 16);
            int rawLen = blob.length - 16;
            byte[] ks = keystream(passphrase, nonce, rawLen);
            byte[] raw = new byte[rawLen];
            for (int i = 0; i < rawLen; i++) raw[i] = (byte) (blob[16 + i] ^ ks[i]);
            return Optional.of(new String(raw, StandardCharsets.UTF_8));
        } catch (IOException | RuntimeException | NoSuchAlgorithmException e) {
            return Optional.empty();
        }
    }

    private static byte[] keystream(String passphrase, byte[] nonce, int len)
            throws NoSuchAlgorithmException {
        MessageDigest md = MessageDigest.getInstance("SHA-256");
        byte[] pass = passphrase.getBytes(StandardCharsets.UTF_8);
        byte[] out = new byte[len];
        int off = 0;
        long counter = 0;
        while (off < len) {
            md.update(pass);
            md.update(nonce);
            for (int i = 0; i < 8; i++) md.update((byte) (counter >>> (56 - 8 * i)));
            byte[] digest = md.digest();   /* resets the digest */
            int n = Math.min(len - off, digest.length);
            System.arraycopy(digest, 0, out, off, n);
            off += n;
            counter++;
        }
        return out;
    }

    private static byte[] readAll(java.io.InputStream in) throws IOException {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        byte[] buf = new byte[8192];
        int n;
        while ((n = in.read(buf)) > 0) out.write(buf, 0, n);
        return out.toByteArray();
    }
}
