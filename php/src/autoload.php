<?php
/**
 * UTinyDB (PHP) — tiny autoloader (no Composer needed).
 *
 * Maps UtinyDB\Doc -> src/Doc.php, etc.
 */
declare(strict_types=1);

spl_autoload_register(static function (string $class): void {
    $prefix = 'UtinyDB\\';
    if (str_starts_with($class, $prefix)) {
        $name = substr($class, strlen($prefix));
        if (preg_match('/^[A-Za-z][A-Za-z0-9_]*$/', $name) === 1) {
            require __DIR__ . '/' . $name . '.php';
        }
    }
});
