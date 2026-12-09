<?php
declare(strict_types=1);

namespace UtinyDB;

/**
 * A named collection of documents.
 *
 * Insert clones the given document and assigns it the next
 * auto-increment id. Returned Doc objects are live references into
 * the collection: mutating them directly bypasses update()
 * validation and auto-save (documented escape hatch, same policy as
 * the C++/Java builds) — prefer update() for writes. Handles are
 * invalidated by remove(), clear(), reload() and drop().
 */
final class Collection
{
    private string $name;
    private Database $db;
    /** @var list<Doc> */
    private array $docs = [];
    private int $nextId = 1;
    /** @var array<string, Index> field indexes (name => Index) */
    private array $indexes = [];

    /** Point this handle at another database (transaction commit). @internal */
    public function rebindDb(Database $db): void
    {
        $this->db = $db;
    }

    public function __construct(string $name, Database $db)
    {
        $this->name = $name;
        $this->db = $db;
    }

    /* ---------------------------------------------------------- */
    /* Insert                                                      */
    /* ---------------------------------------------------------- */

    /**
     * Insert a copy of $doc. Returns the stored copy (live handle).
     * A user-supplied "_id" is ignored.
     */
    /* ============================================================ */
    /* Hooks (python HookManager / collection.before|after parity)  */
    /* ============================================================ */

    /** @var array<string, list<callable>> event => callbacks */
    private array $beforeHooks = [];
    /** @var array<string, list<callable>> */
    private array $afterHooks = [];
    /** @var list<callable> before-update hooks on the ops path */
    private array $opsHooks = [];

    /**
     * Register a before hook. $op is python's operation name
     * ('insert', 'update', 'delete', ...); hooks fire in
     * registration order.
     *
     * The callback receives the payload (Doc): it may mutate it in
     * place; for insert/update a non-null return substitutes it
     * (null = keep as mutated). For 'delete' the return is
     * discarded (python ignores it too). Throwing aborts the
     * operation — work already committed earlier in the same call
     * stays committed (python exceptions propagate the same way).
     */
    public function before(string $op, callable $fn): void
    {
        $this->beforeHooks['before_' . $op][] = $fn;
    }

    /** Register an after hook (observe only; same op names). */
    public function after(string $op, callable $fn): void
    {
        $this->afterHooks['after_' . $op][] = $fn;
    }

    /**
     * Ops-payload variant of before('update') — python passes the
     * op list through the same before_update event. The list is
     * read-only; throwing aborts.
     */
    public function beforeUpdateOps(callable $fn): void
    {
        $this->opsHooks[] = $fn;
    }

    private function runBefore(string $event, mixed $data): mixed
    {
        foreach ($this->beforeHooks[$event] ?? [] as $fn) {
            $r = $fn($data);                 // may throw -> abort
            if ($r !== null) {
                $data = $r;
            }
        }
        return $data;
    }

    private function runAfter(string $event, mixed $data): void
    {
        foreach ($this->afterHooks[$event] ?? [] as $fn) {
            $fn($data);                      // may throw -> abort
        }
    }

    /** @param list<\UtinyDB\Op> $ops */
    private function runBeforeOps(array $ops): void
    {
        foreach ($this->opsHooks as $fn) {
            $fn($ops);                       // may throw -> abort
        }
    }

    /* ---- schema + light foreign keys (session-level) ---- */
    /** @var array<string, array> field => parsed rule */
    private array $schemaRules = [];
    /** @var list<array{field:string, ref:string, refField:string}> */
    private array $fks = [];

    /**
     * Declare (or replace) validation rules for fields — session-level,
     * not persisted (python Collection.schema). Re-declaring a field
     * replaces its rule (python dict semantics).
     *
     * Spec mirrors python exactly:
     *   ['age' => 'int']                              // type only
     *   ['name' => ['type' => 'str', 'required' => true]]
     *   ['plan' => ['type' => 'str', 'default' => 'free']]
     *   ['role' => ['in' => ['admin', 'user']]]
     *   ['score' => ['type' => ['int', 'float']]]
     *   ['age' => ['type' => 'int',
     *              'check' => fn($v) => $v >= 0 && $v <= 150]]
     *
     * @throws \InvalidArgumentException when a default does not match
     *         the declared type (python QueryError)
     */
    public function schema(array $spec): static
    {
        foreach ($spec as $field => $rule) {
            $this->schemaRules[(string)$field] =
                self::parseFieldRule((string)$field, $rule);
        }
        return $this;
    }

    /**
     * Light foreign key: the value must exist in
     * ``refCollection.refField`` (default ``_id``). Validated on
     * insert/update only — no cascade, no repair on delete
     * ("light FK").
     */
    public function foreignKey(string $field, string $refCollection,
                               string $refField = '_id'): static
    {
        $this->fks[] = [
            'field' => $field,
            'ref' => $refCollection,
            'refField' => $refField,
        ];
        return $this;
    }

    /** Declared field names, in declaration order (python schema_fields). */
    public function schemaFields(): array
    {
        return array_keys($this->schemaRules);
    }

    /* ---- rule parsing + validation (python FieldRule/Schema) ---- */

    private static function parseTypeName(string $field,
                                         mixed $t): ValType
    {
        if (!is_string($t)) {
            throw new \InvalidArgumentException(
                "invalid type name for field '$field'");
        }
        return match ($t) {
            'int' => ValType::Int,
            'float', 'double' => ValType::Double,
            'str', 'string' => ValType::String,
            'bool' => ValType::Bool,
            'null' => ValType::Null,
            'object' => ValType::Object,
            'array' => ValType::Array,
            default => throw new \InvalidArgumentException(
                "unknown type '$t' for field '$field'"),
        };
    }

    /** @param mixed $rule bare type | list of types | spec array */
    private static function parseFieldRule(string $field,
                                           mixed $rule): array
    {
        $out = [
            'type' => null,        // list<ValType>|null (null = any)
            'required' => false,
            'has_default' => false,
            'default' => null,
            'allowed' => null,     // list<mixed>|null
            'check' => null,       // callable|null
        ];

        if (is_string($rule)) {
            $out['type'] = [self::parseTypeName($field, $rule)];
        } elseif (is_array($rule) && array_is_list($rule)) {
            $types = [];
            foreach ($rule as $t) {
                $types[] = self::parseTypeName($field, $t);
            }
            $out['type'] = $types;
        } elseif (is_array($rule)) {
            /* python FieldRule(spec): known keys only, unknown keys
             * are ignored (spec.get semantics) */
            if (array_key_exists('type', $rule)) {
                $t = $rule['type'];
                if (is_string($t)) {
                    $out['type'] = [self::parseTypeName($field, $t)];
                } elseif (is_array($t) && array_is_list($t)) {
                    $types = [];
                    foreach ($t as $one) {
                        $types[] = self::parseTypeName($field, $one);
                    }
                    $out['type'] = $types;
                } else {
                    throw new \InvalidArgumentException(
                        "invalid type for field '$field'");
                }
            }
            if (array_key_exists('required', $rule)) {
                $out['required'] = (bool)$rule['required'];
            }
            if (array_key_exists('default', $rule)) {
                $out['has_default'] = true;
                $out['default'] = $rule['default'];
            }
            if (array_key_exists('in', $rule)) {
                if (!is_array($rule['in'])) {
                    throw new \InvalidArgumentException(
                        "'in' must be a list for field '$field'");
                }
                $out['allowed'] = array_values($rule['in']);
            }
            if (array_key_exists('check', $rule)) {
                if (!is_callable($rule['check'])) {
                    throw new \InvalidArgumentException(
                        "'check' must be callable for field '$field'");
                }
                $out['check'] = $rule['check'];
            }
        } else {
            throw new \InvalidArgumentException(
                "invalid rule for field '$field'");
        }

        /* python: default validated against the type at declaration
         * (QueryError -> InvalidArgumentException) */
        if ($out['has_default'] && $out['type'] !== null
            && !self::typeOk($out['default'], $out['type'])) {
            throw new \InvalidArgumentException(
                "default for field '$field' does not match its type");
        }
        return $out;
    }

