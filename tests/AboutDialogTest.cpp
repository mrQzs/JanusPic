#include "AboutDialog.h"

#include "janus/uikit/ThemeStyleSheet.h"

#include <QtTest>
#include <QApplication>
#include <QFile>
#include <QLabel>
#include <QPushButton>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTextBrowser>
#include <QToolButton>

using janus::plugin::ThemeAccent;
using janus::plugin::ThemeMode;
using janus::ui::AboutDialog;
using janus::ui::AboutInfo;

namespace {

AboutInfo sampleInfo(const QString& licenseDir = QString()) {
    AboutInfo info;
    info.version = QStringLiteral("2.0.0");
    info.platform = QStringLiteral("Windows x64");
    info.qtVersion = QStringLiteral("6.10.1");
    info.pluginsScanned = 26;
    info.pluginsEnabled = 25;
    info.licenseDir = licenseDir;
    return info;
}

// 一行像素均值(金属栏横向渐变 + 拉丝,取整行均值判色族)。
QColor rowAverage(const QImage& img, int y) {
    qint64 r = 0, g = 0, b = 0;
    for (int x = 0; x < img.width(); ++x) {
        const QRgb px = img.pixel(x, y);
        r += qRed(px); g += qGreen(px); b += qBlue(px);
    }
    const int w = std::max(1, img.width());
    return QColor(int(r / w), int(g / w), int(b / w));
}

int goldPixels(const QImage& img) {
    int gold = 0;
    for (int y = 0; y < img.height(); ++y)
        for (int x = 0; x < img.width(); ++x) {
            const QRgb px = img.pixel(x, y);
            const int r = qRed(px), g = qGreen(px), b = qBlue(px);
            if (r > 170 && g > 110 && g < 215 && b < 100 && r > g + 20) ++gold;
        }
    return gold;
}

}  // namespace

// B1-04 关于页:品牌页对话框(金属标题栏 + 金属版 Logo + 字标 / 诗句 / 信息 / 许可)。
class AboutDialogTest : public QObject {
    Q_OBJECT
    QString m_style;
    QPalette m_palette;

    void applyTheme(ThemeMode mode) {
        qApp->setStyleSheet(janus::uikit::generateStyleSheet(mode, ThemeAccent::Viewer));
        qApp->setPalette(janus::uikit::buildPalette(mode, ThemeAccent::Viewer));
    }

private slots:
    void initTestCase() {
        m_style = qApp->styleSheet();
        m_palette = qApp->palette();
    }
    void cleanup() {
        qApp->setStyleSheet(m_style);
        qApp->setPalette(m_palette);
    }

    void showsBrandWordmarkVersionAndPlugins() {
        applyTheme(ThemeMode::Light);
        AboutDialog dialog(sampleInfo(), ThemeMode::Light);
        auto* wordmark = dialog.findChild<QLabel*>(QStringLiteral("aboutWordmark"));
        QVERIFY(wordmark);
        QVERIFY(wordmark->text().contains(QStringLiteral("JanusPic")));
        QVERIFY(wordmark->text().contains(QStringLiteral("双映")));
        auto* version = dialog.findChild<QLabel*>(QStringLiteral("aboutVersion"));
        QVERIFY(version);
        QCOMPARE(version->text(), QStringLiteral("2.0.0 · Windows x64"));
        auto* core = dialog.findChild<QLabel*>(QStringLiteral("aboutCore"));
        QVERIFY(core && core->text().contains(QStringLiteral("Qt 6.10.1")));
        auto* plugins = dialog.findChild<QLabel*>(QStringLiteral("aboutPlugins"));
        QVERIFY(plugins);
        QCOMPARE(plugins->text(), QStringLiteral("已扫描 26 个，25 个已启用"));
        QVERIFY(dialog.findChild<QLabel*>(QStringLiteral("aboutPoem"))
                    ->text().contains(QStringLiteral("A glass for eyes that look")));
        QVERIFY(dialog.windowFlags().testFlag(Qt::FramelessWindowHint));
        QCOMPARE(dialog.width(), 820);
    }

    void hidesPluginRowWithoutCounts() {
        AboutInfo info = sampleInfo();
        info.pluginsScanned = -1;
        AboutDialog dialog(info, ThemeMode::Light);
        QVERIFY(!dialog.findChild<QLabel*>(QStringLiteral("aboutPlugins")));
    }

