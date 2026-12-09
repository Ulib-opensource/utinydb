<?php
declare(strict_types=1);

/**
 * UTinyDB (PHP) — full test suite runner.
 *
 * Run: `make test` from php/ (builds nothing — pure PHP — then runs
 * this file). Exit code 0 = all green.
 */

require __DIR__ . '/lib.php';
require dirname(__DIR__) . '/src/autoload.php';

// scratch dir for persistence tests
$tmpDir = dirname(__DIR__) . '/build/tmp';
if (!is_dir($tmpDir)) {
    mkdir($tmpDir, 0777, true);
}

require __DIR__ . '/test_doc.php';
require __DIR__ . '/test_crud.php';
require __DIR__ . '/test_api.php';
require __DIR__ . '/test_aggregation.php';
require __DIR__ . '/test_persistence.php';
require __DIR__ . '/test_format.php';
require __DIR__ . '/test_csv.php';
require __DIR__ . '/test_agg.php';
require __DIR__ . '/test_nested.php';
require __DIR__ . '/test_ops.php';
require __DIR__ . '/test_jsonl.php';
require __DIR__ . '/test_hooks.php';
require __DIR__ . '/test_cache.php';
require __DIR__ . '/test_schema.php';
require __DIR__ . '/test_index.php';
require __DIR__ . '/test_tx.php';
require __DIR__ . '/test_migrate.php';
require __DIR__ . '/test_storage.php';
require __DIR__ . '/test_codecs.php';

echo "UTinyDB (PHP) — Full Test Suite\n";
echo "========================================\n";

section('Doc');
run_test('test_doc_types', 'test_doc_types');
run_test('test_doc_has', 'test_doc_has');
run_test('test_doc_copy', 'test_doc_copy');
run_test('test_doc_remove_field', 'test_doc_remove_field');
run_test('test_doc_overwrite', 'test_doc_overwrite');
run_test('test_doc_defaults', 'test_doc_defaults');
run_test('test_doc_try_get', 'test_doc_try_get');
run_test('test_doc_fields_copy', 'test_doc_fields_copy');

section('CRUD');
run_test('test_insert_simple', 'test_insert_simple');
run_test('test_insert_auto_id', 'test_insert_auto_id');
run_test('test_insert_many', 'test_insert_many');
run_test('test_find_all', 'test_find_all');
run_test('test_find_by_field', 'test_find_by_field');
run_test('test_find_one', 'test_find_one');
run_test('test_get_by_id', 'test_get_by_id');
run_test('test_update', 'test_update');
run_test('test_update_by_id', 'test_update_by_id');
run_test('test_delete', 'test_delete');
run_test('test_delete_by_id', 'test_delete_by_id');
run_test('test_clear', 'test_clear');
run_test('test_drop', 'test_drop');
run_test('test_comparators', 'test_comparators');
run_test('test_find_options', 'test_find_options');

section('API');
run_test('test_valid_collection_names', 'test_valid_collection_names');
run_test('test_collection_access', 'test_collection_access');
run_test('test_bool_status', 'test_bool_status');
run_test('test_id_immutable', 'test_id_immutable');
run_test('test_exists_id', 'test_exists_id');
run_test('test_mutation_handles', 'test_mutation_handles');
run_test('test_auto_save_toggles', 'test_auto_save_toggles');

section('Aggregations');
run_test('test_count', 'test_count');
run_test('test_exists', 'test_exists');
run_test('test_min_max', 'test_min_max');
run_test('test_avg', 'test_avg');
run_test('test_sum', 'test_sum');

section('Persistence');
run_test('test_save_and_reload', 'test_save_and_reload');
run_test('test_auto_save', 'test_auto_save');
run_test('test_export', 'test_export');
run_test('test_reload', 'test_reload');
run_test('test_in_memory', 'test_in_memory');
run_test('test_json_special_chars', 'test_json_special_chars');
run_test('test_null_values', 'test_null_values');
run_test('test_save_reload_status', 'test_save_reload_status');
run_test('test_open_unusable_path', 'test_open_unusable_path');
run_test('test_read_only', 'test_read_only');
run_test('test_backup', 'test_backup');
run_test('test_batch_single_save', 'test_batch_single_save');
run_test('test_auto_save_off_close_flush', 'test_auto_save_off_close_flush');
run_test('test_compact', 'test_compact');
run_test('test_save_errors', 'test_save_errors');

section('Format & Errors');
run_test('test_atomic_no_tmp_left', 'test_atomic_no_tmp_left');
run_test('test_meta_not_a_collection', 'test_meta_not_a_collection');
run_test('test_newer_version_rejected', 'test_newer_version_rejected');
run_test('test_duplicate_id_rejected', 'test_duplicate_id_rejected');
run_test('test_bad_id_rejected', 'test_bad_id_rejected');
run_test('test_missing_id_repaired', 'test_missing_id_repaired');
run_test('test_reserved_name_throws', 'test_reserved_name_throws');
run_test('test_insert_ignores_user_id', 'test_insert_ignores_user_id');
run_test('test_update_cannot_change_id', 'test_update_cannot_change_id');
run_test('test_cross_language_fixtures', 'test_cross_language_fixtures');
run_test('test_write_format_roundtrip', 'test_write_format_roundtrip');