    /** @param list<ValType>|null $types null/empty = any */
    private static function typeOk(mixed $v, ?array $types): bool
    {
        if ($types === null || $types === []) {
            return true;
        }
        $t = self::typeOf($v);
        foreach ($types as $x) {
            if ($x === $t) {
                return true;
            }
            /* python: int is accepted for float fields */
            if ($x === ValType::Double && $t === ValType::Int) {
                return true;
            }
        }
        return false;
    }

    private static function typeOf(mixed $v): ValType
    {
        return match (true) {
            $v === null => ValType::Null,
            is_bool($v) => ValType::Bool,
            is_int($v) => ValType::Int,
            is_float($v) => ValType::Double,
            is_string($v) => ValType::String,
            is_array($v) => \array_is_list($v)
                ? ValType::Array : ValType::Object,
            default => ValType::Null,
        };
    }

    /** python type(v).__name__ style names for error messages. */
    private static function typeName(mixed $v): string
    {
        return match (self::typeOf($v)) {
            ValType::Null => 'NoneType',
            ValType::Bool => 'bool',
            ValType::Int => 'int',
            ValType::Double => 'float',
            ValType::String => 'str',
            ValType::Object => 'dict',
            ValType::Array => 'list',
        };
    }

    /** @param list<ValType> $types */
    private static function typeDesc(array $types): string
    {
        $names = [];
        foreach ($types as $t) {
            $names[] = match ($t) {
                ValType::Null => 'NoneType',
                ValType::Bool => 'bool',
                ValType::Int => 'int',
                ValType::Double => 'float',
                ValType::String => 'str',
                ValType::Object => 'dict',
                ValType::Array => 'list',
            };
        }
        return implode('/', $names);
    }

    /** python == : numbers compare across int/float, structures deep. */
    private static function valueEq(mixed $a, mixed $b): bool
    {
        if ((is_int($a) || is_float($a))
            && (is_int($b) || is_float($b))) {
            return (float)$a === (float)$b;
        }
        if (is_bool($a) || is_bool($b)) {
            return $a === $b;         // python: True != 1
        }
        if (is_array($a) && is_array($b)) {
            if (array_is_list($a) !== array_is_list($b)) {
                return false;
            }
            if (array_is_list($a)) {
                if (count($a) !== count($b)) {
                    return false;
                }
                foreach ($a as $i => $av) {
                    if (!self::valueEq($av, $b[$i])) {
                        return false;
                    }
                }
                return true;
            }
            if (count($a) !== count($b)) {
                return false;
            }
            foreach ($a as $k => $av) {
                if (!array_key_exists($k, $b)
                    || !self::valueEq($av, $b[$k])) {
                    return false;
                }
            }
            return true;
        }
        return $a === $b;
    }

    /**
     * Validate a document against the schema + FKs.
     * inserting=true applies defaults (python validate_insert);
     * false = update rules (no defaults, absent field ok).
     *
     * @throws ConstraintError
     */
    private function validateSchema(Doc $doc, bool $inserting): void
    {
        foreach ($this->schemaRules as $field => $r) {
            $present = $doc->has($field);
            $fields = $doc->fields();
            $v = $present ? $fields[$field] : null;

            if (!$present || $v === null) {
                if ($inserting) {
                    /* python: absent OR None both get the default */
                    if ($r['has_default']) {
                        $doc->setValue($field, $r['default']);
                        $v = $r['default'];
                        $present = true;
                    } elseif ($r['required']) {
                        throw new ConstraintError(
                            "missing required field '$field'");
                    } else {
                        continue;
                    }
                } else {
                    /* update: absent -> skip; None + !required ->
                     * skip; None + required -> error */
                    if (!$present || !$r['required']) {
                        continue;
                    }
                    throw new ConstraintError(
                        "field '$field' cannot be None");
                }
            }

            if ($v === null) {
                if ($r['required']) {
                    throw new ConstraintError(
                        "field '$field' cannot be None");
                }
                continue;
            }
            if (!self::typeOk($v, $r['type'])) {
                throw new ConstraintError(
                    "field '$field' expects "
                    . self::typeDesc($r['type'] ?? []) . ', got '
                    . self::typeName($v));
            }
            if ($r['allowed'] !== null) {
                $in = false;
                foreach ($r['allowed'] as $a) {
                    if (self::valueEq($a, $v)) {
                        $in = true;
                        break;
                    }
                }
                if (!$in) {
                    throw new ConstraintError(
                        "field '$field' value not in allowed list");
                }
            }
            if ($r['check'] !== null && !($r['check'])($v)) {
                throw new ConstraintError(
                    "field '$field' failed check");
            }
        }

        /* light foreign keys: insert/update only, no cascade */
        foreach ($this->fks as $fk) {
            $present = $doc->has($fk['field']);
            $fields = $doc->fields();
            $v = $present ? $fields[$fk['field']] : null;
            if (!$present || $v === null) {
                continue;             /* no check */
            }
            $found = false;
            $ref = $this->db?->findCollection($fk['ref']);
            if ($ref !== null) {
                foreach ($ref->docs as $rd) {
                    if ($rd->has($fk['refField'])) {
                        $rv = $rd->fields()[$fk['refField']];
                        if ($rv !== null && self::valueEq($rv, $v)) {
                            $found = true;
                            break;
                        }
                    }
                }
            }
            if (!$found) {
                throw new ConstraintError(
                    "foreign key '" . $fk['field'] . "' -> "
                    . $fk['ref'] . '.' . $fk['refField']
                    . ' does not exist');
            }
        }
    }

    /** Schema or FKs declared? (candidate validation needed) */
    private function hasSchema(): bool
    {
        return $this->schemaRules !== [] || $this->fks !== [];
    }

