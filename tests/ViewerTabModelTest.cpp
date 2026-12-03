#include "ViewerTabModel.h"
#include "janus/core/EditorSession.h"

#include <QDir>
#include <QImage>
#include <QJsonArray>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QtTest>

#include <limits>
#include <memory>

using namespace janus;
using namespace janus::ui;

class ViewerTabModelTest : public QObject {
    Q_OBJECT
private slots:
    void startsWithSingleBlankTabInvariant();
    void addSwitchMoveAndRemoveMaintainActiveId();
    void removingLastTabResetsToBlankInsteadOfEmpty();
    void enforcesMaxTabCapacityAndRejectsInvalidIndices();
    void findByPathNormalizesAndDeduplicates();
    void dirtyTabIndicesAndDisplayTitle();
    void sessionJsonRoundTripAndCorruptInputBoundaries();
    void editorSessionSwapAndAdoptDocumentRevision();
};

void ViewerTabModelTest::startsWithSingleBlankTabInvariant() {
    ViewerTabModel model;
    QCOMPARE(model.count(), 1);
    QCOMPARE(model.activeIndex(), 0);
    QVERIFY(model.activeId() != 0);
    QVERIFY(model.activeTab().isBlank());
    QCOMPARE(ViewerTabModel::displayTitleFor(model.activeTab()), QStringLiteral("新标签页"));
}

void ViewerTabModelTest::addSwitchMoveAndRemoveMaintainActiveId() {
    ViewerTabModel model;
    model.activeTab().path = QStringLiteral("C:/pics/a.png");

    ViewerTabState b;
    b.path = QStringLiteral("C:/pics/b.png");
    const int idxB = model.addTab(std::move(b), true);
    QCOMPARE(idxB, 1);
    QCOMPARE(model.activeIndex(), 1);

    ViewerTabState c;
    c.path = QStringLiteral("C:/pics/c.png");
    const int idxC = model.addTab(std::move(c), false);
    QCOMPARE(idxC, 2);
    QCOMPARE(model.activeIndex(), 1);

    const quint64 idB = model.activeId();
    QVERIFY(model.moveTab(1, 2));
    QCOMPARE(model.activeId(), idB);
    QCOMPARE(model.activeIndex(), 2);

    // Removing an earlier tab shifts activeIndex down so active tab remains B.
    QVERIFY(model.removeTab(0));
    QCOMPARE(model.count(), 2);
    QCOMPARE(model.activeId(), idB);
    QCOMPARE(model.activeIndex(), 1);

    // Removing the last active tab clamps activeIndex to new last tab.
    QVERIFY(model.removeTab(1));
    QCOMPARE(model.count(), 1);
    QCOMPARE(model.activeIndex(), 0);
    QCOMPARE(model.activeTab().path, QStringLiteral("C:/pics/c.png"));
}

void ViewerTabModelTest::removingLastTabResetsToBlankInsteadOfEmpty() {
    ViewerTabModel model;
    model.activeTab().path = QStringLiteral("C:/pics/only.png");
    model.activeTab().dirty = true;
    const quint64 oldId = model.activeId();

    QVERIFY(model.removeTab(0));
    QCOMPARE(model.count(), 1);
    QCOMPARE(model.activeIndex(), 0);
    QVERIFY(model.activeTab().isBlank());
    QVERIFY(!model.activeTab().dirty);
    QVERIFY(model.activeId() != oldId);
}

