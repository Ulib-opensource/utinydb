/*
 * demo.c — UTinyDB usage example
 */

#include "utinydb.h"

int main(void)
{
    uprintf("%s", "=== UTinyDB Demo ===\n\n");

    /* Open database */
    UTinyDB *db = utinydb_open("demo.json");
    UCollection *users = utinydb_collection(db, "users");
    UCollection *posts = utinydb_collection(db, "posts");

    /* Clear for fresh demo */
    ucol_clear(users);
    ucol_clear(posts);

    /* Insert users */
    UDoc *d = udoc_new();
    udoc_set_str(d, "name", "Alice");
    udoc_set_int(d, "age", 25);
    udoc_set_str(d, "role", "admin");
    ucol_insert(users, d);
    udoc_free(d);

    d = udoc_new();
    udoc_set_str(d, "name", "Bob");
    udoc_set_int(d, "age", 30);
    udoc_set_str(d, "role", "user");
    ucol_insert(users, d);
    udoc_free(d);

    d = udoc_new();
    udoc_set_str(d, "name", "Charlie");
    udoc_set_int(d, "age", 22);
    udoc_set_str(d, "role", "user");
    ucol_insert(users, d);
    udoc_free(d);

    /* Insert posts */
    d = udoc_new();
    udoc_set_str(d, "title", "Hello World");
    udoc_set_int(d, "author_id", 1);
    ucol_insert(posts, d);
    udoc_free(d);

    d = udoc_new();
    udoc_set_str(d, "title", "C Programming");
    udoc_set_int(d, "author_id", 2);
    ucol_insert(posts, d);
    udoc_free(d);

    /* Find all users */
    uprintf("All users (%zu):\n", ucol_count(users));
    UVec *all = ucol_find_all(users);
    ucol_foreach(all, doc) {
        uprintf("  [%d] %s, age %lld, role: %s\n",
                udoc_id(doc),
                udoc_get_str(doc, "name"),
                udoc_get_int(doc, "age"),
                udoc_get_str(doc, "role"));
    }
    uvec_free(all);

    /* Find admins */
    UDoc *q = udoc_new();
    udoc_set_str(q, "role", "admin");
    UVec *admins = ucol_find(users, q);
    uprintf("\nAdmins (%d):\n", uvec_size(admins));
    ucol_foreach(admins, doc) {
        uprintf("  %s\n", udoc_get_str(doc, "name"));
    }
    uvec_free(admins);
    udoc_free(q);

    /* Update */
    UDoc *upd_q = udoc_new();
    udoc_set_str(upd_q, "name", "Alice");
    UDoc *upd_data = udoc_new();
    udoc_set_int(upd_data, "age", 26);
    ucol_update(users, upd_q, upd_data);
    udoc_free(upd_q);
    udoc_free(upd_data);

    UDoc *alice = ucol_get(users, 1);
    uprintf("\nAlice after update: age = %lld\n", udoc_get_int(alice, "age"));

    /* Aggregations */
    uprintf("%s", "\nAggregations:\n");
    uprintf("  count:   %zu\n", ucol_count(users));
    uprintf("  min age: %lld\n", ucol_min_int(users, "age"));
    uprintf("  max age: %lld\n", ucol_max_int(users, "age"));
    uprintf("  avg age: %.1f\n", ucol_avg(users, "age"));

    /* Delete */
    ucol_delete_by_id(users, 3);
    uprintf("\nAfter deleting Charlie: %zu users\n", ucol_count(users));

    uprintf("%s", "\nFile saved to demo.json\n");
    utinydb_close(db);

    /* Clean up demo file */
    uio_remove_file("demo.json");
    return 0;
}