    public function insert(Doc $doc): Doc
    {
        $clone = $doc->copy();
        /* python: before_insert runs on the copy BEFORE the id is
         * assigned (the hook may substitute the document) */
        $clone = $this->runBefore('before_insert', $clone);
        $clone->assignId($this->nextId++);
        $clone->setValue('_id', $clone->getId());
        /* python: hooks -> id -> schema validate -> store */
        $this->validateSchema($clone, true);   /* throws -> discard */
        /* unique indexes first — python raises BEFORE storing */
        $this->indexesBeforeInsert($clone);
        $this->docs[] = $clone;
        $this->indexesAfterInsert($clone);
        $this->db?->invalidateCache($this->name);
        $this->autoSave();
        /* python: after_insert observes the stored doc (exceptions
         * propagate AFTER the insert — the doc stays) */
        $this->runAfter('after_insert', $clone);
        return $clone;
    }

    /**
     * Insert many documents with ONE save at the end (not one save
     * per insert). Returns the created ids, in order.
     *
     * @param list<Doc> $batch
     * @return list<int>
     */
    public function insertMany(array $batch): array
    {
        $ids = [];
        $wrap = false;
        if ($this->db->isAutoSave() && $this->db->batchDepth() === 0 && !$this->db->isReadOnly()) {
            $this->db->beginBatch();
            $wrap = true;
        }
        try {
            foreach ($batch as $doc) {
                $ids[] = $this->insert($doc)->getId();
            }
        } finally {
            /* a throwing hook must not leave the batch depth stuck */
            if ($wrap) {
                $this->db->endBatch();
            }
        }
        return $ids;
    }

    /* ---------------------------------------------------------- */
    /* Find — live handles                                         */
    /* ---------------------------------------------------------- */

    /** Document by id, or null. */
    public function get(int $id): ?Doc
    {
        foreach ($this->docs as $d) {
            if ($d->getId() === $id) {
                return $d;
            }
        }
        return null;
    }

    /** First document matching the query (empty query matches all), or null. */
    public function findOne(Doc $query): ?Doc
    {
        /* index-accelerated (python find()) */
        $doc = $this->indexLookup($query);
        if ($doc !== null) {
            return $doc;
        }
        foreach ($this->docs as $d) {
            if (self::matches($d, $query)) {
                return $d;
            }
        }
        return null;
    }

    /**
     * All documents matching the query (fresh list of live handles).
     * With $opts: sort / offset / limit on top of the match.
     *
     * @return list<Doc>
     */
    public function find(Doc $query, ?FindOptions $opts = null): array
    {
        /* Query cache (python find() parity): document conditions
         * only — findAll() is never cached (null condition) */
        $ckey = Json::writeDocLine($query);
        if ($opts !== null) {
            /* options are part of the key (python options tuple) */
            $ckey .= "\x1F" . $opts->sortBy . "\x1F"
                . ($opts->sortDesc ? '1' : '0') . "\x1F"
                . $opts->limit . "\x1F" . $opts->offset;
        }
        $cache = $this->db?->queryCache();
        if ($cache !== null) {
            $out = [];
            if ($cache->get($this->name, $ckey, $out)) {
                return $out;
            }
        }
        $lookup = $this->indexLookup($query);
        if ($lookup !== null) {
            /* the lookup already re-filtered with matches() */
            $results = [$lookup];
        } else {
            $results = [];
            foreach ($this->docs as $d) {
                if (self::matches($d, $query)) {
                    $results[] = $d;
                }
            }
        }
        if ($opts === null) {
            if ($cache !== null) {
                $cache->put($this->name, $ckey, $results);
            }
            return $results;
        }
        if ($opts->sortBy !== '' && count($results) > 1) {
            $key = $opts->sortBy;
            usort($results, static function (Doc $a, Doc $b) use ($key, $opts): int {
                $c = self::cmpTotal($a, $b, $key);
                return $opts->sortDesc ? -$c : $c;
            });
        }
        $offset = max(0, min($opts->offset, count($results)));
        $length = $opts->limit >= 0 ? $opts->limit : null;
        $final = array_slice($results, $offset, $length);
        if ($cache !== null) {
            $cache->put($this->name, $ckey, $final);
        }
        return $final;
    }

    /** All documents (fresh list of live handles). @return list<Doc> */
    public function findAll(): array
    {
        return $this->docs;
    }

    /** Whether at least one document matches. */
    public function exists(Doc $query): bool
    {
        return $this->findOne($query) !== null;
    }

    /** Whether a document with this id exists (no get() !== null noise). */
    public function existsId(int $id): bool
    {
        return $this->get($id) !== null;
    }

    /* ---------------------------------------------------------- */
    /* Simple comparisons (never throw; wrong type = no match)     */
    /* ---------------------------------------------------------- */

    /** Int AND float fields, compared numerically, > $bound. @return list<Doc> */
    public function findGt(string $field, float $bound): array
    {
        return $this->collect(static fn (Doc $d): bool => self::numMatch($d, $field, $bound, 0));
    }

    /** >= $bound — see findGt(). @return list<Doc> */
    public function findGte(string $field, float $bound): array
    {
        return $this->collect(static fn (Doc $d): bool => self::numMatch($d, $field, $bound, 1));
    }

    /** < $bound — see findGt(). @return list<Doc> */
    public function findLt(string $field, float $bound): array
    {
        return $this->collect(static fn (Doc $d): bool => self::numMatch($d, $field, $bound, 2));
    }

    /** <= $bound — see findGt(). @return list<Doc> */
    public function findLte(string $field, float $bound): array
    {
        return $this->collect(static fn (Doc $d): bool => self::numMatch($d, $field, $bound, 3));
    }

    /** String fields containing the given substring. @return list<Doc> */
    public function findContains(string $field, string $substr): array
    {
        return $this->collect(static function (Doc $d) use ($field, $substr): bool {
            $s = $d->getStr($field);
            return $s !== null && str_contains($s, $substr);
        });
    }

    /** Documents where the field is present (any type). @return list<Doc> */
    public function findHas(string $field): array
    {
        return $this->collect(static fn (Doc $d): bool => $d->has($field));
    }

    private static function numMatch(Doc $d, string $field, float $bound, int $op): bool
    {
        $t = $d->getType($field);
        if ($t !== ValType::Int && $t !== ValType::Double) {
            return false;
        }
        $v = (float) $d->getInt($field);
        // getInt truncates floats: use the raw float for comparisons
        if ($t === ValType::Double) {
            $v = $d->getDbl($field);
        }
        return match ($op) {
            0 => $v > $bound,
            1 => $v >= $bound,
            2 => $v < $bound,
            default => $v <= $bound,
        };
    }

    /**
     * @param callable(Doc): bool $p
     * @return list<Doc>
     */
    private function collect(callable $p): array
    {
        $out = [];
        foreach ($this->docs as $d) {
            if ($p($d)) {
                $out[] = $d;
            }
        }
        return $out;
    }

    /* ---------------------------------------------------------- */
    /* Total-order sort (deterministic, _id tiebreak)              */
    /* ---------------------------------------------------------- */

    private static function rank(mixed $v): int
    {
        if ($v === null) {
            return 0;   // missing or explicit null
        }
        if (is_bool($v)) {
            return 1;
        }
        if (is_int($v) || is_float($v)) {
            return 2;
        }
        if (is_string($v)) {
            return 3;
        }
        return 0;
    }