void ViewerTabModelTest::enforcesMaxTabCapacityAndRejectsInvalidIndices() {
    ViewerTabModel model;
    for (int i = 1; i < ViewerTabModel::kMaxTabs; ++i) {
        ViewerTabState tab;
        tab.path = QStringLiteral("C:/pics/img_%1.png").arg(i);
        QCOMPARE(model.addTab(std::move(tab), false), i);
    }
    QVERIFY(model.atCapacity());
    QCOMPARE(model.count(), ViewerTabModel::kMaxTabs);

    ViewerTabState overflow;
    overflow.path = QStringLiteral("C:/pics/overflow.png");
    QCOMPARE(model.addTab(std::move(overflow), true), -1);
    QCOMPARE(model.count(), ViewerTabModel::kMaxTabs);

    // Boundary/invalid indices are rejected cleanly.
    QCOMPARE(model.tabAt(-1), nullptr);
    QCOMPARE(model.tabAt(model.count()), nullptr);
    QVERIFY(!model.setActiveIndex(-1));
    QVERIFY(!model.setActiveIndex(model.count()));
    QVERIFY(!model.setActiveIndex(model.activeIndex()));
    QVERIFY(!model.moveTab(-1, 0));
    QVERIFY(!model.moveTab(0, model.count()));
    QVERIFY(!model.moveTab(2, 2));
    QVERIFY(!model.removeTab(-1));
    QVERIFY(!model.removeTab(model.count()));
    QCOMPARE(model.indexOfId(0), -1);
    QCOMPARE(model.indexOfId(999999), -1);
}

void ViewerTabModelTest::findByPathNormalizesAndDeduplicates() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString a = QDir(tmp.path()).filePath(QStringLiteral("PhotoA.PNG"));
    const QString b = QDir(tmp.path()).filePath(QStringLiteral("Archive.cbz"));

    ViewerTabModel model;
    model.activeTab().path = a;
    model.activeTab().activeFilePath = a;

    ViewerTabState arc;
    arc.isArchive = true;
    arc.archivePath = b;
    arc.path = b;
    model.addTab(std::move(arc), false);

    QCOMPARE(model.findByPath(QString()), -1);
    QCOMPARE(model.findByPath(a), 0);
#ifdef Q_OS_WIN
    QCOMPARE(model.findByPath(a.toLower()), 0);
    QCOMPARE(model.findByPath(QDir::toNativeSeparators(b)), 1);
#else
    QCOMPARE(model.findByPath(b), 1);
#endif
}

void ViewerTabModelTest::dirtyTabIndicesAndDisplayTitle() {
    ViewerTabModel model;
    model.activeTab().path = QStringLiteral("C:/pics/one.png");
    model.activeTab().title = QStringLiteral("one.png");
    model.activeTab().dirty = true;

    ViewerTabState second;
    second.isArchive = true;
    second.archivePath = QStringLiteral("C:/books/vol1.cbz");
    second.archiveEntryDisplayPath = QStringLiteral("ch1/001.jpg");
    second.dirty = true;
    model.addTab(std::move(second), false);

    ViewerTabState clean;
    clean.path = QStringLiteral("C:/pics/clean.png");
    model.addTab(std::move(clean), false);

    QCOMPARE(model.dirtyTabIndices(), QList<int>({0, 1}));
    QCOMPARE(model.dirtyTabIndices(0), QList<int>({1}));
    QCOMPARE(ViewerTabModel::displayTitleFor(*model.tabAt(0)), QStringLiteral("● one.png"));
    QCOMPARE(ViewerTabModel::displayTitleFor(*model.tabAt(1)),
             QStringLiteral("● vol1.cbz — 001.jpg"));
    QCOMPARE(ViewerTabModel::displayTitleFor(*model.tabAt(2)), QStringLiteral("clean.png"));
}

