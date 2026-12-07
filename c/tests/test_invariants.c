/*
 * test_invariants.c — internal invariants after every operation (item:
 * "tests qui vérifient les invariants après chaque opération") +
 * deterministic mutation fuzz of the JSON parser.
 */

/* Invariants (see header/README):
 *  1. collection names are unique and valid
 *  2. every document _id is unique within its collection, >= 1
 *  3. next_id > max(_id) for every non-empty collection
 *  4. count/capacity consistency (count <= capacity, arrays non-NULL)
 *  5. udoc _id field (when present) == doc->_id member
 *  6. dirty flag is 0 right after open/save/reload
 */
static int check_invariants(const UTinyDB *db, const char *where)
{
    int ok = 1;
    if (!db) {
        printf("  FAIL invariants (%s): NULL db\n", where);
        return 0;
    }
    size_t n = utinydb_collection_count(db);
    for (size_t i = 0; i < n; i++) {
        const UCollection *col = db->collections[i];
        /* unique name */
        for (size_t j = i + 1; j < n; j++) {
            if (strcmp(db->collections[i]->name, db->collections[j]->name) == 0) {
                printf("  FAIL invariants (%s): duplicate collection %s\n",
                       where, col->name);
                ok = 0;
            }
        }
        if (col->count > col->capacity) {
            printf("  FAIL invariants (%s): count > capacity in %s\n",
                   where, col->name);
            ok = 0;
        }
        if (col->count > 0 && !col->docs) {
            printf("  FAIL invariants (%s): NULL docs array in %s\n",
                   where, col->name);
            ok = 0;
        }
        int max_id = 0;
        for (size_t d = 0; d < col->count; d++) {
            const UDoc *doc = col->docs[d];
            if (!doc) {
                printf("  FAIL invariants (%s): NULL doc in %s\n", where, col->name);
                ok = 0;
                continue;
            }
            if (doc->_id < 1) {
                printf("  FAIL invariants (%s): _id %d < 1 in %s\n",
                       where, doc->_id, col->name);
                ok = 0;
            }
            if (doc->_id > max_id) max_id = doc->_id;
            /* unique ids */
            for (size_t e = d + 1; e < col->count; e++) {
                if (col->docs[e] && col->docs[e]->_id == doc->_id) {
                    printf("  FAIL invariants (%s): duplicate _id %d in %s\n",
                           where, doc->_id, col->name);
                    ok = 0;
                }
            }
            /* _id field mirrors the member */
            for (size_t f = 0; f < doc->count; f++) {
                if (strcmp(doc->fields[f].key, "_id") == 0) {
                    if (doc->fields[f].value.type != UTDB_INT ||
                        (int)doc->fields[f].value.int_val != doc->_id) {
                        printf("  FAIL invariants (%s): _id field mismatch in %s\n",
                               where, col->name);
                        ok = 0;
                    }
                }
            }
        }
        if (col->next_id <= max_id) {
            printf("  FAIL invariants (%s): next_id %d <= max %d in %s\n",
                   where, col->next_id, max_id, col->name);
            ok = 0;
        }
    }
    if (!ok)
        printf("  (invariant check failed at: %s)\n", where);
    return ok;
}