    private static function cmpTotal(Doc $a, Doc $b, string $field): int
    {
        $va = $a->fields()[$field] ?? null;
        $vb = $b->fields()[$field] ?? null;
        // note: a present null must rank 0 like a missing field
        $ra = array_key_exists($field, $a->fields()) ? self::rank($va) : 0;
        $rb = array_key_exists($field, $b->fields()) ? self::rank($vb) : 0;
        if ($ra !== $rb) {
            return $ra <=> $rb;
        }
        $c = 0;
        if ($ra === 1) {
            $c = ((int) $va) <=> ((int) $vb);
        } elseif ($ra === 2) {
            $c = ((float) $va) <=> ((float) $vb);
        } elseif ($ra === 3) {
            $c = $va <=> $vb;
        }
        if ($c === 0) {
            $c = $a->getId() <=> $b->getId();
        }
        return $c;
    }

    /* ---------------------------------------------------------- */
    /* Count / update / delete                                     */
    /* ---------------------------------------------------------- */

    public function count(): int
    {
        return count($this->docs);
    }

    /**
     * Merge $data into every matching document. Returns the number of
     * updated documents. An "_id" field in $data is never applied.
     */
    public function update(Doc $query, Doc $data): int
    {
        $updated = 0;
        foreach ($this->docs as $d) {
            if (self::matches($d, $query)) {
                /* python _apply_update: per-doc payload copy through
                 * before_update, merge, then after_update observes
                 * the committed doc. A throwing hook aborts; earlier
                 * docs stay committed (python exception semantics). */
                $payload = $data;
                if (isset($this->beforeHooks['before_update'])
                    && $this->beforeHooks['before_update'] !== []) {
                    $payload = $this->runBefore(
                        'before_update', $data->copy());
                }
                if ($this->hasSchema()) {
                    /* validate the candidate — no half-applied update */
                    $cand = $d->copy();
                    self::merge($cand, $payload);
                    $this->validateSchema($cand, false);
                    self::merge($d, $payload);
                } else {
                    self::merge($d, $payload);
                }
                $updated++;
                $this->db?->invalidateCache($this->name);
                $this->indexesRebuild();
                $this->runAfter('after_update', $d);
            }
        }
        if ($updated > 0) {
            $this->autoSave();
        }
        return $updated;
    }

    /** Update one document by id. Returns false if no such id. */
    public function updateById(int $id, Doc $data): bool
    {
        $d = $this->get($id);
        if ($d === null) {
            return false;
        }
        $payload = $data;
        if (isset($this->beforeHooks['before_update'])
            && $this->beforeHooks['before_update'] !== []) {
            $payload = $this->runBefore(
                'before_update', $data->copy());
        }
        if ($this->hasSchema()) {
            $cand = $d->copy();
            self::merge($cand, $payload);
            $this->validateSchema($cand, false);
            self::merge($d, $payload);
        } else {
            self::merge($d, $payload);
        }
        $this->db?->invalidateCache($this->name);
        $this->indexesRebuild();
        $this->autoSave();
        $this->runAfter('after_update', $d);
        return true;
    }

    /** Delete every matching document. Returns the number deleted. */
    public function remove(Doc $query): int
    {
        $deleted = 0;
        /* forward walk: hooks fire in python's document order */
        $i = 0;
        while ($i < count($this->docs)) {
            $d = $this->docs[$i];
            if (self::matches($d, $query)) {
                /* before_delete: return discarded (python ignores
                 * it), in-place mutations still apply */
                $this->runBefore('before_delete', $d);
                $this->indexesRemove($d);
                array_splice($this->docs, $i, 1);
                $deleted++;
                $this->db?->invalidateCache($this->name);
                /* after_delete sees the removed-but-alive doc */
                $this->runAfter('after_delete', $d);
            } else {
                $i++;
            }
        }
        if ($deleted > 0) {
            $this->autoSave();
        }
        return $deleted;
    }

    /** Delete one document by id. Returns false if no such id. */
    public function removeById(int $id): bool
    {
        foreach ($this->docs as $i => $d) {
            if ($d->getId() === $id) {
                $this->runBefore('before_delete', $d);
                $this->indexesRemove($d);
                array_splice($this->docs, $i, 1);
                $this->db?->invalidateCache($this->name);
                $this->runAfter('after_delete', $d);
                $this->autoSave();
                return true;
            }
        }
        return false;
    }

    /** Delete every document (keeps the collection). */
    public function clear(): void
    {
        if ($this->docs === []) {
            return;
        }
        $this->indexesClear();
        $this->docs = [];
        $this->db?->invalidateCache($this->name);
        $this->autoSave();
    }

    /* ---------------------------------------------------------- */
    /* Field indexes (python collection.create_index parity)       */
    /* ---------------------------------------------------------- */

    /**
     * Create a non-unique index on one or several fields.
     * Re-declaring the same name is a no-op (python: CREATE IF NOT EXISTS).
     *
     * @param list<string> $fields
     * @throws UniqueError an existing document violates a unique index
     */
    public function createIndex(string $name, array $fields): void
    {
        if (isset($this->indexes[$name])) {
            return;
        }
        $idx = new Index($fields, false);
        foreach ($this->docs as $d) {
            $idx->add($d);
        }
        $this->indexes[$name] = $idx;
    }

    /**
     * Create a UNIQUE index: at most one document per key.
     * Existing documents are validated FIRST — one violation
     * leaves the schema unchanged (python: CREATE UNIQUE).
     *
     * @param list<string> $fields
     * @throws UniqueError the collection already violates the index
     */
    public function createUniqueIndex(string $name, array $fields): void
    {
        if (isset($this->indexes[$name])) {
            return;
        }
        $idx = new Index($fields, true);
        foreach ($this->docs as $d) {
            $idx->add($d); /* throws -> nothing registered */
        }
        $this->indexes[$name] = $idx;
    }

    /** Drop an index by name. Returns false when unknown (python). */
    public function dropIndex(string $name): bool
    {
        if (!isset($this->indexes[$name])) {
            return false;
        }
        unset($this->indexes[$name]);
        return true;
    }

    /**
     * Index descriptors in creation order (name, fields, unique).
     *
     * @return list<IndexInfo>
     */
    public function indexes(): array
    {
        $out = [];
        foreach ($this->indexes as $name => $idx) {
            $out[] = new IndexInfo($name, $idx->fields, $idx->unique);
        }
        return $out;
    }

    /** @internal insert path: unique check BEFORE the doc is stored. */
    private function indexesBeforeInsert(Doc $doc): void
    {
        foreach ($this->indexes as $idx) {
            if ($idx->unique) {
                $idx->add($doc); /* throws UniqueError */
            }
        }
    }

    /** @internal insert path: non-unique add AFTER the doc is stored. */
    private function indexesAfterInsert(Doc $doc): void
    {
        foreach ($this->indexes as $idx) {
            if (!$idx->unique) {
                $idx->add($doc);
            }
        }
    }

    /** @internal update path: re-key every document after the commit. */
    private function indexesRebuild(): void
    {
        foreach ($this->indexes as $idx) {
            $idx->clear();
            foreach ($this->docs as $d) {
                $idx->add($d);
            }
        }
    }

