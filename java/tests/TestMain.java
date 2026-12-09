/**
 * UTinyDB (Java) — full test suite runner.
 *
 * Run: {@code make test} from java/ (builds the library + tests, then
 * runs this class). Exit code 0 = all green.
 */
public final class TestMain {

    private static void section(String title) {
        System.out.println("\n--- " + title + " ---");
    }

    public static void main(String[] args) {
        System.out.println("UTinyDB (Java) — Full Test Suite");
        System.out.println("========================================");

        section("Doc");
        UTest.run("testDocTypes", TestDoc::testDocTypes);
        UTest.run("testDocHas", TestDoc::testDocHas);
        UTest.run("testDocCopy", TestDoc::testDocCopy);
        UTest.run("testDocRemoveField", TestDoc::testDocRemoveField);
        UTest.run("testDocOverwrite", TestDoc::testDocOverwrite);
        UTest.run("testDocDefaults", TestDoc::testDocDefaults);
        UTest.run("testDocTryGet", TestDoc::testDocTryGet);
        UTest.run("testDocFieldsView", TestDoc::testDocFieldsView);

        section("CRUD");
        UTest.run("testInsertSimple", TestCrud::testInsertSimple);
        UTest.run("testInsertAutoId", TestCrud::testInsertAutoId);
        UTest.run("testInsertMany", TestCrud::testInsertMany);
        UTest.run("testFindAll", TestCrud::testFindAll);
        UTest.run("testFindByField", TestCrud::testFindByField);
        UTest.run("testFindOne", TestCrud::testFindOne);
        UTest.run("testGetById", TestCrud::testGetById);
        UTest.run("testUpdate", TestCrud::testUpdate);
        UTest.run("testUpdateById", TestCrud::testUpdateById);
        UTest.run("testDelete", TestCrud::testDelete);
        UTest.run("testDeleteById", TestCrud::testDeleteById);
        UTest.run("testClear", TestCrud::testClear);
        UTest.run("testDrop", TestCrud::testDrop);
        UTest.run("testComparators", TestCrud::testComparators);
        UTest.run("testFindOptions", TestCrud::testFindOptions);

        section("API");
        UTest.run("testValidCollectionNames", TestApi::testValidCollectionNames);
        UTest.run("testCollectionAccess", TestApi::testCollectionAccess);
        UTest.run("testBoolStatus", TestApi::testBoolStatus);
        UTest.run("testIdImmutable", TestApi::testIdImmutable);
        UTest.run("testExistsId", TestApi::testExistsId);
        UTest.run("testMutationHandles", TestApi::testMutationHandles);
        UTest.run("testAutoSaveToggles", TestApi::testAutoSaveToggles);

        section("Aggregations");
        UTest.run("testCount", TestAggregation::testCount);
        UTest.run("testExists", TestAggregation::testExists);
        UTest.run("testMinMax", TestAggregation::testMinMax);
        UTest.run("testAvg", TestAggregation::testAvg);
        UTest.run("testSum", TestAggregation::testSum);

        section("Persistence");
        UTest.run("testSaveAndReload", TestPersistence::testSaveAndReload);
        UTest.run("testAutoSave", TestPersistence::testAutoSave);
        UTest.run("testExport", TestPersistence::testExport);
        UTest.run("testReload", TestPersistence::testReload);
        UTest.run("testInMemory", TestPersistence::testInMemory);
        UTest.run("testJsonSpecialChars", TestPersistence::testJsonSpecialChars);
        UTest.run("testNullValues", TestPersistence::testNullValues);
        UTest.run("testSaveReloadStatus", TestPersistence::testSaveReloadStatus);
        UTest.run("testOpenUnusablePath", TestPersistence::testOpenUnusablePath);
        UTest.run("testReadOnly", TestPersistence::testReadOnly);
        UTest.run("testBackup", TestPersistence::testBackup);
        UTest.run("testBatchSingleSave", TestPersistence::testBatchSingleSave);
        UTest.run("testAutoSaveOffCloseFlush", TestPersistence::testAutoSaveOffCloseFlush);
        UTest.run("testCompact", TestPersistence::testCompact);
        UTest.run("testSaveErrors", TestPersistence::testSaveErrors);

        section("Format & Errors");
        UTest.run("testAtomicNoTmpLeft", TestFormat::testAtomicNoTmpLeft);
        UTest.run("testMetaNotACollection", TestFormat::testMetaNotACollection);
        UTest.run("testNewerVersionRejected", TestFormat::testNewerVersionRejected);
        UTest.run("testDuplicateIdRejected", TestFormat::testDuplicateIdRejected);
        UTest.run("testBadIdRejected", TestFormat::testBadIdRejected);
        UTest.run("testMissingIdRepaired", TestFormat::testMissingIdRepaired);
        UTest.run("testReservedNameThrows", TestFormat::testReservedNameThrows);
        UTest.run("testInsertIgnoresUserId", TestFormat::testInsertIgnoresUserId);
        UTest.run("testUpdateCannotChangeId", TestFormat::testUpdateCannotChangeId);
        UTest.run("testCrossLanguageFixtures", TestFormat::testCrossLanguageFixtures);
        UTest.run("testWriteFormatRoundtrip", TestFormat::testWriteFormatRoundtrip);

        /* CSV (RFC 4180) */
        UTest.run("testCsvExportCrlfMinimal", TestCsv::testCsvExportCrlfMinimal);
        UTest.run("testCsvExportBomHeaderEscape", TestCsv::testCsvExportBomHeaderEscape);
        UTest.run("testCsvImportInference", TestCsv::testCsvImportInference);
        UTest.run("testCsvImportQuotedAlwaysString", TestCsv::testCsvImportQuotedAlwaysString);
        UTest.run("testCsvImportRaggedAtomic", TestCsv::testCsvImportRaggedAtomic);
        UTest.run("testCsvImportErrors", TestCsv::testCsvImportErrors);
        UTest.run("testCsvImportIdPolicy", TestCsv::testCsvImportIdPolicy);
        UTest.run("testCsvFixtureNoFinalCrlf", TestCsv::testCsvFixtureNoFinalCrlf);
        UTest.run("testCsvFixtureRagged", TestCsv::testCsvFixtureRagged);
        UTest.run("testCsvFixtureBomSemicolon", TestCsv::testCsvFixtureBomSemicolon);
        UTest.run("testCsvFixtureInjectionRfc4180", TestCsv::testCsvFixtureInjectionRfc4180);
        UTest.run("testCsvWriteMatchesReader", TestCsv::testCsvWriteMatchesReader);

        UTest.run("testUpsert", TestAgg::testUpsert);
        UTest.run("testDistinct", TestAgg::testDistinct);
        UTest.run("testGroupBy", TestAgg::testGroupBy);
        UTest.run("testAliases", TestAgg::testAliases);

        UTest.run("testNestedParse", TestNested::testNestedParse);
        UTest.run("testNestedRoundtrip", TestNested::testNestedRoundtrip);
        UTest.run("testNestedQuery", TestNested::testNestedQuery);
        UTest.run("testNestedCopy", TestNested::testNestedCopy);
        UTest.run("testNestedCsv", TestNested::testNestedCsv);

        UTest.run("testOpsIncrementDecrement", TestOps::testOpsIncrementDecrement);
        UTest.run("testOpsSetUnset", TestOps::testOpsSetUnset);
        UTest.run("testOpsPushPullAdd", TestOps::testOpsPushPullAdd);
        UTest.run("testOpsMinMaxToggle", TestOps::testOpsMinMaxToggle);
        UTest.run("testOpsTimestampRenameRemove", TestOps::testOpsTimestampRenameRemove);
        UTest.run("testOpsIdImmutable", TestOps::testOpsIdImmutable);
        UTest.run("testOpsUpdateById", TestOps::testOpsUpdateById);

        section("JSONL + import");
        UTest.run("testJsonlRoundtrip", TestJsonl::testJsonlRoundtrip);
        UTest.run("testJsonlModes", TestJsonl::testJsonlModes);
        UTest.run("testJsonlErrors", TestJsonl::testJsonlErrors);
        UTest.run("testJsonlPreserveId", TestJsonl::testJsonlPreserveId);
        UTest.run("testImportFrom", TestJsonl::testImportFrom);

        section("Hooks");
        UTest.run("testHooksBeforeInsert", TestHooks::testHooksBeforeInsert);
        UTest.run("testHooksAfterInsert", TestHooks::testHooksAfterInsert);
        UTest.run("testHooksBeforeUpdate", TestHooks::testHooksBeforeUpdate);
        UTest.run("testHooksRejectInsert", TestHooks::testHooksRejectInsert);
        UTest.run("testHooksRejectUpdate", TestHooks::testHooksRejectUpdate);
        UTest.run("testHooksReplacePayload", TestHooks::testHooksReplacePayload);
        UTest.run("testHooksDelete", TestHooks::testHooksDelete);
        UTest.run("testHooksOps", TestHooks::testHooksOps);
        UTest.run("testHooksOrder", TestHooks::testHooksOrder);
        UTest.run("testHooksByIdPaths", TestHooks::testHooksByIdPaths);

        section("Query cache");
        /* Schema + foreign keys */
        UTest.run("testSchemaRequired", TestSchema::testRequired);
        UTest.run("testSchemaType", TestSchema::testType);
        UTest.run("testSchemaBoolNotInt", TestSchema::testBoolNotAcceptedForInt);
        UTest.run("testSchemaIntForDouble", TestSchema::testIntAcceptedForDoubleField);
        UTest.run("testSchemaAllowed", TestSchema::testAllowedValues);
        UTest.run("testSchemaDefaultInsert", TestSchema::testDefaultAppliedOnInsert);
        UTest.run("testSchemaDefaultNoUpdate", TestSchema::testDefaultNotAppliedOnUpdate);
        UTest.run("testSchemaCheck", TestSchema::testCheckFunction);
        UTest.run("testSchemaOnUpdate", TestSchema::testValidationOnUpdate);
        UTest.run("testSchemaUpdateIntact", TestSchema::testFailedUpdateLeavesDocIntact);
        UTest.run("testSchemaSession", TestSchema::testSchemaIsSessionLevel);
        UTest.run("testSchemaBadDefault", TestSchema::testBadDefaultRejected);
        UTest.run("testSchemaFkOk", TestSchema::testFkOk);
        UTest.run("testSchemaFkMissing", TestSchema::testFkMissingRef);
        UTest.run("testSchemaFkNone", TestSchema::testFkNoneAllowed);
        UTest.run("testSchemaFkId", TestSchema::testFkDefaultRefsId);
        UTest.run("testSchemaFkUpdate", TestSchema::testFkValidatedOnUpdate);
        UTest.run("testCacheHit", TestCache::testCacheHit);
        UTest.run("testInvalidation", TestCache::testInvalidation);
        UTest.run("testInvalidationScoped", TestCache::testInvalidationScoped);
        UTest.run("testDisableEnable", TestCache::testDisableEnable);
        UTest.run("testSizeBound", TestCache::testSizeBound);
        UTest.run("testOptionsPartOfKey", TestCache::testOptionsPartOfKey);
        UTest.run("testFindAllNotCached", TestCache::testFindAllNotCached);
        UTest.run("testClearAndDrop", TestCache::testClearAndDrop);

        section("Indexes");
        UTest.run("testCreateIndex", TestIndex::testCreateIndex);
        UTest.run("testIndexFind", TestIndex::testIndexFind);
        UTest.run("testUniqueIndex", TestIndex::testUniqueIndex);
        UTest.run("testDropIndex", TestIndex::testDropIndex);
        UTest.run("testCompositeIndex", TestIndex::testCompositeIndex);
        UTest.run("testIndexSameResults", TestIndex::testIndexSameResults);
        UTest.run("testUniqueIsConstraintError", TestIndex::testUniqueIsConstraintError);
        UTest.run("testUniqueIndexOnExistingData", TestIndex::testUniqueIndexOnExistingData);
        UTest.run("testUniqueSurvivesReload", TestIndex::testUniqueSurvivesReload);
        UTest.run("testManualUniqueViolationDetectedOnReload", TestIndex::testManualUniqueViolationDetectedOnReload);
        UTest.run("testIndexOnNestedField", TestIndex::testIndexOnNestedField);
        UTest.run("testExportIncludesMeta", TestIndex::testExportIncludesMeta);
        UTest.run("testImportMergeKeepsLocal", TestIndex::testImportMergeKeepsLocal);

        section("Transactions");
        UTest.run("testNestedSharesOuterCommit", TestTx::testNestedSharesOuterCommit);
        UTest.run("testNestedRollbackDiscardsEverything", TestTx::testNestedRollbackDiscardsEverything);
        UTest.run("testNestedHandleWritesToOuter", TestTx::testNestedHandleWritesToOuter);
        UTest.run("testCommitFailureRestoresState", TestTx::testCommitFailureRestoresState);
        UTest.run("testDoubleCommitRejected", TestTx::testDoubleCommitRejected);
        UTest.run("testCommitAfterRollbackRejected", TestTx::testCommitAfterRollbackRejected);
        UTest.run("testCommitIsSaved", TestTx::testCommitIsSaved);
        UTest.run("testRollbackKeepsFileUnchanged", TestTx::testRollbackKeepsFileUnchanged);

        section("Migrations");
        UTest.run("testVersionProperty", TestMigrate::testVersionProperty);
        UTest.run("testOneShot", TestMigrate::testOneShot);
        UTest.run("testRegisteredChain", TestMigrate::testRegisteredChain);
        UTest.run("testDownwardsRejected", TestMigrate::testDownwardsRejected);
        UTest.run("testMissingLink", TestMigrate::testMissingLink);
        UTest.run("testAutoOnOpen", TestMigrate::testAutoOnOpen);
        UTest.run("testPersistsVersion", TestMigrate::testPersistsVersion);

        /* Storage observability + file lock */
        UTest.run("test_st_memory_size", TestStorage::stMemorySize);
        UTest.run("test_st_json_pretty_off", TestStorage::stJsonPrettyOff);
        UTest.run("test_st_file_lock_exclusive", TestStorage::stFileLockExclusive);
        UTest.run("test_st_no_lock_by_default", TestStorage::stNoLockByDefault);
        UTest.run("test_st_lock_released_on_close", TestStorage::stLockReleasedOnClose);
        UTest.run("test_st_external_false_after_save", TestStorage::stExternalFalseAfterSave);
        UTest.run("test_st_external_detects_and_reload", TestStorage::stExternalDetectsAndReload);

        /* Codecs + pluggable storage + caching middleware */
        UTest.run("test_st_codec_compression_roundtrip", TestCodecs::codecCompressionRoundtrip);
        UTest.run("test_st_codec_compression_reads_plain", TestCodecs::codecCompressionReadsPlain);
        UTest.run("test_st_codec_encryption_roundtrip", TestCodecs::codecEncryptionRoundtrip);
        UTest.run("test_st_codec_encryption_requires_passphrase", TestCodecs::codecEncryptionRequiresPassphrase);
        UTest.run("test_st_codec_requires_file_storage", TestCodecs::codecRequiresFileStorage);
        UTest.run("test_st_custom_backend", TestCodecs::customBackend);
        UTest.run("test_st_cache_write_through", TestCodecs::cacheWriteThrough);
        UTest.run("test_st_cache_invalidate_reread", TestCodecs::cacheInvalidateReread);
        UTest.run("test_st_cache_unbound_raises", TestCodecs::cacheUnboundRaises);

        int failures = UTest.summary();
        System.exit(failures == 0 ? 0 : 1);
    }
}