    void licenseButtonsFollowShippedFiles() {
        // 开发构建没有许可文件:两键置灰并说明原因。
        {
            AboutDialog dialog(sampleInfo(), ThemeMode::Light);
            auto* license = dialog.findChild<QPushButton*>(QStringLiteral("aboutLicense"));
            auto* notice = dialog.findChild<QPushButton*>(QStringLiteral("aboutThirdParty"));
            QVERIFY(license && notice);
            QVERIFY(!license->isEnabled());
            QVERIFY(!notice->isEnabled());
            QVERIFY(!license->toolTip().isEmpty());
        }
        // 发行包根目录有 LICENSE / LICENSING.md:可点,在应用内查看文本。
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QFile license(dir.filePath(QStringLiteral("LICENSE")));
        QVERIFY(license.open(QIODevice::WriteOnly));
        license.write("Apache License\nVersion 2.0, January 2004\n");
        license.close();
        QFile notice(dir.filePath(QStringLiteral("LICENSING.md")));
        QVERIFY(notice.open(QIODevice::WriteOnly));
        notice.write("# JanusPic licensing\n\nGPL-3.0-or-later parts.\n");
        notice.close();

        AboutDialog dialog(sampleInfo(dir.path()), ThemeMode::Light);
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        auto* licenseBtn = dialog.findChild<QPushButton*>(QStringLiteral("aboutLicense"));
        QVERIFY(licenseBtn && licenseBtn->isEnabled());
        licenseBtn->click();
        auto* viewer = dialog.findChild<QDialog*>(QStringLiteral("aboutLicenseViewer"));
        QVERIFY(viewer);
        QTRY_VERIFY(viewer->isVisible());
        auto* text = viewer->findChild<QTextBrowser*>(QStringLiteral("aboutLicenseText"));
        QVERIFY(text);
        QVERIFY(text->toPlainText().contains(QStringLiteral("Apache License")));
        viewer->close();

        auto* noticeBtn = dialog.findChild<QPushButton*>(QStringLiteral("aboutThirdParty"));
        QVERIFY(noticeBtn && noticeBtn->isEnabled());
        noticeBtn->click();
        QTRY_VERIFY([&] {
            for (auto* v : dialog.findChildren<QDialog*>(QStringLiteral("aboutLicenseViewer")))
                if (v->isVisible()) {
                    auto* t = v->findChild<QTextBrowser*>(QStringLiteral("aboutLicenseText"));
                    return t && t->toPlainText().contains(QStringLiteral("GPL-3.0-or-later"))
                        && !t->toPlainText().contains(QStringLiteral("# JanusPic"));   // 按 Markdown 渲染
                }
            return false;
        }());
    }

    void updateLinkRequestsCheck() {
        AboutDialog dialog(sampleInfo(), ThemeMode::Light);
        QSignalSpy spy(&dialog, &AboutDialog::checkUpdatesRequested);
        auto* update = dialog.findChild<QLabel*>(QStringLiteral("aboutUpdate"));
        QVERIFY(update);
        QVERIFY(update->text().contains(QStringLiteral("检查更新")));
        emit update->linkActivated(QStringLiteral("#update"));
        QCOMPARE(spy.count(), 1);
    }

    void closeButtonsAndEscapeClose() {
        {
            AboutDialog dialog(sampleInfo(), ThemeMode::Light);
            dialog.show();
            QVERIFY(QTest::qWaitForWindowExposed(&dialog));
            dialog.findChild<QToolButton*>(QStringLiteral("aboutCloseBtn"))->click();
            QVERIFY(!dialog.isVisible());
        }
        {
            AboutDialog dialog(sampleInfo(), ThemeMode::Light);
            dialog.show();
            QVERIFY(QTest::qWaitForWindowExposed(&dialog));
            dialog.findChild<QPushButton*>(QStringLiteral("aboutClose"))->click();
            QVERIFY(!dialog.isVisible());
        }
        {
            AboutDialog dialog(sampleInfo(), ThemeMode::Light);
            dialog.show();
            QVERIFY(QTest::qWaitForWindowExposed(&dialog));
            QTest::keyClick(&dialog, Qt::Key_Escape);
            QVERIFY(!dialog.isVisible());
        }
    }

    // 金属版 Logo(208px,金边像素);标题栏本主题品牌色金属:绿白青、红黑绯。
    void rendersMetalLogoAndThemedTitleBar() {
        const QByteArray snapDir = qgetenv("JANUS_SNAP_DIR");
        for (ThemeMode mode : {ThemeMode::Light, ThemeMode::Dark}) {
            applyTheme(mode);
            AboutDialog dialog(sampleInfo(), mode);
            dialog.show();
            QVERIFY(QTest::qWaitForWindowExposed(&dialog));
            auto* logo = dialog.findChild<QWidget*>(QStringLiteral("aboutLogo"));
            QVERIFY(logo && logo->isVisible());
            QCOMPARE(logo->size(), QSize(208, 208));
            const QImage logoImg = logo->grab().toImage().convertToFormat(QImage::Format_RGB32);
            QVERIFY2(goldPixels(logoImg) * 400 > logoImg.width() * logoImg.height(),
                     "金属版 Logo 应带金边");

            auto* bar = dialog.findChild<QWidget*>(QStringLiteral("aboutTitleBar"));
            QVERIFY(bar);
            const QImage barImg = bar->grab().toImage().convertToFormat(QImage::Format_RGB32);
            const QColor avg = rowAverage(barImg, barImg.height() / 2);
            if (mode == ThemeMode::Light)
                QVERIFY2(avg.blue() > 200 && avg.green() > 170 && avg.red() < 140,
                         qPrintable(QStringLiteral("绿白标题栏应为金属青,实为 %1").arg(avg.name())));
            else
                QVERIFY2(avg.red() > 140 && avg.green() < 50,
                         qPrintable(QStringLiteral("红黑标题栏应为金属绯,实为 %1").arg(avg.name())));
            if (!snapDir.isEmpty())
                dialog.grab().save(QString::fromLocal8Bit(snapDir)
                                   + (mode == ThemeMode::Light ? QStringLiteral("/about-light.png")
                                                               : QStringLiteral("/about-dark.png")));
        }
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(AboutDialog, AboutDialogTest)
#include "AboutDialogTest.moc"