    /** @internal delete path: drop the document from every index. */
    private function indexesRemove(Doc $doc): void
    {
        foreach ($this->indexes as $idx) {
            $idx->remove($doc);
        }
    }

    /** @internal clear path: every index goes with the documents. */
    private function indexesClear(): void
    {
        foreach ($this->indexes as $idx) {
            $idx->clear();
        }
    }

    /** Resolve one value through Collection's dot-path helper. */
    private static function indexResolveValue(Doc $doc, string $path): array
    {
        return self::resolve($doc->fields(), $path);
    }

    /**
     * Index-accelerated lookup for a condition whose top-level keys
     * cover the declared fields of an index (single-field index: the
     * condition must be exactly that field; composite: same field
     * set — the lookup keys are resolved in DECLARATION order, so a
     * condition order change is harmless).
     *
     * Returns the matching document, null when no index applies
     * (caller falls back to the full scan). The candidate is always
     * re-checked with matches() (python _IndexScan.filter_doc).
     */
    private function indexLookup(Doc $query): ?Doc
    {
        $q = $query->fields();
        if ($q === []) {
            return null;
        }
        foreach ($this->indexes as $idx) {
            $f = $idx->fields;
            if (\count($f) === 1) {
                if (\count($q) !== 1 || !array_key_exists($f[0], $q)) {
                    continue;
                }
            } else {
                sort($f);
                $qk = array_keys($q);
                sort($qk);
                if ($qk !== $f) {
                    continue;
                }
            }
            $pairs = [];
            foreach ($idx->fields as $field) {
                $pairs[] = self::indexResolveValue($query, $field);
            }
            $key = $idx->keyFrom($pairs);
            if ($key === null) {
                continue;
            }
            if ($idx->unique) {
                $bucket = $idx->entriesForKey($key);
                if ($bucket !== null) {
                    foreach ($bucket as $d) {
                        if (self::matches($d, $query)) {
                            return $d;
                        }
                    }
                }
                return null;   /* covered, and no match */
            }
            $bucket = $idx->entriesForKey($key);
            if ($bucket === null) {
                return null;   /* covered, and no match */
            }
            foreach ($bucket as $d) {
                if (self::matches($d, $query)) {
                    return $d;
                }
            }
            return null;       /* covered — the bucket is the answer */
        }
        return null;
    }

    /* ---------------------------------------------------------- */
    /* Matching / merging                                          */
    /* ---------------------------------------------------------- */

    private static function matches(Doc $doc, Doc $query): bool
    {
        $q = $query->fields();
        if ($q === []) {
            return true;
        }
        $f = $doc->fields();
        foreach ($q as $k => $v) {
            [$found, $actual] = self::resolve($f, (string)$k);
            if (!$found) {
                return false;
            }
            // strict: int 1 and float 1.0 are different values
            if ($actual !== $v) {
                return false;
            }
        }
        return true;
    }

    /**
     * Resolve a query key on a field array. Dot paths walk into
     * ASSOCIATIVE arrays only (python _resolve semantics — list
     * indices are not reachable from a query).
     */
    private static function resolve(array $fields,
                                    string $key): array
    {
        if (!str_contains($key, '.')) {
            return array_key_exists($key, $fields)
                ? [true, $fields[$key]] : [false, null];
        }
        $cur = $fields;
        foreach (explode('.', $key) as $part) {
            if (is_array($cur) && !\array_is_list($cur)
                    && array_key_exists($part, $cur)) {
                $cur = $cur[$part];
            } else {
                return [false, null];
            }
        }
        return [true, $cur];
    }

    private static function merge(Doc $target, Doc $data): void
    {
        foreach ($data->fields() as $k => $v) {
            if ($k === '_id') {
                continue;   // _id is immutable
            }
            $target->setValue($k, $v);
        }
    }

    private function autoSave(): void
    {
        $this->db->markDirty();
        if ($this->db->isAutoSave() && $this->db->batchDepth() === 0
                && !$this->db->isReadOnly()
                && ($this->db->path() !== '' || $this->db->hasStorage())) {
            $this->db->save();
        }
    }

    /* ---------------------------------------------------------- */
    /* Aggregations                                                */
    /* ---------------------------------------------------------- */

    /** Smallest int/float field value; 0 when none. */
    public function minInt(string $field): int
    {
        $found = false;
        $result = 0;
        foreach ($this->docs as $d) {
            $t = $d->getType($field);
            if ($t !== ValType::Int && $t !== ValType::Double) {
                continue;
            }
            $v = $d->getInt($field);
            if (!$found || $v < $result) {
                $result = $v;
                $found = true;
            }
        }
        return $result;
    }

    /** Largest int/float field value; 0 when none. */
    public function maxInt(string $field): int
    {
        $found = false;
        $result = 0;
        foreach ($this->docs as $d) {
            $t = $d->getType($field);
            if ($t !== ValType::Int && $t !== ValType::Double) {
                continue;
            }
            $v = $d->getInt($field);
            if (!$found || $v > $result) {
                $result = $v;
                $found = true;
            }
        }
        return $result;
    }

    /** Average of int/float field values; 0.0 when none. */
    public function avg(string $field): float
    {
        $sum = 0.0;
        $n = 0;
        foreach ($this->docs as $d) {
            $t = $d->getType($field);
            if ($t === ValType::Int || $t === ValType::Double) {
                $sum += $d->getDbl($field);
                $n++;
            }
        }
        return $n > 0 ? $sum / $n : 0.0;
    }

    /** Sum of int/float field values; 0 when none. */
    public function sumInt(string $field): int
    {
        $sum = 0;
        foreach ($this->docs as $d) {
            $t = $d->getType($field);
            if ($t === ValType::Int || $t === ValType::Double) {
                $sum += $d->getInt($field);
            }
        }
        return $sum;
    }

    /* ---------------------------------------------------------- */
    /* Metadata / parser hooks                                     */
    /* ---------------------------------------------------------- */

    public function name(): string
    {
        return $this->name;
    }

    /** Next auto-increment id (used by the JSON parser to repair missing _id). */
    /* ============================================================ */
    /* JSONL (python to_jsonl / from_jsonl / _import_rows parity)   */
    /* ============================================================ */

    /**
     * Export one JSON document per line (streaming-friendly format).
     * @return bool true on success, false on I/O or bad args.
     */
    public function toJsonl(string $path): bool
    {
        if ($path === '') {
            return false;
        }
        $f = @fopen($path, 'wb');
        if ($f === false) {
            return false;
        }
        $ok = true;
        foreach ($this->docs as $doc) {
            if (fwrite($f, Json::writeDocLine($doc) . "\n") === false) {
                $ok = false;
                break;
            }
        }
        fclose($f);
        return $ok;
    }

