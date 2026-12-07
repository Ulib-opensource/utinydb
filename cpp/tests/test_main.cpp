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

    TEST_REPORT();
    return TEST_EXIT_CODE();
}
