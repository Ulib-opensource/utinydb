<?php
declare(strict_types=1);
namespace UtinyDB;

/**
 * Content codecs (php analogue of python Compression/EncryptionMiddleware).
 *
 * Wire format (identical across all five languages):
 *   GZIP    : UTDBZ1: + base64(gzip(json))
 *   ENCRYPT : UTDBE1: + base64(nonce16 || xor) where the keystream is
 *             sha256(passphrase || nonce || counter_be64) blocks
 *
 * decode() passes non-prefixed content through unchanged, so plain files
 * load even when a codec is configured (python behaviour).
 */
enum Codec
{
    case None;
    case Gzip;
    case Encrypt;

    private const Z_PREFIX = 'UTDBZ1:';
    private const E_PREFIX = 'UTDBE1:';

    /** Encode JSON text for storage; null for None (raw) or failure. */
    public function encode(string $content, ?string $passphrase): ?string
    {
        if ($this === self::None) {
            return null;
        }
        try {
            if ($this === self::Gzip) {
                $gz = gzencode($content, 6);   /* level 6 = python gzip */
                if ($gz === false) {
                    return null;
                }
                return self::Z_PREFIX . base64_encode($gz);
            }
            // Encrypt
            if ($passphrase === null || $passphrase === '') {
                return null;
            }
            $raw = $content;   /* JSON text: no NUL bytes */
            $nonce = random_bytes(16);
            $ks = self::keystream($passphrase, $nonce, strlen($raw));
            $cipher = '';
            $len = strlen($raw);
            for ($i = 0; $i < $len; $i++) {
                $cipher .= chr(ord($raw[$i]) ^ ord($ks[$i]));
            }
            return self::E_PREFIX . base64_encode($nonce . $cipher);
        } catch (\Throwable $e) {
            return null;
        }
    }

    /** Decode stored content to JSON text; null on malformed payloads. */
    public function decode(string $content, ?string $passphrase): ?string
    {
        if ($this === self::None) {
            return $content;
        }
        try {
            if ($this === self::Gzip) {
                if (!str_starts_with($content, self::Z_PREFIX)) {
                    return $content;   /* plain file loads anyway */
                }
                $blob = base64_decode(substr($content, strlen(self::Z_PREFIX)), true);
                if ($blob === false) {
                    return null;
                }
                $out = gzdecode($blob);
                return $out === false ? null : $out;
            }
            // Encrypt
            if (!str_starts_with($content, self::E_PREFIX)) {
                return $content;   /* plain file loads anyway */
            }
            if ($passphrase === null || $passphrase === '') {
                return null;
            }
            $blob = base64_decode(substr($content, strlen(self::E_PREFIX)), true);
            if ($blob === false || strlen($blob) < 16) {
                return null;
            }
            $nonce = substr($blob, 0, 16);
            $cipher = substr($blob, 16);
            $ks = self::keystream($passphrase, $nonce, strlen($cipher));
            $out = '';
            $len = strlen($cipher);
            for ($i = 0; $i < $len; $i++) {
                $out .= chr(ord($cipher[$i]) ^ ord($ks[$i]));
            }
            return $out;
        } catch (\Throwable $e) {
            return null;
        }
    }

    /** sha256(passphrase || nonce || counter_be64) keystream blocks. */
    private static function keystream(string $passphrase, string $nonce, int $len): string
    {
        $out = '';
        $counter = 0;
        while (strlen($out) < $len) {
            $msg = $passphrase . $nonce . pack('J', $counter);
            $out .= hash('sha256', $msg, true);
            $counter++;
        }
        return substr($out, 0, $len);
    }
}