    /**
     * Import JSONL rows. Blank lines are skipped; an invalid line
     * aborts the whole import (nothing applied).
     *
     * @param string $mode        'merge' | 'upsert' | 'replace'
     * @param bool   $preserveId  keep a valid positive integer _id
     *                            from the row (python default: true)
     * @return int rows processed, or -1 on error (invalid mode,
     *             I/O, invalid JSON line)
     */
    public function fromJsonl(string $path, string $mode,
                              bool $preserveId = true): int
    {
        if (!in_array($mode, ['merge', 'upsert', 'replace'], true)) {
            return -1;
        }
        $text = @file_get_contents($path);
        if ($text === false) {
            return -1;
        }
        $rows = [];
        foreach (explode("\n", $text) as $line) {
            $t = trim($line);                  // python line.strip()
            if ($t === '') {                   // blank line
                continue;
            }
            $doc = Json::parseDoc($t);
            if ($doc === null) {
                return -1;                     // atomic: nothing applied
            }
            $rows[] = $doc;
        }
        return $this->importRows($rows, $mode, $preserveId);
    }

    /**
     * Shared by fromJsonl and Database::importFrom (python
     * _import_rows). Takes over $rows (stored or discarded).
     * @return int the number of rows processed.
     */
    public function importRows(array $rows, string $mode,
                               bool $preserveId): int
    {
        if ($mode === 'replace') {
            $this->clear();
        }
        $processed = 0;
        foreach ($rows as $row) {
            $fields = $row->fields();
            $given = $fields['_id'] ?? null;
            $hasId = is_int($given) && $given >= 1
                && $given <= 2147483647;
            $exists = $hasId && $this->existsId($given);

            if ($mode === 'upsert' && $exists) {
                $this->updateById($given, $row);
                $processed++;
                continue;
            }
            if ($mode === 'merge' && $exists) {
                $processed++;                  // keep existing doc
                continue;
            }

            // insert — keep a valid given _id when asked (python
            // insert(preserve_id=...)), else auto-increment
            if ($preserveId && $hasId && !$exists) {
                $row->assignId($given);
                $row->setValue('_id', $given);
                if ($given >= $this->nextId) {
                    $this->nextId = $given + 1;
                }
            } else {
                $row->removeField('_id');
                $id = $this->nextId++;
                $row->assignId($id);
                $row->setValue('_id', $id);
            }
            $this->indexesBeforeInsert($row);
            $this->docs[] = $row;
            $this->indexesAfterInsert($row);
            $processed++;
        }
        if ($processed > 0) {
            $this->db?->invalidateCache($this->name);
        }
        $this->autoSave();
        return $processed;
    }

    public function peekNextId(): int
    {
        return $this->nextId;
    }

    /**
     * Add a pre-built document directly, preserving its id (used by
     * the JSON parser — not part of the public mutation API).
     */
    public function addDocRaw(Doc $doc): void
    {
        if ($doc->getId() >= $this->nextId) {
            $this->nextId = $doc->getId() + 1;
        }
        $this->docs[] = $doc;
    }

    /** Number of documents (for the JSON writer). */
    public function docCount(): int
    {
        return count($this->docs);
    }

    /** Document by position (for the JSON writer). */
    public function docAt(int $i): Doc
    {
        return $this->docs[$i];
    }

    /* ---------------------------------------------------------- */
    /* CSV — RFC 4180 import/export (utdb-csv spec v1)             */
    /* ---------------------------------------------------------- */

    /** Export the collection as RFC 4180 CSV text (default options). */
    public function toCsv(?CsvOptions $opts = null): string
    {
        $opts ??= new CsvOptions();
        $d = Csv::delimiterOf($opts);
        $out = '';
        if ($opts->bom) {
            $out .= "\xEF\xBB\xBF";
        }
        $cols = Csv::columns($this->docs);
        if ($opts->header && $cols !== []) {
            foreach ($cols as $i => $col) {
                if ($i > 0) {
                    $out .= $d;
                }
                Csv::putString($out, $col, $d, false);
            }
            $out .= "\r\n";
        }
        foreach ($this->docs as $doc) {
            foreach ($cols as $i => $col) {
                if ($i > 0) {
                    $out .= $d;
                }
                Csv::putValue(
                    $out, Csv::valueOf($doc, $col), $d,
                    $opts->escapeFormulas
                );
            }
            $out .= "\r\n";
        }
        return $out;
    }

    /**
     * Write the collection to a CSV file. Returns false on I/O error.
     */
    public function exportCsv(string $path, ?CsvOptions $opts = null): bool
    {
        return file_put_contents($path, $this->toCsv($opts)) !== false;
    }

    /** Import CSV text (default options). */
    public function fromCsv(string $text, ?CsvOptions $opts = null): int
    {
        $opts ??= new CsvOptions();
        $d = Csv::delimiterOf($opts);
        $recs = Csv::parse($text, $d);
        if ($recs === null) {
            return -1;                          /* unterminated quote */
        }
        if ($recs === []) {
            return 0;                           /* empty file = 0 rows */
        }
        if (!$opts->header) {
            return -1;                          /* header required */
        }

        /* --- header --- */
        $cols = [];
        foreach ($recs[0] as $cell) {
            if ($cell[0] === '') {
                return -1;                      /* empty column name */
            }
            if (in_array($cell[0], $cols, true)) {
                return -1;                      /* duplicate column */
            }
            $cols[] = $cell[0];
        }

        /* --- build all documents (no mutation yet) --- */
        $built = [];
        $pending = [];
        $nrows = count($recs);
        for ($r = 1; $r < $nrows; $r++) {
            $cells = $recs[$r];
            if (count($cells) > count($cols)) {
                return -1;                      /* too many cells */
            }
            $doc = new Doc();
            $ncols = count($cols);
            for ($i = 0; $i < $ncols; $i++) {
                if ($i < count($cells)) {
                    Csv::setCell(
                        $doc, $cols[$i], $cells[$i][0], $cells[$i][1],
                        $opts->inferTypes
                    );
                } else {
                    $doc->setNull($cols[$i]);   /* short row -> null */
                }
            }
            $cand = $doc->tryGetInt('_id');
            $pending[] = ($cand !== null && $cand >= 1
                    && $cand <= 2147483647) ? $cand : null;
            $built[] = $doc;
        }

        /* --- apply: ids first, insert, one autoSave --- */
        $used = [];
        foreach ($built as $r => $doc) {
            $keep = $pending[$r];
            if ($keep !== null && !in_array($keep, $used, true)
                    && !$this->existsId($keep)) {
                $id = $keep;
                $doc->assignId($id);
                $doc->setValue('_id', $id);
                if ($id >= $this->nextId) {
                    $this->nextId = $id + 1;
                }
            } else {
                $doc->removeField('_id');       /* invalid/dup -> auto */
                $id = $this->nextId++;
                $doc->assignId($id);
                $doc->setValue('_id', $id);
            }
            $used[] = $id;
            $this->docs[] = $doc;
        }
        if ($built !== []) {
            $this->db?->invalidateCache($this->name);
        }
        $this->autoSave();
        return count($built);
    }

    /**
     * Import a CSV file. Returns -1 on I/O or structural error.
     */
    public function importCsv(string $path, ?CsvOptions $opts = null): int
    {
        $text = @file_get_contents($path);
        if ($text === false) {
            return -1;
        }
        return $this->fromCsv($text, $opts);
    }

