#include "utest.h"
#include "utinydb.hpp"

/* Include all test files (single compilation unit) */
#include "test_doc.cpp"
#include "test_crud.cpp"
#include "test_api.cpp"
#include "test_aggregation.cpp"
#include "test_persistence.cpp"
#include "test_format.cpp"
#include "test_csv.cpp"
#include "test_agg.cpp"
#include "test_ops.cpp"
#include "test_jsonl.cpp"
#include "test_hooks.cpp"
#include "test_cache.cpp"
#include "test_nested.cpp"
#include "test_schema.cpp"
#include "test_index.cpp"
#include "test_tx.cpp"
#include "test_migrate.cpp"
#include "test_storage.cpp"
#include "test_codecs.cpp"

int main(void)
{
    using namespace prism;

    println("UTinyDB (C++) — Full Test Suite");
    println("========================================");

    /* Doc */
    println("\n--- Doc ---");
    TEST(test_doc_types);
    TEST(test_doc_has);
    TEST(test_doc_clone);
    TEST(test_doc_remove_field);
    TEST(test_doc_overwrite);
    TEST(test_doc_default_values);

    /* CRUD */
    println("\n--- CRUD ---");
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
    TEST(test_comparators);
    TEST(test_find_options);

    /* API / error policy (transversal) */
    println("\n--- API ---");
    TEST(test_valid_collection_names);
    TEST(test_const_collection_api);
    TEST(test_bool_status);
    TEST(test_try_get);
    TEST(test_id_immutable);
    TEST(test_exists_id);

    /* Aggregations */
    println("\n--- Aggregations ---");
    TEST(test_count);
    TEST(test_exists);
    TEST(test_min_max);
    TEST(test_avg);
    TEST(test_sum);

    /* Persistence */
    println("\n--- Persistence ---");
    TEST(test_save_and_reload);
    TEST(test_auto_save);
    TEST(test_export);
    TEST(test_reload);
    TEST(test_in_memory);
    TEST(test_json_special_chars);
    TEST(test_null_values);
    TEST(test_save_reload_status);
    TEST(test_open_unusable_path);
    TEST(test_read_only);
    TEST(test_backup);
    TEST(test_batch_single_save);
    TEST(test_auto_save_off_dtor_flush);
    TEST(test_compact);
    TEST(test_save_errors);

    /* Format / errors / _id policy (transversal) */
    println("\n--- Format & Errors ---");
    TEST(test_save_is_atomic_no_tmp_left);
    TEST(test_meta_not_a_collection);
    TEST(test_newer_version_rejected);
    TEST(test_duplicate_id_rejected);
    TEST(test_bad_id_rejected);
    TEST(test_missing_id_repaired);
    TEST(test_meta_reserved_name_throws);
    TEST(test_insert_ignores_user_id);
    TEST(test_update_cannot_change_id);
    TEST(test_cross_language_meta_file);
    TEST(test_export_atomic_and_reloadable);


    /* CSV (RFC 4180) */
    println("\n--- CSV ---\n");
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


    /* Aggregates & aliases */
    TEST(test_upsert);
    TEST(test_distinct);
    TEST(test_group_by);
    TEST(test_aliases);


    /* Nested values */
    TEST(test_nested_parse);
    TEST(test_nested_roundtrip);
    TEST(test_nested_query);
    TEST(test_nested_copy);
    TEST(test_nested_csv);


    /* Atomic operations */
    TEST(test_ops_increment_decrement);
    TEST(test_ops_set_unset);
    TEST(test_ops_push_pull_add);
    TEST(test_ops_min_max_toggle);
    TEST(test_ops_timestamp_rename_remove);
    TEST(test_ops_id_immutable);
    TEST(test_ops_update_by_id);

    /* JSONL + import */
    printf("\n--- JSONL ---\n");
    TEST(test_jsonl_roundtrip);
    TEST(test_jsonl_modes);
    TEST(test_jsonl_errors);
    TEST(test_jsonl_preserve_id);
    TEST(test_import_from);

    /* Hooks */
    printf("\n--- Hooks ---\n");
    TEST(test_hooks_before_insert);
    TEST(test_hooks_after_insert);
    TEST(test_hooks_before_update);
    TEST(test_hooks_reject_insert);
    TEST(test_hooks_reject_update);
    TEST(test_hooks_replace_payload);
    TEST(test_hooks_delete);
    TEST(test_hooks_ops);
    TEST(test_hooks_order);
    TEST(test_hooks_by_id_paths);

    /* Query cache */
    printf("\n--- Query cache ---\n");
    TEST(test_cache_hit);
    TEST(test_invalidation);
    TEST(test_invalidation_scoped);
    TEST(test_disable_enable);
    TEST(test_size_bound);
    TEST(test_options_part_of_key);
    TEST(test_find_all_not_cached);
    TEST(test_clear_and_drop);
    /* Schema + foreign keys */
    println("\n--- Schema ---");
    TEST(test_schema_required);
    TEST(test_schema_type);
    TEST(test_schema_bool_not_accepted_for_int);
    TEST(test_schema_int_accepted_for_double_field);
    TEST(test_schema_allowed_values);
    TEST(test_schema_default_applied_on_insert);
    TEST(test_schema_default_not_applied_on_update);
    TEST(test_schema_check_function);
    TEST(test_schema_validation_on_update);
    TEST(test_schema_failed_update_leaves_doc_intact);
    TEST(test_schema_is_session_level);
    TEST(test_schema_bad_default_rejected);
    TEST(test_schema_fk_ok);
    TEST(test_schema_fk_missing_ref);
    TEST(test_schema_fk_none_allowed);
    TEST(test_schema_fk_default_refs_id);
    TEST(test_schema_fk_validated_on_update);

    /* Indexes (F6) */
    println("\n--- Indexes ---");
    TEST(test_create_index);
    TEST(test_index_find);
    TEST(test_unique_index);
    TEST(test_drop_index);
    TEST(test_composite_index);
    TEST(test_index_same_results);
    TEST(test_unique_is_constraint_error);
    TEST(test_unique_index_on_existing_data);
    TEST(test_unique_survives_reload);
    TEST(test_manual_unique_violation_detected_on_reload);
    TEST(test_index_on_nested_field);
    TEST(test_export_includes_meta);
    TEST(test_import_merge_keeps_local);

    /* Transactions */
    printf("\n--- Transactions ---\n");
    TEST(test_tx_nested_shares_outer_commit);
    TEST(test_tx_nested_rollback_discards_everything);
    TEST(test_tx_nested_handle_writes_to_outer);
    TEST(test_tx_commit_failure_restores_state);
    TEST(test_tx_double_commit_rejected);
    TEST(test_tx_commit_after_rollback_rejected);
    TEST(test_tx_commit_is_saved);
    TEST(test_tx_rollback_keeps_file_unchanged);

    /* Migrations */
    printf("\n--- Migrations ---\n");
    TEST(test_mig_version_property);
    TEST(test_mig_one_shot);
    TEST(test_mig_registered_chain);
    TEST(test_mig_downwards_rejected);
    TEST(test_mig_missing_link);
    TEST(test_mig_auto_on_open);
    TEST(test_mig_persists_version);

    /* Storage observability + file lock */
    prism::println("\n--- Storage ---");
    TEST(test_st_memory_size);
    TEST(test_st_json_pretty_off);
    TEST(test_st_file_lock_exclusive);
    TEST(test_st_no_lock_by_default);
    TEST(test_st_lock_released_on_close);
    TEST(test_st_external_false_after_save);
    TEST(test_st_external_detects_and_reload);

    std::cout << "\n--- Codecs & storage ---" << std::endl;
    TEST(test_st_codec_compression_roundtrip);
    TEST(test_st_codec_compression_reads_plain);
    TEST(test_st_codec_encryption_roundtrip);
    TEST(test_st_codec_encryption_requires_passphrase);
    TEST(test_st_codec_requires_file_storage);
    TEST(test_st_custom_backend);
    TEST(test_st_cache_write_through);
    TEST(test_st_cache_invalidate_reread);
    TEST(test_st_cache_unbound_raises);

    TEST_REPORT();
    return TEST_EXIT_CODE();
}
