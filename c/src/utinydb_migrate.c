/* Migrations (python db.migrate / @UTinyDB.migration parity).
 *
 * The instance carries its format version (db->version, written as
 * _meta.version on save). A migration step upgrades the LIVE data
 * (collections/documents — the C shape of python's fn(data) on the
 * raw tables) and bumps the version.
 *
 * The registry is process-global like python's class-level
 * UTinyDB._migrations; utdb__max_supported_version() exposes the
 * highest registered target so a file migrated in this process can
 * still be opened here (python V2DB.FORMAT_VERSION = 2 analogue —
 * a fresh process without the registration rejects it as "newer",
 * exactly like a fresh python UTinyDB). */

#include "utinydb_internal.h"

#include <string.h>

typedef struct {
    int        from_v;
    int        to_v;
    UtMigrateFn fn;
    void      *ud;
} UtMigStep;

#define UTMIG_MAX_STEPS 32

static UtMigStep utg_steps[UTMIG_MAX_STEPS];
static size_t    utg_count = 0;

int utdb__max_supported_version(void)
{
    int max_v = UTINYDB_FORMAT_VERSION;
    for (size_t i = 0; i < utg_count; i++) {
        if (utg_steps[i].to_v > max_v) {
            max_v = utg_steps[i].to_v;
        }
    }
    return max_v;
}

int utinydb_format_version(const UTinyDB *db)
{
    return db ? db->version : 0;
}

int utinydb_register_migration(int from_v, int to_v,
                               UtMigrateFn fn, void *ud)
{
    if (!fn || from_v < 1 || to_v <= from_v) {
        return -1;
    }
    for (size_t i = 0; i < utg_count; i++) {
        if (utg_steps[i].from_v == from_v) {
            utg_steps[i].to_v = to_v;    /* replace (python dict) */
            utg_steps[i].fn = fn;
            utg_steps[i].ud = ud;
            return 0;
        }
    }
    if (utg_count >= UTMIG_MAX_STEPS) {
        return -1;
    }
    utg_steps[utg_count].from_v = from_v;
    utg_steps[utg_count].to_v = to_v;
    utg_steps[utg_count].fn = fn;
    utg_steps[utg_count].ud = ud;
    utg_count++;
    return 0;
}

void utinydb_clear_migrations(void)
{
    utg_count = 0;
    memset(utg_steps, 0, sizeof utg_steps);
}

/* Find the step starting at from_v (NULL when absent). */
static const UtMigStep *mig_find(int from_v)
{
    for (size_t i = 0; i < utg_count; i++) {
        if (utg_steps[i].from_v == from_v) {
            return &utg_steps[i];
        }
    }
    return NULL;
}

int utinydb_migrate(UTinyDB *db, int target, UtMigrateFn fn, void *ud)
{
    if (!db) {
        return -1;
    }
    utdb__lock(db);
    int current = db->version;
    if (target < current) {
        db->last_error = UTINYDB_ERR_VERSION;
        utdb__unlock(db);
        return -1;
    }
    if (target == current) {
        utdb__unlock(db);
        return current;
    }

    if (fn) {
        /* one-shot: fn runs once, version = target (python
         * migrate(target, fn)) */
        if (fn(db, ud) != 0) {
            db->last_error = UTINYDB_ERR_VERSION;
            utdb__unlock(db);
            return -1;
        }
        db->version = target;
        db->dirty = 1;                  /* persisted on save/close */
        utdb__unlock(db);
        return target;
    }

    /* chain: registered steps in order until target (python
     * @UTinyDB.migration walk) */
    while (current < target) {
        const UtMigStep *step = mig_find(current);
        if (!step) {
            db->last_error = UTINYDB_ERR_VERSION;
            utdb__unlock(db);
            return -1;
        }
        if (step->to_v <= current || step->to_v > target) {
            db->last_error = UTINYDB_ERR_VERSION;
            utdb__unlock(db);
            return -1;
        }
        if (step->fn(db, step->ud) != 0) {
            db->last_error = UTINYDB_ERR_VERSION;
            utdb__unlock(db);
            return -1;
        }
        current = step->to_v;
        db->version = current;
        db->dirty = 1;
    }
    utdb__unlock(db);
    return current;
}

/* auto_migrate on open: walk the registered chain as far as it
 * goes (python auto_migrate=True with FORMAT_VERSION = chain end;
 * no registrations = no-op). */
int utdb__auto_migrate(UTinyDB *db)
{
    if (!db) {
        return 0;
    }
    for (;;) {
        const UtMigStep *step = mig_find(db->version);
        if (!step) {
            return 1;                   /* chain end reached */
        }
        if (utinydb_migrate(db, step->to_v, NULL, NULL) < 0) {
            return 0;
        }
    }
}
