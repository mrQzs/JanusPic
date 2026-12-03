#include "../libs/ai/worker/InpaintSessionProfile.h"
#include "../libs/ai/worker/OrtOptimizerLog.h"

#include <QtTest>

using namespace janus::ai::detail;

class AiInpaintSessionProfileTest final : public QObject {
    Q_OBJECT
private slots:
    void oneFactorProfiles_data();
    void oneFactorProfiles();
    void minimalParallelStrategyRequiresTwoInterOpThreads();
    void disabledDiagnosticsAndOtherModelsIgnoreExperiment();
    void invalidExperimentIsRejected();
    void optimizerObservationRequiresAllSwitches();
    void optimizerLogGrammarAndStableHash();
    void optimizerLogRejectsUnboundedOrUnrecognizedText();
    void sessionMilestonesUseExactWhitelist();
    void optimizerPairsNestedCallsAndRetainsUnmatched();
    void optimizerStackOverflowCannotProduceFalsePairs();
};

void AiInpaintSessionProfileTest::oneFactorProfiles_data() {
    QTest::addColumn<QByteArray>("value");
    QTest::addColumn<int>("profile");
    QTest::addColumn<int>("graphLevel");
    QTest::addColumn<bool>("prepackingDisabled");
    QTest::addColumn<int>("executionMode");
    QTest::addColumn<int>("interOpThreads");
    QTest::newRow("unset") << QByteArray{} << int(InpaintSessionProfile::Default)
                          << int(ORT_ENABLE_ALL) << false << int(ORT_PARALLEL) << 2;
    QTest::newRow("default") << QByteArray("default") << int(InpaintSessionProfile::Default)
                            << int(ORT_ENABLE_ALL) << false << int(ORT_PARALLEL) << 2;
    QTest::newRow("extended") << QByteArray("extended") << int(InpaintSessionProfile::Extended)
                             << int(ORT_ENABLE_EXTENDED) << false << int(ORT_SEQUENTIAL) << 1;
    QTest::newRow("basic") << QByteArray("basic") << int(InpaintSessionProfile::Basic)
                          << int(ORT_ENABLE_BASIC) << false << int(ORT_SEQUENTIAL) << 1;
    QTest::newRow("no-prepacking") << QByteArray("no-prepacking") << int(InpaintSessionProfile::NoPrepacking)
                                  << int(ORT_ENABLE_ALL) << true << int(ORT_SEQUENTIAL) << 1;
    QTest::newRow("sequential-baseline") << QByteArray("sequential-baseline")
        << int(InpaintSessionProfile::SequentialBaseline) << int(ORT_ENABLE_ALL) << false
        << int(ORT_SEQUENTIAL) << 1;
}

void AiInpaintSessionProfileTest::oneFactorProfiles() {
    QFETCH(QByteArray, value);
    QFETCH(int, profile);
    QFETCH(int, graphLevel);
    QFETCH(bool, prepackingDisabled);
    QFETCH(int, executionMode);
    QFETCH(int, interOpThreads);
    const auto config = selectInpaintSessionProfile(3, true, value);
    QVERIFY(config.valid());
    QCOMPARE(int(config.profile), profile);
    QCOMPARE(int(config.graphLevel), graphLevel);
    QCOMPARE(config.disablePrepacking, prepackingDisabled);
    QCOMPARE(int(config.executionMode), executionMode);
    QCOMPARE(config.interOpThreads, interOpThreads);
}

void AiInpaintSessionProfileTest::minimalParallelStrategyRequiresTwoInterOpThreads() {
    const auto config = selectInpaintSessionProfile(3, true, "parallel-minimal");
    QVERIFY(config.valid());
    QCOMPARE(config.profile, InpaintSessionProfile::ParallelMinimal);
    QCOMPARE(config.graphLevel, ORT_ENABLE_ALL);
    QVERIFY(!config.disablePrepacking);
    QCOMPARE(config.executionMode, ORT_PARALLEL);
    QCOMPARE(config.interOpThreads, 2);
    // Inter-op 1 would cause ORT to silently fall back to sequential. Do not
    // expose a misleading alias for that ineffective strategy.
    QVERIFY(!selectInpaintSessionProfile(3, true, "parallel-single").valid());
}