section('CSV');
run_test('test_csv_export_crlf_minimal', 'test_csv_export_crlf_minimal');
run_test('test_csv_export_bom_header_escape', 'test_csv_export_bom_header_escape');
run_test('test_csv_import_inference', 'test_csv_import_inference');
run_test('test_csv_import_quoted_always_string', 'test_csv_import_quoted_always_string');
run_test('test_csv_import_ragged_atomic', 'test_csv_import_ragged_atomic');
run_test('test_csv_import_errors', 'test_csv_import_errors');
run_test('test_csv_import_id_policy', 'test_csv_import_id_policy');
run_test('test_csv_fixture_no_final_crlf', 'test_csv_fixture_no_final_crlf');
run_test('test_csv_fixture_ragged', 'test_csv_fixture_ragged');
run_test('test_csv_fixture_bom_semicolon', 'test_csv_fixture_bom_semicolon');
run_test('test_csv_fixture_injection_rfc4180', 'test_csv_fixture_injection_rfc4180');
run_test('test_csv_write_matches_reader', 'test_csv_write_matches_reader');

$failures = 
section('Aggregates & aliases');
run_test('test_upsert', 'test_agg_upsert');
run_test('test_distinct', 'test_agg_distinct');
run_test('test_group_by', 'test_agg_group_by');
run_test('test_aliases', 'test_agg_aliases');


section('Nested values');
run_test('test_nested_parse', 'test_nested_parse');
run_test('test_nested_roundtrip', 'test_nested_roundtrip');
run_test('test_nested_query', 'test_nested_query');
run_test('test_nested_copy', 'test_nested_copy');
run_test('test_nested_csv', 'test_nested_csv');


section('Atomic ops');
run_test('test_ops_increment_decrement', 'test_ops_increment_decrement');
run_test('test_ops_set_unset', 'test_ops_set_unset');
run_test('test_ops_push_pull_add', 'test_ops_push_pull_add');
run_test('test_ops_min_max_toggle', 'test_ops_min_max_toggle');
run_test('test_ops_timestamp_rename_remove', 'test_ops_timestamp_rename_remove');
run_test('test_ops_id_immutable', 'test_ops_id_immutable');
run_test('test_ops_update_by_id', 'test_ops_update_by_id');

section('JSONL + import');
run_test('test_jsonl_roundtrip', 'test_jsonl_roundtrip');
run_test('test_jsonl_modes', 'test_jsonl_modes');
run_test('test_jsonl_errors', 'test_jsonl_errors');
run_test('test_jsonl_preserve_id', 'test_jsonl_preserve_id');
run_test('test_import_from', 'test_import_from');

section('Hooks');
run_test('test_hooks_before_insert', 'test_hooks_before_insert');
run_test('test_hooks_after_insert', 'test_hooks_after_insert');
run_test('test_hooks_before_update', 'test_hooks_before_update');
run_test('test_hooks_reject_insert', 'test_hooks_reject_insert');
run_test('test_hooks_reject_update', 'test_hooks_reject_update');
run_test('test_hooks_replace_payload', 'test_hooks_replace_payload');
run_test('test_hooks_delete', 'test_hooks_delete');
run_test('test_hooks_ops', 'test_hooks_ops');
run_test('test_hooks_order', 'test_hooks_order');
run_test('test_hooks_by_id_paths', 'test_hooks_by_id_paths');

section('Query cache');
run_test('test_cache_hit', 'test_cache_hit');
run_test('test_invalidation_cache', 'test_invalidation_cache');
run_test('test_invalidation_scoped_cache', 'test_invalidation_scoped_cache');
run_test('test_disable_enable_cache', 'test_disable_enable_cache');
run_test('test_size_bound_cache', 'test_size_bound_cache');
run_test('test_options_part_of_key_cache', 'test_options_part_of_key_cache');
run_test('test_find_all_not_cached_cache', 'test_find_all_not_cached_cache');
run_test('test_clear_and_drop_cache', 'test_clear_and_drop_cache');

