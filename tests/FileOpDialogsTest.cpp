#include "FileOpDialogs.h"

#include "janus/base/ConfigStore.h"
#include "janus/uikit/ThemeStyleSheet.h"

#include <QtTest>
#include <QApplication>
#include <QDir>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QStandardPaths>
#include <QTemporaryDir>

using janus::plugin::ThemeAccent;
using janus::plugin::ThemeMode;
using namespace janus::ui;

namespace {
class Config final : public janus::base::IConfigStore {
public:
    QVariant get(const QString& key, const QVariant& fallback = {}) const override {
        return values.value(key, fallback);
    }
    void set(const QString& key, const QVariant& value) override { values.insert(key, value); }
    void remove(const QString& key) override { values.remove(key); }
    void sync() override {}
    QHash<QString, QVariant> values;
};

QString writePng(const QDir& dir, const QString& name, QSize size = {160, 120}) {
    QImage image(size, QImage::Format_RGB32);
    image.fill(QColor(30, 120, 220));
    const QString path = dir.absoluteFilePath(name);
    if (!image.save(path, "PNG")) qFatal("cannot write %s", qPrintable(path));
    return path;
}

template <typename T>
T* part(QWidget* dialog, const char* name) {
    return dialog->findChild<T*>(QLatin1String(name));
}

QString clean(const QString& dir) { return QDir::cleanPath(QDir::fromNativeSeparators(dir)); }
}  // namespace

// 设计稿 B2-11:重命名、复制 / 移动到文件夹、同名冲突。
class FileOpDialogsTest : public QObject {
    Q_OBJECT
private slots:
    void fileNameRulesCoverBothWindows() {
        // 主窗口与浏览窗共用一套规则(此前两边各写一份、各缺几条)。
        QVERIFY(!fileNameProblem(QStringLiteral("")).isEmpty());
        QVERIFY(!fileNameProblem(QStringLiteral("   ")).isEmpty());
        QVERIFY(!fileNameProblem(QStringLiteral("a?b.png")).isEmpty());
        QVERIFY(!fileNameProblem(QStringLiteral("a/b.png")).isEmpty());
        QVERIFY(!fileNameProblem(QString::fromUtf8("a\x01" "b.png")).isEmpty());   // 控制字符
        QVERIFY(!fileNameProblem(QStringLiteral("foo.")).isEmpty());               // 结尾点
        QVERIFY(!fileNameProblem(QStringLiteral(".")).isEmpty());
        QVERIFY(!fileNameProblem(QStringLiteral("..")).isEmpty());
        QVERIFY(fileNameProblem(QStringLiteral("con.png")).contains(QStringLiteral("con")));
        QVERIFY(!fileNameProblem(QStringLiteral("COM1")).isEmpty());
        QVERIFY(!fileNameProblem(QStringLiteral("LPT9.txt")).isEmpty());
        QVERIFY(fileNameProblem(QStringLiteral("CONSOLE.png")).isEmpty());   // 只是前缀相同
        QVERIFY(fileNameProblem(QStringLiteral("2026 杭州 (1).png")).isEmpty());
    }