static void test_invariants_through_lifecycle(void)
{
    const char *p = "/tmp/utinydb_invariants.json";
    remove(p);

    UTinyDB *db = utinydb_open(p);
    ASSERT_NOT_NULL(db, "open");
    ASSERT(check_invariants(db, "open"), "invariants at open");
    ASSERT_EQ(utinydb_is_dirty(db), 0, "clean at open");

    UCollection *a = utinydb_collection(db, "alpha");
    UCollection *b = utinydb_collection(db, "beta");
    ASSERT(check_invariants(db, "create collections"), "invariants create");

    for (int i = 0; i < 20; i++) {
        UDoc *d = udoc_new();
        udoc_set_int(d, "i", i);
        ucol_insert(a, d);
        udoc_free(d);
        if (i % 3 == 0) {
            UDoc *e = udoc_new();
            udoc_set_int(e, "i", i);
            ucol_insert(b, e);
            udoc_free(e);
        }
        ASSERT(check_invariants(db, "insert loop"), "invariants insert");
    }

    /* update / delete */
    UDoc *q = udoc_new();
    udoc_set_int(q, "i", 5);
    UDoc *up = udoc_new();
    udoc_set_str(up, "tag", "x");
    ASSERT(ucol_update(a, q, up) >= 0, "update");
    ASSERT(check_invariants(db, "update"), "invariants update");
    udoc_free(up);

    ucol_delete(a, q);
    ASSERT(check_invariants(db, "delete"), "invariants delete");
    udoc_free(q);

    /* reload keeps invariants (ids unique on disk) */
    ASSERT_EQ(utinydb_save(db), 1, "save");
    ASSERT_EQ(utinydb_reload(db), 1, "reload");
    ASSERT(check_invariants(db, "reload"), "invariants reload");
    ASSERT_EQ(utinydb_is_dirty(db), 0, "clean after reload");

    /* next_id continuity: insert after reload keeps ids unique */
    UDoc *d = udoc_new();
    udoc_set_int(d, "i", 99);
    UDoc *ins = ucol_insert(utinydb_get_collection(db, "alpha"), d);
    udoc_free(d);
    ASSERT(udoc_id(ins) > 20, "id after reload > old max");
    ASSERT(check_invariants(db, "post-reload insert"), "invariants reinsert");

    /* drop keeps invariants */
    ASSERT_EQ(utinydb_drop(db, "beta"), 1, "drop");
    ASSERT(check_invariants(db, "drop"), "invariants drop");

    utinydb_close(db);
    remove(p);
}

/* Simple deterministic PRNG (xorshift32) for reproducible fuzzing. */
static unsigned fuzz_state = 0x12345678u;
static unsigned fuzz_next(void)
{
    unsigned x = fuzz_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    fuzz_state = x;
    return x;
}

static void test_parser_mutation_fuzz(void)
{
    /* Start from a valid file, randomly flip bytes, feed to open +
     * validate: must never crash (ASan/UBSan prove no UB), and must
     * always return a typed outcome. */
    const char *src_path = "/tmp/utinydb_fuzz_src.json";
    const char *mut_path = "/tmp/utinydb_fuzz_mut.json";
    remove(src_path); remove(mut_path);

    UTinyDB *db = utinydb_open(src_path);
    ASSERT_NOT_NULL(db, "fuzz source open");
    UCollection *c = utinydb_collection(db, "users");
    for (int i = 0; i < 5; i++) {
        UDoc *d = udoc_new();
        udoc_set_str(d, "name", "someone");
        udoc_set_int(d, "age", 20 + i);
        udoc_set_bool(d, "ok", i & 1);
        udoc_set_null(d, "x");
        ucol_insert(c, d);
        udoc_free(d);
    }
    ASSERT_EQ(utinydb_save(db), 1, "fuzz source save");
    utinydb_close(db);

    char *original = uio_read(src_path);
    ASSERT_NOT_NULL(original, "read source");
    if (!original) return;
    size_t len = strlen(original);

    int accepted = 0, rejected = 0;
    for (int iter = 0; iter < 300; iter++) {
        char *mut = (char *)malloc(len + 1);
        memcpy(mut, original, len + 1);
        int mutations = 1 + (int)(fuzz_next() % 4);
        for (int m = 0; m < mutations; m++) {
            size_t pos = fuzz_next() % len;
            mut[pos] = (char)(fuzz_next() & 0x7F);   /* printable-ish byte */
        }
        FILE *f = fopen(mut_path, "wb");
        if (f) { fwrite(mut, 1, len, f); fclose(f); }
        free(mut);

        UTinyDB *m = utinydb_open(mut_path);
        UTinyDBErr e = utinydb_validate_file(mut_path);
        if (m) {
            accepted++;
            utinydb_close(m);
            ASSERT(e == UTINYDB_OK, "accepted file validates OK");
        } else {
            rejected++;
            ASSERT(e != UTINYDB_OK, "rejected file has an error code");
        }
    }
    /* sanity: the fuzzer actually produced both outcomes */
    ASSERT(rejected > 0, "some mutations rejected");
    ASSERT(accepted > 0, "some mutations survived (benign flips)");
    free(original);
    remove(src_path); remove(mut_path);
}