section('Schema + foreign keys');
run_test('test_schema_required', 'test_schema_required');
run_test('test_schema_type', 'test_schema_type');
run_test('test_schema_bool_not_accepted_for_int', 'test_schema_bool_not_accepted_for_int');
run_test('test_schema_int_accepted_for_float_field', 'test_schema_int_accepted_for_float_field');
run_test('test_schema_allowed_values', 'test_schema_allowed_values');
run_test('test_schema_default_applied_on_insert', 'test_schema_default_applied_on_insert');
run_test('test_schema_default_not_applied_on_update', 'test_schema_default_not_applied_on_update');
run_test('test_schema_check_function', 'test_schema_check_function');
run_test('test_schema_validation_on_update', 'test_schema_validation_on_update');
run_test('test_schema_failed_update_leaves_doc_intact', 'test_schema_failed_update_leaves_doc_intact');
run_test('test_schema_is_session_level', 'test_schema_is_session_level');
run_test('test_schema_bad_default_rejected', 'test_schema_bad_default_rejected');
run_test('test_schema_fk_ok', 'test_schema_fk_ok');
run_test('test_schema_fk_missing_ref', 'test_schema_fk_missing_ref');
run_test('test_schema_fk_none_allowed', 'test_schema_fk_none_allowed');
run_test('test_schema_fk_default_refs_id', 'test_schema_fk_default_refs_id');
run_test('test_schema_fk_validated_on_update', 'test_schema_fk_validated_on_update');

section('Indexes');
run_test('test_create_index', 'test_create_index');
run_test('test_index_find', 'test_index_find');
run_test('test_unique_index', 'test_unique_index');
run_test('test_drop_index', 'test_drop_index');
run_test('test_composite_index', 'test_composite_index');
run_test('test_index_same_results', 'test_index_same_results');
run_test('test_unique_is_constraint_error', 'test_unique_is_constraint_error');
run_test('test_unique_index_on_existing_data', 'test_unique_index_on_existing_data');
run_test('test_unique_survives_reload', 'test_unique_survives_reload');
run_test('test_manual_unique_violation_detected_on_reload', 'test_manual_unique_violation_detected_on_reload');
run_test('test_index_on_nested_field', 'test_index_on_nested_field');
run_test('test_export_includes_meta', 'test_export_includes_meta');
run_test('test_import_merge_keeps_local', 'test_import_merge_keeps_local');

section('Transactions');
run_test('test_tx_nested_shares_outer_commit', 'test_tx_nested_shares_outer_commit');
run_test('test_tx_nested_rollback_discards_everything', 'test_tx_nested_rollback_discards_everything');
run_test('test_tx_nested_handle_writes_to_outer', 'test_tx_nested_handle_writes_to_outer');
run_test('test_tx_commit_failure_restores_state', 'test_tx_commit_failure_restores_state');
run_test('test_tx_double_commit_rejected', 'test_tx_double_commit_rejected');
run_test('test_tx_commit_after_rollback_rejected', 'test_tx_commit_after_rollback_rejected');
run_test('test_tx_commit_is_saved', 'test_tx_commit_is_saved');
run_test('test_tx_rollback_keeps_file_unchanged', 'test_tx_rollback_keeps_file_unchanged');
run_test('test_tx_scope_helper', 'test_tx_scope_helper');

section('Migrations');
run_test('test_mig_version_property', 'test_mig_version_property');
run_test('test_mig_one_shot', 'test_mig_one_shot');
run_test('test_mig_registered_chain', 'test_mig_registered_chain');
run_test('test_mig_downwards_rejected', 'test_mig_downwards_rejected');
run_test('test_mig_missing_link', 'test_mig_missing_link');
run_test('test_mig_auto_on_open', 'test_mig_auto_on_open');
run_test('test_mig_persists_version', 'test_mig_persists_version');

section('Storage');
run_test('test_st_memory_size', 'test_st_memory_size');
run_test('test_st_json_pretty_off', 'test_st_json_pretty_off');
run_test('test_st_file_lock_exclusive', 'test_st_file_lock_exclusive');
run_test('test_st_no_lock_by_default', 'test_st_no_lock_by_default');
run_test('test_st_lock_released_on_close', 'test_st_lock_released_on_close');
run_test('test_st_external_false_after_save', 'test_st_external_false_after_save');
run_test('test_st_external_detects_and_reload', 'test_st_external_detects_and_reload');

section('Codecs & storage');
run_test('test_cc_compression_roundtrip', 'test_cc_compression_roundtrip');
run_test('test_cc_compression_reads_plain', 'test_cc_compression_reads_plain');
run_test('test_cc_encryption_roundtrip', 'test_cc_encryption_roundtrip');
run_test('test_cc_encryption_requires_passphrase', 'test_cc_encryption_requires_passphrase');
run_test('test_cc_codec_requires_file_storage', 'test_cc_codec_requires_file_storage');
run_test('test_cc_custom_backend', 'test_cc_custom_backend');
run_test('test_cc_cache_write_through', 'test_cc_cache_write_through');
run_test('test_cc_cache_invalidate_reread', 'test_cc_cache_invalidate_reread');
run_test('test_cc_cache_unbound_raises', 'test_cc_cache_unbound_raises');

summary();
exit($failures === 0 ? 0 : 1);