void AiInpaintSessionProfileTest::disabledDiagnosticsAndOtherModelsIgnoreExperiment() {
    for (const QByteArray value : {QByteArray("extended"), QByteArray("basic"),
                                  QByteArray("no-prepacking"), QByteArray("parallel-minimal"),
                                  QByteArray("sequential-baseline"), QByteArray("invalid")}) {
        for (int protocol : {1, 2, 3}) {
            for (bool diagnostics : {false, true}) {
                if (protocol == 3 && diagnostics) continue;
                const auto config = selectInpaintSessionProfile(protocol, diagnostics, value);
                QVERIFY(config.valid());
                QCOMPARE(config.profile, InpaintSessionProfile::Default);
                QCOMPARE(config.graphLevel, ORT_ENABLE_ALL);
                QVERIFY(!config.disablePrepacking);
                QCOMPARE(config.executionMode, protocol == 3 ? ORT_PARALLEL : ORT_SEQUENTIAL);
                QCOMPARE(config.interOpThreads, protocol == 3 ? 2 : 1);
            }
        }
    }
}

void AiInpaintSessionProfileTest::invalidExperimentIsRejected() {
    // No aliases, whitespace normalization, or combinations that could label
    // a run as one candidate while silently executing another configuration.
    for (const QByteArray value : {QByteArray("invalid"), QByteArray("ALL"),
                                  QByteArray(" basic "), QByteArray("basic,no-prepacking")}) {
        const auto config = selectInpaintSessionProfile(3, true, value);
        QVERIFY(!config.valid());
        QCOMPARE(config.profile, InpaintSessionProfile::Invalid);
    }
}

void AiInpaintSessionProfileTest::optimizerObservationRequiresAllSwitches() {
    for (int protocol : {1, 2, 3}) {
        for (bool diagnostics : {false, true}) {
            QVERIFY(!optimizerObservationEnabled(protocol, diagnostics, ""));
            QVERIFY(!optimizerObservationEnabled(protocol, diagnostics, "01"));
            QVERIFY(!optimizerObservationEnabled(protocol, diagnostics, "true"));
            QCOMPARE(optimizerObservationEnabled(protocol, diagnostics, "1"), protocol == 3 && diagnostics);
        }
    }
}

void AiInpaintSessionProfileTest::optimizerLogGrammarAndStableHash() {
    // Published FNV-1a32 test vector; protects offline/worker ID compatibility.
    QCOMPARE(optimizerNameId("hello"), std::uint32_t(0x4f9f2cabu));
    const auto begin = parseOptimizerLog("Applying graph transformer ConstantFolding on step 2.");
    QCOMPARE(begin.kind, OptimizerLogKind::Begin);
    QCOMPARE(begin.nameId, optimizerNameId("ConstantFolding"));
    QCOMPARE(begin.step, 2);
    const auto done = parseOptimizerLog("GraphTransformer ConstantFolding modified: 1 with status: OK");
    QCOMPARE(done.kind, OptimizerLogKind::ImplEnd);
    QCOMPARE(done.nameId, begin.nameId);
    QVERIFY(done.modified);
    QVERIFY(done.succeeded);
    const auto failure = parseOptimizerLog("GraphTransformer ConstantFolding modified: 0 with status: runtime error");
    QCOMPARE(failure.kind, OptimizerLogKind::ImplEnd);
    QVERIFY(!failure.succeeded);
    const auto step = parseOptimizerLog("Graph transformer step 2 of 10 for level 3 completed. graph_changed: 1.");
    QCOMPARE(step.kind, OptimizerLogKind::StepEnd);
    QCOMPARE(step.step, 2);
    QCOMPARE(step.level, 3);
    QVERIFY(step.modified);
    QCOMPARE(parseOptimizerLog("Graph transformer step 1 of 10 for level 1 started.").kind,
             OptimizerLogKind::StepBegin);
    const auto loop = parseOptimizerLog("Running graph optimizations in loop 2 time/s (Graph Optimizations Loop Level : 1)");
    QCOMPARE(loop.kind, OptimizerLogKind::OuterLoop);
    QCOMPARE(loop.step, 2);
    QCOMPARE(loop.level, 1);
}