void ViewerTabModelTest::sessionJsonRoundTripAndCorruptInputBoundaries() {
    ViewerTabModel model;
    model.activeTab().path = QStringLiteral("C:/pics/first.png");
    model.activeTab().hasViewState = true;
    model.activeTab().zoom = 1.75;
    model.activeTab().rotation = 90;
    model.activeTab().flipH = true;
    model.activeTab().page = 2;

    model.addTab({}, false); // blank tab should be omitted from persisted JSON

    ViewerTabState third;
    third.path = QStringLiteral("C:/pics/third.png");
    third.hasViewState = true;
    third.zoom = 0.5;
    third.rotation = 270;
    third.flipV = true;
    model.addTab(std::move(third), true);

    const QJsonObject json = model.toSessionJson();
    const PersistedTabSession restored = ViewerTabModel::fromSessionJson(json);
    QCOMPARE(restored.tabs.size(), 2);
    QCOMPARE(restored.activeIndex, 1); // blank tab skipped -> index 2 maps to 1
    QCOMPARE(restored.tabs.at(0).path, QStringLiteral("C:/pics/first.png"));
    QCOMPARE(restored.tabs.at(0).zoom, 1.75);
    QCOMPARE(restored.tabs.at(0).rotation, 90);
    QVERIFY(restored.tabs.at(0).flipH);
    QCOMPARE(restored.tabs.at(0).page, 2);
    QCOMPARE(restored.tabs.at(1).path, QStringLiteral("C:/pics/third.png"));
    QCOMPARE(restored.tabs.at(1).rotation, 270);
    QVERIFY(restored.tabs.at(1).flipV);

    // Negative/corrupt JSON boundary handling.
    QJsonArray badArr;
    badArr.append(QStringLiteral("not-an-object"));
    badArr.append(QJsonObject{{QStringLiteral("path"), QStringLiteral("   ")}});
    badArr.append(QJsonObject{
        {QStringLiteral("path"), QStringLiteral("C:/pics/weird.png")},
        {QStringLiteral("zoom"), -3.0},
        {QStringLiteral("rotation"), 45},
        {QStringLiteral("page"), -9},
    });
    QJsonObject badRoot;
    badRoot.insert(QStringLiteral("tabs"), badArr);
    badRoot.insert(QStringLiteral("activeIndex"), 99);

    const PersistedTabSession sanitized = ViewerTabModel::fromSessionJson(badRoot);
    QCOMPARE(sanitized.tabs.size(), 1);
    QCOMPARE(sanitized.activeIndex, 0);
    QCOMPARE(sanitized.tabs.at(0).zoom, 0.0);
    QCOMPARE(sanitized.tabs.at(0).rotation, 0);
    QCOMPARE(sanitized.tabs.at(0).page, 0);
}

void ViewerTabModelTest::editorSessionSwapAndAdoptDocumentRevision() {
    auto active = std::make_unique<core::EditorSession>();
    auto stash = std::make_unique<core::EditorSession>();
    const auto* originalAddr = active.get();

    QImage base(32, 32, QImage::Format_RGB32);
    base.fill(Qt::red);
    QImage edited(32, 32, QImage::Format_RGB32);
    edited.fill(Qt::blue);

    active->opened(QStringLiteral("C:/pics/a.png"), 0, base, true, 10);
    const auto v1 = active->version();
    QVERIFY(active->tryApply(edited, v1, 10));
    QVERIFY(active->isModified());
    QVERIFY(active->canUndo());

    // Negative checks on adoptDocumentRevision before swap.
    QVERIFY(!stash->adoptDocumentRevision(15));       // Closed session cannot adopt
    QVERIFY(!active->adoptDocumentRevision(0));       // Zero revision rejected
    QVERIFY(!active->adoptDocumentRevision(9));       // Regressing revision rejected

    // Swap active -> stash; active pointer address remains unchanged.
    active->swapState(*stash);
    QCOMPARE(active.get(), originalAddr);
    QCOMPARE(active->state(), core::EditorSession::State::Closed);
    QVERIFY(!active->isModified());
    QVERIFY(stash->isModified());
    QVERIFY(stash->canUndo());

    // Simulate switching back with a newer DocumentSession revision.
    QVERIFY(stash->adoptDocumentRevision(25));
    active->swapState(*stash);
    QVERIFY(active->isModified());
    QVERIFY(active->canUndo());
    QCOMPARE(active->version().document, quint64(25));

    const QImage undone = active->undo(25);
    QCOMPARE(undone.pixelColor(0, 0), QColor(Qt::red));
    QVERIFY(!active->isModified());
    QVERIFY(active->canRedo());
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(ViewerTabModel, ViewerTabModelTest)
#include "ViewerTabModelTest.moc"