    /* ---------------------------------------------------------- */
    /* Aggregates & convenience (feature parity)                   */
    /* ---------------------------------------------------------- */

    /** Update the first document matching query, or insert data when
     *  nothing matches ("_id" in data is never applied). */
    public function upsert(Doc $query, Doc $data): Doc
    {
        $existing = $this->findOne($query);
        if ($existing !== null) {
            $id = $existing->getId();
            $this->updateById($id, $data);
            return $this->get($id);
        }
        return $this->insert($data);
    }

    /** Distinct values of field (first-appearance order, null/missing
     *  skipped) — python-compatible alias. */
    public function distinct(string $field, ?Doc $query = null): array
    {
        $out = [];
        for ($i = 0; $i < $this->docCount(); $i++) {
            $doc = $this->docAt($i);
            if ($query !== null && !self::matches($doc, $query)) {
                continue;
            }
            $v = $doc->fields()[$field] ?? null;
            if ($v === null) {
                continue;
            }
            $dup = false;
            foreach ($out as $seen) {
                if (self::valEq($seen, $v)) {
                    $dup = true;
                    break;
                }
            }
            if (!$dup) {
                $out[] = $v;
            }
        }
        return $out;
    }

    /** Numbers compare by value (int/float mix matches python),
     *  everything else strictly (PHP loose == would make "1" == 1). */
    private static function valEq(mixed $a, mixed $b): bool
    {
        $na = is_int($a) || is_float($a);
        $nb = is_int($b) || is_float($b);
        if ($na && $nb) {
            return $a == $b;
        }
        return $a === $b;
    }

    /** Group matching docs by field (first-appearance key order). */
    public function groupBy(string $field, ?Doc $query = null,
                            ?GroupOpts $opts = null): array
    {
        $opts ??= new GroupOpts();
        /* PHP array keys are type-loose (1 == "1") and cannot hold
         * null — use a type-tagged string key plus a side channel
         * for the null group (python None key). */
        $groups = [];
        $nullMembers = [];
        for ($i = 0; $i < $this->docCount(); $i++) {
            $doc = $this->docAt($i);
            if ($query !== null && !self::matches($doc, $query)) {
                continue;
            }
            $key = $doc->fields()[$field] ?? null;
            if ($key === null) {
                $nullMembers[] = $doc;
                continue;
            }
            if (is_string($key)) {
                $gkey = 's:' . $key;
            } elseif (is_bool($key)) {
                $gkey = 'b:' . ($key ? '1' : '0');
            } else {
                $gkey = 'n:' . (string)(0 + $key);   /* 1 and 1.0 merge */
            }
            if (!isset($groups[$gkey])) {
                $groups[$gkey] = ['key' => $key, 'members' => []];
            }
            $groups[$gkey]['members'][] = $doc;
        }

        $rows = [];
        foreach ($groups as $g) {
            $rows[] = $this->makeGroupRow($field, $g['key'],
                $g['members'], $opts);
        }
        if ($nullMembers !== []) {
            $rows[] = $this->makeGroupRow($field, null,
                $nullMembers, $opts);
        }
        return $rows;
    }

    private function makeGroupRow(string $field, mixed $key,
                                  array $members,
                                  GroupOpts $opts): Doc
    {
        $row = new Doc();
        $row->setValue($field, $key);
        if ($opts->withCount) {
            $row->setInt('count', count($members));
        }
        if ($opts->avgField !== null) {
            $st = self::groupStats($members, $opts->avgField);
            self::setAggregate($row, 'avg', $opts->avgField, $st, 0);
        }
        if ($opts->sumField !== null) {
            $st = self::groupStats($members, $opts->sumField);
            self::setAggregate($row, 'sum', $opts->sumField, $st, 1);
        }
        if ($opts->minField !== null) {
            $st = self::groupStats($members, $opts->minField);
            self::setAggregate($row, 'min', $opts->minField, $st, 2);
        }
        if ($opts->maxField !== null) {
            $st = self::groupStats($members, $opts->maxField);
            self::setAggregate($row, 'max', $opts->maxField, $st, 3);
        }
        return $row;
    }

    /** Numeric stats over the group members for one aggregate field. */
    private static function groupStats(array $members,
                                       string $field): array
    {
        $st = ['n' => 0, 'allInt' => true,
               'sum' => 0.0, 'min' => 0.0, 'max' => 0.0];
        foreach ($members as $d) {
            $v = $d->fields()[$field] ?? null;
            if (is_int($v)) {
                $num = (float)$v;
            } elseif (is_float($v)) {
                $num = $v;
                $st['allInt'] = false;
            } else {
                continue;             /* bool/string/missing skipped */
            }
            if ($st['n'] === 0) {
                $st['sum'] = $st['min'] = $st['max'] = $num;
            } else {
                $st['sum'] += $num;
                if ($num < $st['min']) {
                    $st['min'] = $num;
                }
                if ($num > $st['max']) {
                    $st['max'] = $num;
                }
            }
            $st['n']++;
        }
        return $st;
    }

    /** kind: 0 avg (always float), 1 sum, 2 min, 3 max (int when all
     *  values were ints); empty group -> null. */
    private static function setAggregate(Doc $row, string $prefix,
                                         string $field, array $st,
                                         int $kind): void
    {
        $key = $prefix . '_' . $field;
        if ($st['n'] === 0) {
            $row->setNull($key);
            return;
        }
        if ($kind === 0) {
            $row->setDbl($key, $st['sum'] / $st['n']);
            return;
        }
        $v = match ($kind) {
            1 => $st['sum'],
            2 => $st['min'],
            default => $st['max'],
        };
        if ($st['allInt']) {
            $row->setInt($key, (int)$v);
        } else {
            $row->setDbl($key, $v);
        }
    }

    /* ---- Aliases (python-compatible names) ---- */

    /** find() over all matching docs. */
    public function search(Doc $query): array
    {
        return $this->find($query);
    }

    /** clear() — 1 when docs were removed, 0 otherwise. */
    public function truncate(): int
    {
        $had = $this->count() > 0;
        $this->clear();
        return $had ? 1 : 0;
    }

    /** Deep copies of every document. */
    public function toList(): array
    {
        $out = [];
        for ($i = 0; $i < $this->docCount(); $i++) {
            $out[] = $this->docAt($i)->copy();
        }
        return $out;
    }

    /** insert_many() — returns the inserted ids. */
    public function fromList(array $docs): array
    {
        return $this->insertMany($docs);
    }

    /* ---------------------------------------------------------- */
    /* Atomic operations (python operations.py parity)             */
    /* ---------------------------------------------------------- */

