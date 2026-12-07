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

$failures = summary();
exit($failures === 0 ? 0 : 1);