void AiInpaintSessionProfileTest::optimizerLogRejectsUnboundedOrUnrecognizedText() {
    QCOMPARE(parseOptimizerLog(nullptr).kind, OptimizerLogKind::Ignored);
    QCOMPARE(parseOptimizerLog("unrelated model /private/file.onnx").kind, OptimizerLogKind::Ignored);
    for (const char* text : {"Applying graph transformer ../private/name on step 1.",
                            "Applying graph transformer Name on step 1234567.",
                            "Applying graph transformer Name on step 0.",
                            "GraphTransformer Name modified: 2 with status: OK",
                            "Graph transformer step 2 of 1 for level 3 started.",
                            "Running graph optimizations in loop X time/s (Graph Optimizations Loop Level : 1)"})
        QCOMPARE(parseOptimizerLog(text).kind, OptimizerLogKind::Invalid);
    const auto oversizedName = QByteArray("Applying graph transformer ")
        + QByteArray(int(kOptimizerNameMaxBytes + 1), 'x') + " on step 1.";
    QCOMPARE(parseOptimizerLog(oversizedName.constData()).kind, OptimizerLogKind::Invalid);
    // Exactly bounded non-null data must never be scanned past the bound.
    const std::array<char, kOptimizerLogMaxBytes> nonTerminated = [] {
        std::array<char, kOptimizerLogMaxBytes> value{}; value.fill('x'); return value;
    }();
    QCOMPARE(parseOptimizerLog(nonTerminated.data()).kind, OptimizerLogKind::Truncated);
}

void AiInpaintSessionProfileTest::optimizerPairsNestedCallsAndRetainsUnmatched() {
    OptimizerLogStack stack;
    QVERIFY(!stack.pop(1));
    QVERIFY(stack.push({1, 101, 10}));
    QVERIFY(stack.push({1, 102, 10}));
    QVERIFY(!stack.pop(2));
    QCOMPARE(stack.size(), size_t(2));
    const auto nested = stack.pop(1);
    QVERIFY(nested.has_value());
    QCOMPARE(nested->operationId, std::uint64_t(102));
    const auto outer = stack.pop(1);
    QVERIFY(outer.has_value());
    QCOMPARE(outer->operationId, std::uint64_t(101));
    QCOMPARE(outer->parentId, std::uint64_t(10));
    QCOMPARE(stack.size(), size_t(0));
}

void AiInpaintSessionProfileTest::sessionMilestonesUseExactWhitelist() {
    // Independent expected IDs protect the offline dictionary contract.
    const std::array<const char*, 7> messages{
        "Initializing session.", "SaveMLValueNameIndexMapping",
        "Done saving OrtValue mappings.", "Use DeviceBasedPartition as default",
        "Saving initialized tensors.", "Done saving initialized tensors",
        "Session successfully initialized."
    };
    for (std::size_t i = 0; i < messages.size(); ++i) {
        const auto event = parseOptimizerLog(messages[i]);
        QCOMPARE(event.kind, OptimizerLogKind::Milestone);
        QCOMPARE(int(event.milestone), int(i + 1));
        QCOMPARE(event.nameId, std::uint32_t(0));
        for (const auto& changed : {QByteArray(messages[i]) + " /private/model",
                                   QByteArray(" ") + messages[i], QByteArray(messages[i]) + " "}) {
            const auto ignored = parseOptimizerLog(changed.constData());
            QCOMPARE(ignored.kind, OptimizerLogKind::Ignored);
            QCOMPARE(ignored.milestone, SessionMilestone::None);
        }
    }
    // Node logs and VLOG messages are deliberately outside the fixed schema.
    QCOMPARE(parseOptimizerLog("removed 2 removable attributes for node 'private'").kind,
             OptimizerLogKind::Ignored);
    QCOMPARE(parseOptimizerLog("Saving model metadata").kind, OptimizerLogKind::Ignored);
    QCOMPARE(parseOptimizerLog("Done saving initialized tensors.").kind, OptimizerLogKind::Ignored);
    const QByteArray fallback("Failed to create the inter-op thread pool for the parallel executor, setting ExecutionMode to SEQUENTIAL");
    QCOMPARE(parseOptimizerLog(fallback.constData()).kind, OptimizerLogKind::ExecutionFallback);
    QCOMPARE(parseOptimizerLog((fallback + " extra").constData()).kind, OptimizerLogKind::Ignored);
}

void AiInpaintSessionProfileTest::optimizerStackOverflowCannotProduceFalsePairs() {
    OptimizerLogStack stack;
    for (size_t i = 0; i < OptimizerLogStack::capacity; ++i)
        QVERIFY(stack.push({1, i + 1, 10}));
    QVERIFY(!stack.push({1, 999, 10}));
    QVERIFY(!stack.pop(1)); // Same name would otherwise falsely match frame 8.
    QVERIFY(!stack.push({2, 1000, 10}));
    QCOMPARE(stack.size(), OptimizerLogStack::capacity);
}

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(AiInpaintSessionProfile, AiInpaintSessionProfileTest)
#include "AiInpaintSessionProfileTest.moc"
