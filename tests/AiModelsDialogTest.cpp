// B7-T1 AI 模型管理页:各行状态与按钮、残留清理、删除后变回未安装。不联网,下载路径不在这里测。
#include "AiDeviceDialog.h"
#include "AiModelsDialog.h"

#include <QtTest>
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QTemporaryDir>
#include <QTimer>

using namespace janus::ai;

namespace {
void sized(const QString& path, qint64 size) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (f.open(QIODevice::WriteOnly)) f.resize(size);
}
QString chip(QWidget& dlg, int row) {
    auto* widget = dlg.findChild<QWidget*>(QStringLiteral("aiModelRow%1").arg(row));
    auto* label = widget ? widget->findChild<QLabel*>(QStringLiteral("aiModelChip")) : nullptr;
    return label ? label->text() : QString();
}
}  // namespace

class AiModelsDialogTest final : public QObject {
    Q_OBJECT
private slots:
    void rowsFollowFilesOnDisk() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        setModelRoot(tmp.path());
        for (const auto& asset : runtimeSpec().files)
            sized(QFileInfo(runtimePath()).absolutePath() + QLatin1Char('/') + asset.fileName, asset.size);
        sized(modelPath(ModelId::SuperResolution), modelSpec(ModelId::SuperResolution).asset.size);
        sized(modelPath(ModelId::PortraitMatting), 1000);
        sized(tmp.filePath(QStringLiteral("runtime-download.zip")), 10);

        QString chosenRoot = QStringLiteral("untouched");
        ai_models::AiModelsDialog dlg([&](const QString& root) { chosenRoot = root; }, {});
        // 行号:0 运行库,1 通用复杂背景,2 人像发丝,3 超分,4 消除。
        QCOMPARE(chip(dlg, 0), QStringLiteral("就绪"));
        QCOMPARE(chip(dlg, 1), QStringLiteral("未安装"));
        QCOMPARE(chip(dlg, 2), QStringLiteral("已损坏"));
        QCOMPARE(chip(dlg, 3), QStringLiteral("就绪"));
        QVERIFY(dlg.findChild<QPushButton*>(QStringLiteral("aiModelRetry2")));
        QVERIFY(dlg.findChild<QPushButton*>(QStringLiteral("aiModelRemove2")));
        QVERIFY(dlg.findChild<QPushButton*>(QStringLiteral("aiModelDownload4")));
        QVERIFY(!dlg.findChild<QPushButton*>(QStringLiteral("aiModelDownload0")));   // 运行库随模型一起下
        QCOMPARE(chip(dlg, 5), QStringLiteral("未安装"));   // 显卡加速运行库:可选,下载前要同意微软条款
        QVERIFY(dlg.findChild<QPushButton*>(QStringLiteral("aiModelDownload5")));
        auto* location = dlg.findChild<QLabel*>(QStringLiteral("aiModelsLocation"));
        QVERIFY(location);
        QCOMPARE(location->toolTip(), QDir::toNativeSeparators(tmp.path()));
        QVERIFY(location->text().contains(QFileInfo(tmp.path()).fileName()));

        auto* clean = dlg.findChild<QPushButton*>(QStringLiteral("aiModelsClean"));
        QVERIFY(clean);
        QVERIFY(!clean->isHidden());
        clean->click();
        QVERIFY(clean->isHidden());
        QVERIFY(!QFileInfo::exists(tmp.filePath(QStringLiteral("runtime-download.zip"))));

        QTimer::singleShot(0, &dlg, [] {
            if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget()))
                box->button(QMessageBox::Ok)->click();
        });
        dlg.findChild<QPushButton*>(QStringLiteral("aiModelRemove3"))->click();
        QCOMPARE(chip(dlg, 3), QStringLiteral("未安装"));
        QVERIFY(!QFileInfo::exists(modelPath(ModelId::SuperResolution)));
        QCOMPARE(chosenRoot, QStringLiteral("untouched"));
        setModelRoot(QString());
    }

    // B7-T3 推理设备页:上次显卡出错 → 顶部提示已回退;选「只用 CPU」写回偏好。
    void deviceDialogShowsFallbackAndSavesChoice() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        setModelRoot(tmp.path());
        const QByteArray saved = qgetenv("JANUS_AI_DEVICE");
        setDevicePreference({});
        DeviceStatus failed;
        failed.valid = true;
        failed.adapter = 0;
        failed.adapterName = QStringLiteral("Test GPU");
        failed.error = QStringLiteral("... 887A0005 ...");
        failed.when = QDateTime::currentDateTime();
        recordDeviceStatus(failed);
        DevicePreference chosen;
        ai_models::AiDeviceDialog dlg([&](const DevicePreference& p) { chosen = p; }, {});
        auto* alert = dlg.findChild<QWidget*>(QStringLiteral("aiDeviceAlert"));
        QVERIFY(alert && !alert->isHidden());
        auto* alertText = alert->findChild<QLabel*>();
        QVERIFY(alertText && alertText->text().contains(QStringLiteral("设备已移除 · 887A0005")));
        QVERIFY(dlg.findChild<QWidget*>(QStringLiteral("aiDeviceAuto")));
        auto* cpu = dlg.findChild<QRadioButton*>(QStringLiteral("aiDeviceCpuRadio"));
        QVERIFY(cpu);
        cpu->click();
        QCOMPARE(chosen.kind, DeviceKind::Cpu);
        QCOMPARE(devicePreference().kind, DeviceKind::Cpu);
        QVERIFY(dlg.diagnostics().contains(QStringLiteral("Preference: cpu")));
        QVERIFY(!dlg.diagnostics().contains(tmp.path()));   // 诊断信息里不带路径
        qputenv("JANUS_AI_DEVICE", saved);
        setModelRoot(QString());
    }
};

QTEST_MAIN(AiModelsDialogTest)
#include "AiModelsDialogTest.moc"
