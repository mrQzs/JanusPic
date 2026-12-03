// 对比选片 · 批量操作:纯 planner(注入 exists) + 薄 executor(真实 FS via QTemporaryDir)。
// CullActions / CullStore 为 ui/src 私有类,直接编译其源文件。executor 内容无关,故用裸文件。

#include "CullActions.h"
#include "CullStore.h"

#include <QtTest>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QTemporaryDir>

using namespace janus::ui;

namespace {
// 注入磁盘:以 cleanPath 规整匹配 present 集合。
PathExists diskWith(const QSet<QString>& present) {
    return [present](const QString& p) { return present.contains(QDir::cleanPath(p)); };
}
PathExists noDisk() { return [](const QString&) { return false; }; }

QString writeFile(const QString& path, const QByteArray& data = QByteArrayLiteral("x")) {
    QDir().mkpath(QFileInfo(path).path());
    QFile f(path);
    f.open(QIODevice::WriteOnly);
    f.write(data);
    f.close();
    return path;
}
}  // namespace

class CullActionsTest : public QObject {
    Q_OBJECT
private slots:
    void export_plansAdoptedOnly();
    void export_dedupWithinPlan();
    void export_dedupCaseInsensitive();
    void export_dedupAgainstDisk();
    void move_plansRejectedOnly();
    void move_skipsAlreadyInSubfolder();
    void uniqueDestPath_sequence();
    void emptyVerdicts_emptyPlan();
    void execute_exportCopies();
    void execute_moveRelocates();
    void execute_reportsFailure();
};

void CullActionsTest::export_plansAdoptedOnly() {
    CullStore cull(nullptr);
    const QStringList cands = {"/src/a.png", "/src/b.png", "/src/c.png", "/src/d.png"};
    cull.setVerdict(QStringLiteral("/src/a.png"), Verdict::Adopt);
    cull.setVerdict(QStringLiteral("/src/c.png"), Verdict::Adopt);
    cull.setVerdict(QStringLiteral("/src/d.png"), Verdict::Reject);
    const BatchPlan plan = planExportAdopted(cands, cull, QStringLiteral("/dest"), noDisk());
    QVERIFY(plan.action == BatchAction::ExportAdopted);
    QCOMPARE(int(plan.ops.size()), 2);
    QCOMPARE(plan.ops[0].src, QStringLiteral("/src/a.png"));
    QCOMPARE(plan.ops[0].dst, QStringLiteral("/dest/a.png"));
    QCOMPARE(plan.ops[1].src, QStringLiteral("/src/c.png"));
    QCOMPARE(plan.ops[1].dst, QStringLiteral("/dest/c.png"));
}

void CullActionsTest::export_dedupWithinPlan() {
    CullStore cull(nullptr);
    const QStringList cands = {"/d1/img.png", "/d2/img.png"};
    cull.setVerdict(QStringLiteral("/d1/img.png"), Verdict::Adopt);
    cull.setVerdict(QStringLiteral("/d2/img.png"), Verdict::Adopt);
    const BatchPlan plan = planExportAdopted(cands, cull, QStringLiteral("/dest"), noDisk());
    QCOMPARE(int(plan.ops.size()), 2);
    QCOMPARE(plan.ops[0].dst, QStringLiteral("/dest/img.png"));
    QCOMPARE(plan.ops[1].dst, QStringLiteral("/dest/img (2).png"));   // 同名让位
}

void CullActionsTest::export_dedupCaseInsensitive() {
    // Windows/macOS 文件系统大小写不敏:仅大小写不同的目标名亦视为撞名,须让位。
    CullStore cull(nullptr);
    const QStringList cands = {"/d1/IMG.png", "/d2/img.png"};
    cull.setVerdict(QStringLiteral("/d1/IMG.png"), Verdict::Adopt);
    cull.setVerdict(QStringLiteral("/d2/img.png"), Verdict::Adopt);
    const BatchPlan plan = planExportAdopted(cands, cull, QStringLiteral("/dest"), noDisk());
    QCOMPARE(int(plan.ops.size()), 2);
    QCOMPARE(plan.ops[0].dst, QStringLiteral("/dest/IMG.png"));          // 原大小写保留
    QCOMPARE(plan.ops[1].dst, QStringLiteral("/dest/img (2).png"));      // 大小写不敏撞名 → 让位
}

void CullActionsTest::export_dedupAgainstDisk() {
    CullStore cull(nullptr);
    const QStringList cands = {"/src/img.png"};
    cull.setVerdict(QStringLiteral("/src/img.png"), Verdict::Adopt);
    const QSet<QString> disk = {QStringLiteral("/dest/img.png")};
    const BatchPlan plan = planExportAdopted(cands, cull, QStringLiteral("/dest"), diskWith(disk));
    QCOMPARE(int(plan.ops.size()), 1);
    QCOMPARE(plan.ops[0].dst, QStringLiteral("/dest/img (2).png"));   // 撞既有磁盘文件 → 让位
}

