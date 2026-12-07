#include "utest.h"
#include "utinydb.h"
#include "utinydb_internal.h"   /* white-box: internal invariants */

/* Include all test files (single compilation unit) */
#include "test_doc.c"
#include "test_crud.c"
#include "test_aggregation.c"
#include "test_persistence.c"
#include "test_errors.c"
#include "test_api.c"
#include "test_query.c"
#include "test_batch.c"
#include "test_validate.c"
#include "test_invariants.c"
#include "test_alloc.c"
#include "test_csv.c"

int main(void)
{
    printf("UTinyDB — Full Test Suite\n");
    printf("========================================\n");

    /* UDoc */
    printf("\n--- UDoc ---\n");
    TEST(test_doc_types);
    TEST(test_doc_has);
    TEST(test_doc_clone);
    TEST(test_doc_remove_field);
    TEST(test_doc_overwrite);
    TEST(test_doc_default_values);

    /* CRUD */
    printf("\n--- CRUD ---\n");
    TEST(test_insert_simple);
    TEST(test_insert_auto_id);
    TEST(test_insert_many);
    TEST(test_find_all);
    TEST(test_find_by_field);
    TEST(test_find_one);
    TEST(test_get_by_id);
    TEST(test_update);
    TEST(test_update_by_id);
    TEST(test_delete);
    TEST(test_delete_by_id);
    TEST(test_clear);
    TEST(test_drop);

    /* Aggregations */
    printf("\n--- Aggregations ---\n");
    TEST(test_count);
    TEST(test_exists);
    TEST(test_min_max);
    TEST(test_avg);
    TEST(test_sum);

    /* Persistence */
    printf("\n--- Persistence ---\n");
    TEST(test_save_and_reload);
    TEST(test_auto_save);
    TEST(test_export);
    TEST(test_reload);
    TEST(test_in_memory);
    TEST(test_json_special_chars);
    TEST(test_null_values);

    /* Errors / format / _id policy (transversal) */
    printf("\n--- Errors & Format ---\n");
    TEST(test_strerror);
    TEST(test_save_returns_status);
    TEST(test_save_is_atomic_no_tmp_left);
    TEST(test_reload_returns_status);
    TEST(test_drop_reports_existence);
    TEST(test_open_invalid_json_returns_null);
    TEST(test_open_newer_version_returns_null);
    TEST(test_open_duplicate_id_returns_null);
    TEST(test_open_bad_id_returns_null);
    TEST(test_missing_id_repaired_on_load);
    TEST(test_meta_written_and_skipped);
    TEST(test_meta_reserved_name);
    TEST(test_insert_ignores_user_id);
    TEST(test_update_cannot_change_id);
    TEST(test_cross_language_meta_file);

    /* New API surface */
    printf("\n--- API ---\n");
    TEST(test_version_and_strerror);
    TEST(test_setters_return_codes);
    TEST(test_strn_and_str_len);
    TEST(test_try_getters);
    TEST(test_getters_with_default);
    TEST(test_contains_rename_clear_reserve);
    TEST(test_field_iteration);
    TEST(test_equals_and_matches);
    TEST(test_collection_accessors);
    TEST(test_collection_positional);
    TEST(test_update_delete_error_codes);
    TEST(test_insert_many_prealloc_and_partial);
    TEST(test_aggregation_out_variants);
    TEST(test_validate_file);
    TEST(test_save_as_switches_path);
    TEST(test_close_returns_save_status);
    TEST(test_path_and_memory);

    /* Query engine */
    printf("\n--- Query ---\n");
    TEST(test_query_operators);
    TEST(test_query_dnf_groups);
    TEST(test_find_where_and_count_where);
    TEST(test_delete_where_and_update_where);
    TEST(test_query_with_legacy_udoc);
    TEST(test_query_sort_limit_offset);
    TEST(test_query_projection);
    TEST(test_uresult_safety);
    TEST(test_find_clone_ownership);
    TEST(test_nested_values_roundtrip);
    TEST(test_uval_lifecycle);

    /* Auto-save / batch / backup / read-only */
    printf("\n--- Batch & Persistence Options ---\n");
    TEST(test_auto_save_off);
    TEST(test_auto_save_on);
    TEST(test_insert_many_single_save);
    TEST(test_batch_defers_save);
    TEST(test_batch_nested);
    TEST(test_batch_error_keeps_state);
    TEST(test_backup_on_save);
    TEST(test_read_only);
    TEST(test_reload_invalidates_and_resets);
    TEST(test_pretty_vs_compact);

    /* Parser hardening */
    printf("\n--- Parser Hardening ---\n");
    TEST(test_strict_json_rejects);
    TEST(test_accepts_valid_edge_cases);
    TEST(test_string_escapes_and_unicode);
    TEST(test_depth_limit);
    TEST(test_malformed_corpus);
    TEST(test_malformed_corpus_validate_agrees);
    TEST(test_regression_fixtures);
    TEST(test_permission_denied);

    /* Invariants + fuzz */
    printf("\n--- Invariants & Fuzz ---\n");
    TEST(test_invariants_through_lifecycle);
    TEST(test_parser_mutation_fuzz);

    /* Allocator / OOM failure model */
    printf("\n--- Allocator ---\n");
    TEST(test_allocator_hooks_are_used);
    TEST(test_oom_failure_model);

    /* CSV (RFC 4180) */
    printf("\n--- CSV ---\n");
    TEST(test_csv_export_crlf_minimal);
    TEST(test_csv_export_bom_header_escape);
    TEST(test_csv_import_inference);
    TEST(test_csv_import_quoted_always_string);
    TEST(test_csv_import_ragged_atomic);
    TEST(test_csv_import_errors);
    TEST(test_csv_import_id_policy);
    TEST(test_csv_fixture_no_final_crlf);
    TEST(test_csv_fixture_ragged);
    TEST(test_csv_fixture_bom_semicolon);
    TEST(test_csv_fixture_injection_rfc4180);
    TEST(test_csv_write_matches_reader);

    TEST_REPORT();
    return TEST_EXIT_CODE();
}
