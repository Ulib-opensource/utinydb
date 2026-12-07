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

        int failures = UTest.summary();
        System.exit(failures == 0 ? 0 : 1);
    }
}