void CullActionsTest::move_plansRejectedOnly() {
    CullStore cull(nullptr);
    const QStringList cands = {"/photos/x.png", "/photos/y.png"};
    cull.setVerdict(QStringLiteral("/photos/x.png"), Verdict::Reject);
    const BatchPlan plan = planMoveRejected(cands, cull, QStringLiteral("_rejected"), noDisk());
    QVERIFY(plan.action == BatchAction::MoveRejected);
    QCOMPARE(int(plan.ops.size()), 1);
    QCOMPARE(plan.ops[0].src, QStringLiteral("/photos/x.png"));
    QCOMPARE(plan.ops[0].dst, QStringLiteral("/photos/_rejected/x.png"));
}

void CullActionsTest::move_skipsAlreadyInSubfolder() {
    CullStore cull(nullptr);
    const QStringList cands = {"/photos/_rejected/x.png", "/photos/y.png"};
    cull.setVerdict(QStringLiteral("/photos/_rejected/x.png"), Verdict::Reject);
    cull.setVerdict(QStringLiteral("/photos/y.png"), Verdict::Reject);
    const BatchPlan plan = planMoveRejected(cands, cull, QStringLiteral("_rejected"), noDisk());
    QCOMPARE(int(plan.ops.size()), 1);                                // x 已在 _rejected 内 → 跳过
    QCOMPARE(plan.ops[0].src, QStringLiteral("/photos/y.png"));
}

void CullActionsTest::uniqueDestPath_sequence() {
    const QSet<QString> disk = {QStringLiteral("/dest/img.png"), QStringLiteral("/dest/img (2).png")};
    QSet<QString> taken;
    const QString got = uniqueDestPath(QStringLiteral("/dest/img.png"), diskWith(disk), taken);
    QCOMPARE(got, QStringLiteral("/dest/img (3).png"));
    QVERIFY(taken.contains(QDir::cleanPath(got)));
}

void CullActionsTest::emptyVerdicts_emptyPlan() {
    CullStore cull(nullptr);
    const QStringList cands = {"/src/a.png", "/src/b.png"};
    QCOMPARE(int(planExportAdopted(cands, cull, QStringLiteral("/dest"), noDisk()).ops.size()), 0);
    QCOMPARE(int(planMoveRejected(cands, cull, QStringLiteral("_rejected"), noDisk()).ops.size()), 0);
}

void CullActionsTest::execute_exportCopies() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir root(tmp.path());
    const QString src1 = writeFile(root.absoluteFilePath(QStringLiteral("src/a.png")));
    const QString src2 = writeFile(root.absoluteFilePath(QStringLiteral("src/c.png")));
    const QString destDir = root.absoluteFilePath(QStringLiteral("export"));
    BatchPlan plan;
    plan.action = BatchAction::ExportAdopted;
    plan.ops = {{src1, destDir + QStringLiteral("/a.png")}, {src2, destDir + QStringLiteral("/c.png")}};
    const BatchResult r = executeBatch(plan);
    QCOMPARE(r.ok, 2);
    QCOMPARE(r.failed, 0);
    QVERIFY(QFile::exists(destDir + QStringLiteral("/a.png")));
    QVERIFY(QFile::exists(destDir + QStringLiteral("/c.png")));
    QVERIFY(QFile::exists(src1));                                     // 复制:原件仍在
    QVERIFY(QFile::exists(src2));
}

void CullActionsTest::execute_moveRelocates() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir root(tmp.path());
    const QString src = writeFile(root.absoluteFilePath(QStringLiteral("photos/x.png")));
    const QString dst = root.absoluteFilePath(QStringLiteral("photos/_rejected/x.png"));
    BatchPlan plan;
    plan.action = BatchAction::MoveRejected;
    plan.ops = {{src, dst}};
    const BatchResult r = executeBatch(plan);
    QCOMPARE(r.ok, 1);
    QVERIFY(QFile::exists(dst));
    QVERIFY(!QFile::exists(src));                                     // 移动:原路径消失
}

void CullActionsTest::execute_reportsFailure() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir root(tmp.path());
    const QString missing = root.absoluteFilePath(QStringLiteral("nope/ghost.png"));
    BatchPlan plan;
    plan.action = BatchAction::ExportAdopted;
    plan.ops = {{missing, root.absoluteFilePath(QStringLiteral("export/ghost.png"))}};
    const BatchResult r = executeBatch(plan);
    QCOMPARE(r.ok, 0);
    QVERIFY(r.failed >= 1);
    QVERIFY(!r.errors.isEmpty());
}

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(CullActions, CullActionsTest)
#include "CullActionsTest.moc"