    /**
     * Apply a list of atomic ops to every doc matching query
     * (empty query = all docs). The change is built on a copy first
     * and only then committed in place — a rejected payload never
     * leaves a half-modified document.
     *
     * @throws ConstraintError when any op targets "_id" (checked
     *         BEFORE anything is applied)
     */
    public function updateOps(Doc $query, array $ops): int
    {
        self::validateOps($ops);
        $updated = 0;
        for ($i = 0; $i < $this->docCount(); $i++) {
            $doc = $this->docAt($i);
            if (!self::matches($doc, $query)) {
                continue;
            }
            /* python _apply_update on the ops path: before_update
             * receives the op list, then apply, then after_update */
            $this->runBeforeOps($ops);
            $cand = $doc->copy();
            foreach ($ops as $op) {
                self::applyOp($cand, $op);
            }
            /* validate the candidate BEFORE committing (python) */
            if ($this->hasSchema()) {
                $this->validateSchema($cand, false);
            }
            self::commitInPlace($doc, $cand);
            $updated++;
            $this->db?->invalidateCache($this->name);
            $this->indexesRebuild();
            $this->runAfter('after_update', $doc);
        }
        if ($updated > 0) {
            $this->autoSave();
        }
        return $updated;
    }

    /** Same, restricted to one document by id. */
    public function updateByIdOps(int $id, array $ops): bool
    {
        self::validateOps($ops);
        $target = $this->get($id);
        if ($target === null) {
            return false;
        }
        $this->runBeforeOps($ops);
        $cand = $target->copy();
        foreach ($ops as $op) {
            self::applyOp($cand, $op);
        }
        if ($this->hasSchema()) {
            $this->validateSchema($cand, false);
        }
        self::commitInPlace($target, $cand);
        $this->db?->invalidateCache($this->name);
        $this->indexesRebuild();
        $this->autoSave();
        $this->runAfter('after_update', $target);
        return true;
    }

    /** @throws ConstraintError */
    private static function validateOps(array $ops): void
    {
        foreach ($ops as $op) {
            if ($op->field === '_id') {
                throw new ConstraintError(
                    '_id is immutable and cannot be updated');
            }
        }
    }

    /** Replace target's fields with cand's, keeping the same Doc
     *  object (identity preserved for future indexes). */
    private static function commitInPlace(Doc $target, Doc $cand): void
    {
        foreach (array_keys($target->fields()) as $k) {
            $target->removeField($k);
        }
        foreach ($cand->fields() as $k => $v) {
            $target->setValue($k, $v);
        }
    }

    /** Doc payloads become arrays (the PHP representation of an
     *  object); arrays/scalars pass through like python. */
    private static function normalizeValue(mixed $v): mixed
    {
        if ($v instanceof Doc) {
            return $v->fields();
        }
        return $v;
    }

    private static function applyOp(Doc $doc, Op $op): void
    {
        switch ($op->type) {
            case Op::INCREMENT:
                self::applyNumeric($doc, $op, false);
                break;
            case Op::DECREMENT:
                self::applyNumeric($doc, $op, true);
                break;
            case Op::SET:
                $doc->setValue($op->field, self::normalizeValue($op->value));
                break;
            case Op::UNSET:
            case Op::REMOVE_FIELD:
                $doc->removeField($op->field);
                break;
            case Op::PUSH:
                self::applyPush($doc, $op, false);
                break;
            case Op::ADD_TO_SET:
                self::applyPush($doc, $op, true);
                break;
            case Op::PULL:
                self::applyPull($doc, $op);
                break;
            case Op::MIN:
                self::applyMinMax($doc, $op, false);
                break;
            case Op::MAX:
                self::applyMinMax($doc, $op, true);
                break;
            case Op::TOGGLE:
                self::applyToggle($doc, $op);
                break;
            case Op::CURRENT_TIMESTAMP:
                $doc->setStr($op->field, date('Y-m-d\TH:i:s'));
                break;
            case Op::RENAME_FIELD:
                if (!$doc->has($op->field)) {
                    break;          /* missing old name: no-op */
                }
                $v = $doc->fields()[$op->field];
                $doc->removeField($op->field);
                $doc->setValue($op->field2, $v); /* overwrites like python */
                break;
        }
    }

    private static function applyNumeric(Doc $doc, Op $op,
                                         bool $subtract): void
    {
        $cur = $doc->fields()[$op->field] ?? null;
        $isInt = true;
        $inum = 0;
        $num = 0.0;
        if (is_int($cur)) {
            $inum = $cur;
            $num = (float)$cur;
        } elseif (is_float($cur)) {
            $isInt = false;
            $num = $cur;
        }
        /* other types behave like 0 (python raises; we heal) */
        $amount = $subtract ? -$op->amount : $op->amount;
        if ($isInt && $op->amount === floor($op->amount)
                && is_finite($op->amount)) {
            $delta = (int)$op->amount;
            $doc->setInt($op->field,
                $inum + ($subtract ? -$delta : $delta));
        } else {
            $doc->setDbl($op->field,
                ($isInt ? (float)$inum : $num) + $amount);
        }
    }

    private static function applyMinMax(Doc $doc, Op $op,
                                        bool $isMax): void
    {
        $val = self::normalizeValue($op->value);
        $cur = $doc->fields()[$op->field] ?? null;
        if ($cur === null) {
            $doc->setValue($op->field, $val);
            return;
        }
        $nVal = is_int($val) || is_float($val);
        $nCur = is_int($cur) || is_float($cur);
        if ($nVal && $nCur) {
            $replace = $isMax ? ($val > $cur) : ($val < $cur);
        } elseif (is_string($val) && is_string($cur)) {
            $cmp = strcmp($val, $cur);
            $replace = $isMax ? ($cmp > 0) : ($cmp < 0);
        } else {
            return;                 /* mixed types: python TypeError */
        }
        if ($replace) {
            $doc->setValue($op->field, $val);
        }
    }

    private static function applyPush(Doc $doc, Op $op,
                                      bool $onlyIfAbsent): void
    {
        $cur = $doc->fields()[$op->field] ?? null;
        if (is_array($cur) && \array_is_list($cur)) {
            $list = $cur;
        } elseif ($cur === null) {
            $list = [];             /* python: create the list */
        } else {
            return;                 /* not a list -> no-op (python) */
        }
        $val = self::normalizeValue($op->value);
        if ($onlyIfAbsent) {
            foreach ($list as $e) {
                if (self::valEq($e, $val)) {
                    return;
                }
            }
        }
        $list[] = $val;
        $doc->setValue($op->field, $list);   /* read-modify-write */
    }

    private static function applyPull(Doc $doc, Op $op): void
    {
        $cur = $doc->fields()[$op->field] ?? null;
        if (!is_array($cur) || !\array_is_list($cur)) {
            return;
        }
        $val = self::normalizeValue($op->value);
        $out = [];
        foreach ($cur as $e) {
            if (!self::valEq($e, $val)) {
                $out[] = $e;
            }
        }
        $doc->setValue($op->field, $out);
    }

    private static function applyToggle(Doc $doc, Op $op): void
    {
        $cur = $doc->fields()[$op->field] ?? null;
        if ($cur === null) {
            $truthy = false;        /* missing -> set true */
        } elseif (is_bool($cur)) {
            $truthy = $cur;
        } elseif (is_int($cur) || is_float($cur)) {
            $truthy = $cur != 0;
        } elseif (is_string($cur)) {
            $truthy = $cur !== '';
        } else {
            $truthy = true;         /* arrays */
        }
        $doc->setBool($op->field, !$truthy);
    }
}