    void renameTargetTakenIgnoresCaseOnlyChanges() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QDir dir(temp.path());
        const QFileInfo a(writePng(dir, QStringLiteral("a.png")));
        writePng(dir, QStringLiteral("b.png"));
        QVERIFY(dir.mkdir(QStringLiteral("d.png")));
        QVERIFY(renameTargetTaken(a, QStringLiteral("b.png")));
        QVERIFY(renameTargetTaken(a, QStringLiteral("B.PNG")));
        QVERIFY(renameTargetTaken(a, QStringLiteral("d.png")));    // 同名文件夹也挡
        QVERIFY(!renameTargetTaken(a, QStringLiteral("A.png")));   // 只改大小写 = 同一文件
        QVERIFY(!renameTargetTaken(a, QStringLiteral("c.png")));
    }

    void renameEditsTheStemAndKeepsTheExtension() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString path = writePng(QDir(temp.path()), QStringLiteral("IMG_2033.png"));
        RenameDialog dialog(path, ThemeMode::Light);
        auto* stem = dialog.stemEdit();
        QCOMPARE(stem->text(), QStringLiteral("IMG_2033"));
        QCOMPARE(stem->selectedText(), QStringLiteral("IMG_2033"));   // 直接输入即换名
        QCOMPARE(part<QLabel>(&dialog, "renameSuffix")->text(), QStringLiteral(".png"));
        QCOMPARE(stem->accessibleName(), QStringLiteral("新文件名"));
        QVERIFY(!part<QLabel>(&dialog, "renameBody"));   // 扩展名固定由布局说明,不写说明行
        QVERIFY(part<QPushButton>(&dialog, "renameAccept")->isDefault());

        stem->setText(QStringLiteral("trip"));
        QCOMPARE(dialog.newFileName(), QStringLiteral("trip.png"));
        stem->setText(QStringLiteral("trip.PNG"));   // 习惯连扩展名一起敲:不重复追加
        QCOMPARE(dialog.newFileName(), QStringLiteral("trip.png"));
        stem->setText(QStringLiteral("trip.jpg"));   // 别的扩展名只是主干的一部分
        QCOMPARE(dialog.newFileName(), QStringLiteral("trip.jpg.png"));
    }

    void renameFlagsProblemsInline() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QDir dir(temp.path());
        const QString path = writePng(dir, QStringLiteral("a.png"));
        writePng(dir, QStringLiteral("b.png"));
        RenameDialog dialog(path, ThemeMode::Light);
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        auto* stem = dialog.stemEdit();
        auto* accept = part<QPushButton>(&dialog, "renameAccept");
        auto* problem = part<QLabel>(&dialog, "renameProblem");

        stem->setText(QStringLiteral("  "));
        QVERIFY(!accept->isEnabled());
        QVERIFY(problem->isHidden());            // 空名:按钮变灰就够,不另写字
        stem->setText(QStringLiteral("a:b"));
        QVERIFY(!accept->isEnabled());
        QVERIFY(problem->isVisible());
        QCOMPARE(stem->accessibleDescription(), problem->text());   // 读屏也能听到原因
        stem->setText(QStringLiteral("CON"));
        QVERIFY(!accept->isEnabled());

        // 同名:输入时不列目录,按「重命名」才查;查到就留在框里。
        stem->setText(QStringLiteral("b"));
        QVERIFY(accept->isEnabled());
        accept->click();
        QVERIFY(dialog.isVisible());
        QVERIFY(dialog.result() != QDialog::Accepted);
        QVERIFY(problem->text().contains(QStringLiteral("b.png")));
        QVERIFY(!accept->isEnabled());
        stem->setText(QStringLiteral("A"));      // 只改大小写:放行
        QVERIFY(accept->isEnabled());
        accept->click();
        QCOMPARE(dialog.result(), int(QDialog::Accepted));
        QCOMPARE(dialog.newFileName(), QStringLiteral("A.png"));
    }

    void recentTargetsRememberFiveAndSkipTheSource() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QDir root(temp.path());
        QStringList dirs;
        for (int i = 0; i < 7; ++i) {
            QVERIFY(root.mkdir(QStringLiteral("d%1").arg(i)));
            dirs << root.absoluteFilePath(QStringLiteral("d%1").arg(i));
        }
        Config cfg;
        // 旧版只存了一个「上次目标」:并进列表。
        cfg.set(QStringLiteral("ui/file/lastCopyTargetDir"), dirs.at(0));
        QCOMPARE(recentTransferTargets(&cfg, root.path()).value(0), clean(dirs.at(0)));

        for (const QString& dir : dirs) rememberTransferTarget(&cfg, dir);
        rememberTransferTarget(&cfg, QDir::toNativeSeparators(dirs.at(4)).toUpper());   // 同一个,换写法
        const QStringList stored = cfg.get(QStringLiteral("ui/file/recentTargetDirs")).toStringList();
        QCOMPARE(stored.size(), 5);
        QCOMPARE(stored.at(0).toLower(), clean(dirs.at(4)).toLower());   // 最近一次在最前,不重复
        QCOMPARE(stored.at(1), clean(dirs.at(6)));
        QCOMPARE(cfg.get(QStringLiteral("ui/file/lastCopyTargetDir")).toString().toLower(),
                 clean(dirs.at(4)).toLower());

        // 来源文件夹与已删除的文件夹不列出;桌面补在后面。
        QVERIFY(QDir(dirs.at(6)).removeRecursively());
        const QStringList shown = recentTransferTargets(&cfg, dirs.at(5));
        QVERIFY(!shown.contains(clean(dirs.at(5))));
        QVERIFY(!shown.contains(clean(dirs.at(6))));
        QVERIFY(shown.contains(clean(dirs.at(3))));
        const QString desktop = clean(QStandardPaths::writableLocation(QStandardPaths::DesktopLocation));
        if (QFileInfo(desktop).isDir()) QVERIFY(shown.contains(desktop, Qt::CaseInsensitive));
    }

    void transferDialogSwitchesBetweenCopyAndMove() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QDir root(temp.path());
        QVERIFY(root.mkdir(QStringLiteral("精选")) && root.mkdir(QStringLiteral("src")));
        TransferDialog::Spec spec;
        spec.names = {QStringLiteral("IMG_2033.HEIC")};
        spec.sourceDir = root.absoluteFilePath(QStringLiteral("src"));
        spec.targets = {root.absoluteFilePath(QStringLiteral("精选"))};
        TransferDialog dialog(spec, ThemeMode::Light);
        auto* accept = part<QPushButton>(&dialog, "transferAccept");
        auto* heading = part<QLabel>(&dialog, "transferHeading");
        QCOMPARE(dialog.windowTitle(), QStringLiteral("复制到文件夹"));
        QCOMPARE(accept->text(), QStringLiteral("复制"));
        QVERIFY(heading->text().contains(QStringLiteral("复制到")));
        QCOMPARE(dialog.targetDir(), clean(root.absoluteFilePath(QStringLiteral("精选"))));
        QVERIFY(accept->isEnabled() && accept->isDefault());
        QCOMPARE(part<QWidget>(&dialog, "transferOps")->accessibleName(), QStringLiteral("复制或移动"));

        part<QPushButton>(&dialog, "transferMove")->click();
        QVERIFY(dialog.isMove());
        QCOMPARE(dialog.windowTitle(), QStringLiteral("移动到文件夹"));
        QCOMPARE(accept->text(), QStringLiteral("移动"));
        QVERIFY(heading->text().contains(QStringLiteral("移动到")));

        // 浏览… 选回来源文件夹:列出并选中,但不能确认。
        dialog.selectTarget(spec.sourceDir);
        QCOMPARE(dialog.targetList()->currentRow(), 0);
        QVERIFY(!accept->isEnabled());
        QVERIFY(part<QLabel>(&dialog, "transferProblem")->isVisibleTo(&dialog));

        // 文件夹在对话框打开期间被删:确认时提示并移出列表。
        const QString gone = root.absoluteFilePath(QStringLiteral("gone"));
        QVERIFY(root.mkdir(QStringLiteral("gone")));
        dialog.selectTarget(gone);
        QVERIFY(QDir(gone).removeRecursively());
        accept->click();
        QVERIFY(dialog.result() != QDialog::Accepted);
        for (int row = 0; row < dialog.targetList()->count(); ++row)
            QVERIFY(dialog.targetList()->item(row)->data(Qt::UserRole).toString() != clean(gone));
    }

    void transferDialogCannotMoveOutOfAnArchive() {
        TransferDialog::Spec spec;
        spec.names = {QStringLiteral("a.png"), QStringLiteral("b.png")};
        spec.sourceDir = QDir::tempPath();
        spec.move = true;
        spec.allowMove = false;
        TransferDialog dialog(spec, ThemeMode::Dark);
        QVERIFY(!dialog.isMove());
        QVERIFY(!part<QPushButton>(&dialog, "transferMove")->isEnabled());
        QVERIFY(part<QLabel>(&dialog, "transferHeading")->text().contains(QStringLiteral("2 个文件")));
        QVERIFY(!part<QPushButton>(&dialog, "transferAccept")->isEnabled());   // 无目标:先浏览
    }

    void conflictDialogOffersAllOnlyWhenMoreRemain() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QDir dir(temp.path());
        const QString existing = writePng(dir, QStringLiteral("old.png"), {160, 120});
        const QString incoming = writePng(dir, QStringLiteral("new.png"), {64, 48});
        ConflictDialog::Spec spec;
        spec.folder = temp.path();
        spec.existing = {QStringLiteral("目标文件夹中已有"), existing, {}, {}};
        spec.incoming = {QStringLiteral("正在复制"), incoming, {}, {}};
        {
            ConflictDialog single(spec, ThemeMode::Light);
            QVERIFY(!part<QPushButton>(&single, "conflictOverwriteAll"));
            QVERIFY(!part<QPushButton>(&single, "conflictKeepAll"));
            QVERIFY(!part<QLabel>(&single, "conflictBody"));
            QVERIFY(part<QPushButton>(&single, "conflictKeepBoth")->isDefault());
            QVERIFY(part<QPushButton>(&single, "conflictOverwrite")->property("janusDangerBtn").toBool());
            // 尺寸在后台读出后补进卡片(先显示大小与时间)。
            QTRY_VERIFY(part<QLabel>(&single, "conflictExistingMeta")->text()
                            .startsWith(QStringLiteral("160×120")));
            QTRY_VERIFY(part<QLabel>(&single, "conflictIncomingMeta")->text()
                            .startsWith(QStringLiteral("64×48")));
            part<QPushButton>(&single, "conflictCancel")->click();
            QCOMPARE(single.choice(), ConflictDialog::Choice::Cancel);
        }
        spec.progress = conflictProgressText(false, 12, 1, 3);
        spec.remaining = 2;
        ConflictDialog batch(spec, ThemeMode::Dark);
        QVERIFY(part<QLabel>(&batch, "conflictBody")->text().contains(QStringLiteral("共 3 个")));
        auto* overwriteAll = part<QPushButton>(&batch, "conflictOverwriteAll");
        QVERIFY(overwriteAll && part<QPushButton>(&batch, "conflictKeepAll"));
        overwriteAll->click();
        QCOMPARE(batch.choice(), ConflictDialog::Choice::Overwrite);
        QVERIFY(batch.applyToAll());
        QCOMPARE(batch.result(), int(QDialog::Accepted));
    }

    void conflictDialogShowsAnInMemoryImage() {
        // 快速另存:右卡是还没写盘的编辑结果,只有尺寸。
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QImage edited(300, 200, QImage::Format_RGB32);
        edited.fill(Qt::red);
        ConflictDialog::Spec spec;
        spec.folder = temp.path();
        spec.existing = {QStringLiteral("目标文件夹中已有"),
                         writePng(QDir(temp.path()), QStringLiteral("img.png")), {}, {}};
        spec.incoming = {QStringLiteral("正在保存"), {}, edited, QStringLiteral("img.png")};
        ConflictDialog dialog(spec, ThemeMode::Light);
        QCOMPARE(part<QLabel>(&dialog, "conflictIncomingName")->text(), QStringLiteral("img.png"));
        QTRY_COMPARE(part<QLabel>(&dialog, "conflictIncomingMeta")->text(), QStringLiteral("300×200"));
        part<QPushButton>(&dialog, "conflictKeepBoth")->click();
        QCOMPARE(dialog.choice(), ConflictDialog::Choice::KeepBoth);
        QVERIFY(!dialog.applyToAll());
    }

    // 对稿用:设 JANUS_SNAP_DIR 时按两套主题截重命名 / 复制到 / 冲突三种框。
    void snapshot() {
        const QString out = qEnvironmentVariable("JANUS_SNAP_DIR");
        if (out.isEmpty()) QSKIP("JANUS_SNAP_DIR 未设置");
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QDir root(temp.path());
        QVERIFY(root.mkdir(QStringLiteral("精选")));
        const QString image = writePng(root, QStringLiteral("IMG_20261012_073518.png"), {640, 480});
        const QString existing = writePng(QDir(root.absoluteFilePath(QStringLiteral("精选"))),
                                          QStringLiteral("IMG_20261012_073518.png"), {480, 640});
        for (ThemeMode mode : {ThemeMode::Light, ThemeMode::Dark}) {
            qApp->setStyleSheet(janus::uikit::generateStyleSheet(mode, ThemeAccent::Viewer));
            qApp->setPalette(janus::uikit::buildPalette(mode, ThemeAccent::Viewer));
            const QString suffix = mode == ThemeMode::Light ? QStringLiteral("light")
                                                            : QStringLiteral("dark");
            const auto save = [&](QDialog& dialog, const QString& name) {
                dialog.show();
                QVERIFY(QTest::qWaitForWindowExposed(&dialog));
                QTest::qWait(300);   // 冲突卡片的后台缩略图
                dialog.grab().save(out + QStringLiteral("/%1-%2.png").arg(name, suffix));
            };
            RenameDialog rename(image, mode);
            save(rename, QStringLiteral("rename"));
            rename.stemEdit()->setText(QStringLiteral("IMG:2033"));
            save(rename, QStringLiteral("rename-invalid"));

            TransferDialog::Spec spec;
            spec.names = {QFileInfo(image).fileName()};
            spec.sourceDir = root.path();
            spec.targets = {root.absoluteFilePath(QStringLiteral("精选")),
                            QStringLiteral("D:/导出/杭州_web")};
            spec.targets += recentTransferTargets(nullptr, root.path());
            TransferDialog transfer(spec, mode);
            save(transfer, QStringLiteral("copyto"));

            ConflictDialog::Spec conflict;
            conflict.folder = root.absoluteFilePath(QStringLiteral("精选"));
            conflict.existing = {QStringLiteral("目标文件夹中已有"), existing, {}, {}};
            conflict.incoming = {QStringLiteral("正在复制"), image, {}, {}};
            conflict.progress = conflictProgressText(false, 12, 1, 3);
            conflict.remaining = 2;
            ConflictDialog box(conflict, mode);
            save(box, QStringLiteral("conflict"));
        }
        qApp->setStyleSheet(janus::uikit::generateStyleSheet(ThemeMode::Light, ThemeAccent::Viewer));
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(FileOpDialogs, FileOpDialogsTest)
#include "FileOpDialogsTest.moc"
