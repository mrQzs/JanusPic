// F11 片1:自绘 UrlOpenDialog(替换 QInputDialog)——输入态契约:
// objectName 钉子 / URL 即时校验驱动主钮 / 剪贴板粘贴钮 / 预填 / Enter=主钮。
// 对话框为 ui/src 私有控件,直接编译其源(校验复用 UrlImageFetcher 静态口径)。

#include "UrlOpenDialog.h"

#include "janus/base/ConfigStore.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest/QtTest>

using janus::ui::UrlOpenDialog;

namespace {

// IConfigStore 内存桩(仓内惯例:各测试文件内联)。
class FakeConfig final : public janus::base::IConfigStore {
public:
    QVariant get(const QString& k, const QVariant& d = {}) const override {
        return v.value(k, d);
    }
    void set(const QString& k, const QVariant& val) override { v.insert(k, val); }
    void remove(const QString& k) override { v.remove(k); }
    void sync() override {}
    QHash<QString, QVariant> v;
};

}  // namespace

class OpenUrlDialogTest : public QObject {
    Q_OBJECT
private slots:
    void cleanup() { QApplication::clipboard()->clear(); }

    void defaultsAndObjectNames() {
        UrlOpenDialog dlg;
        QCOMPARE(dlg.objectName(), QStringLiteral("urlOpenDialog"));
        QVERIFY(dlg.isModal());
        auto* input = dlg.findChild<QLineEdit*>(QStringLiteral("urlOpenInput"));
        auto* paste = dlg.findChild<QPushButton*>(QStringLiteral("urlOpenPaste"));
        auto* cancel = dlg.findChild<QPushButton*>(QStringLiteral("urlOpenCancel"));
        auto* primary = dlg.findChild<QPushButton*>(QStringLiteral("urlOpenPrimary"));
        QVERIFY(input && paste && cancel && primary);
        QVERIFY(input->text().isEmpty());
        QVERIFY(!primary->isEnabled());          // 空输入:主钮禁用
        QVERIFY(primary->isDefault());           // Enter=主钮
        QCOMPARE(primary->text(), QStringLiteral("下载并打开"));
        // B3-14:格式指引并进副题(「支持 http / https」),不再单列一行。
        bool hintFound = false;
        for (auto* l : dlg.findChildren<QLabel*>())
            if (l->text().contains(QStringLiteral("http / https"))) hintFound = true;
        QVERIFY(hintFound);
    }

    void typingValidatesLive() {
        UrlOpenDialog dlg;
        dlg.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dlg));
        auto* input = dlg.findChild<QLineEdit*>(QStringLiteral("urlOpenInput"));
        auto* primary = dlg.findChild<QPushButton*>(QStringLiteral("urlOpenPrimary"));
        QTest::keyClicks(input, QStringLiteral("https://a.example/x.jpg"));
        QVERIFY(primary->isEnabled());
        input->clear();
        QVERIFY(!primary->isEnabled());
        QTest::keyClicks(input, QStringLiteral("ftp://a.example/x.jpg"));
        QVERIFY(!primary->isEnabled());          // 协议准入同 looksLikeSupportedUrl
        input->setText(QStringLiteral("file:///c:/pic.png"));
        QVERIFY(primary->isEnabled());           // file:// 放行(测试缝口径一致)
        // 片1复核低5/中2:即时校验边界钉子。
        input->setText(QStringLiteral("   "));
        QVERIFY(!primary->isEnabled());          // 纯空白
        input->setText(QStringLiteral("http:/image.png"));
        QVERIFY(!primary->isEnabled());          // QUrl 认合法但无主机 → 拒
        input->setText(QStringLiteral("http://a b.example/x.png"));
        QVERIFY(!primary->isEnabled());          // 内部空格(StrictMode 拒)
        input->setText(QStringLiteral("http://a.example/%zz.png"));
        QVERIFY(!primary->isEnabled());          // 非法 % 转义
        input->setText(QStringLiteral("https://例子.测试/图.png"));
        QVERIFY(primary->isEnabled());           // IDN → punycode 合法放行
        input->setText(QStringLiteral("file://"));
        QVERIFY(!primary->isEnabled());          // file 无本地路径
    }

    void enterTriggersDownloadRequested() {
        // 片1复核低3:输入框内 Return 走 default 按钮真实链路。
        UrlOpenDialog dlg;
        dlg.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dlg));
        auto* input = dlg.findChild<QLineEdit*>(QStringLiteral("urlOpenInput"));
        QSignalSpy req(&dlg, &UrlOpenDialog::downloadRequested);
        QTest::keyClicks(input, QStringLiteral("https://a.example/x.jpg"));
        QTest::keyClick(input, Qt::Key_Return);
        QCOMPARE(req.count(), 1);
        QVERIFY(dlg.isVisible());
        // 无效输入时 Return 不触发(主钮禁用)。
        input->setText(QStringLiteral("http:/nohost.png"));
        QTest::keyClick(input, Qt::Key_Return);
        QCOMPARE(req.count(), 1);
    }

    void presetPrefillsAndUrlTrims() {
        UrlOpenDialog dlg;
        dlg.setUrl(QStringLiteral("  https://a.example/p.png  "));
        auto* input = dlg.findChild<QLineEdit*>(QStringLiteral("urlOpenInput"));
        auto* primary = dlg.findChild<QPushButton*>(QStringLiteral("urlOpenPrimary"));
        QVERIFY(primary->isEnabled());
        QCOMPARE(dlg.url(), QStringLiteral("https://a.example/p.png"));   // trim 口径
        QVERIFY(input->text().contains(QStringLiteral("a.example")));
        // 片1复核低4:预填全选(直接改打即覆盖);空预填清上次输入(重开=白纸)。
        QCOMPARE(input->selectedText(), input->text());
        dlg.setUrl(QString());
        QVERIFY(input->text().isEmpty());
        QVERIFY(!primary->isEnabled());
    }

    void pasteButtonFillsFromClipboard() {
        UrlOpenDialog dlg;
        dlg.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dlg));
        QApplication::clipboard()->setText(
            QStringLiteral("https://img.example/z.webp"));
        auto* paste = dlg.findChild<QPushButton*>(QStringLiteral("urlOpenPaste"));
        auto* input = dlg.findChild<QLineEdit*>(QStringLiteral("urlOpenInput"));
        auto* primary = dlg.findChild<QPushButton*>(QStringLiteral("urlOpenPrimary"));
        QTest::mouseClick(paste, Qt::LeftButton);
        QCOMPARE(input->text(), QStringLiteral("https://img.example/z.webp"));
        QVERIFY(primary->isEnabled());
        QVERIFY(input->hasFocus());              // 设计:粘贴后聚焦输入框
    }

    void primaryEmitsDownloadRequestedNotAccept() {
        // 片2:主钮不再直接 accept——发 downloadRequested,对话框原地等
        // 宿主受理进加载态;底部取消仍 reject。
        UrlOpenDialog dlg;
        dlg.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dlg));
        dlg.setUrl(QStringLiteral("https://a.example/x.jpg"));
        QSignalSpy acc(&dlg, &QDialog::accepted);
        QSignalSpy rej(&dlg, &QDialog::rejected);
        QSignalSpy req(&dlg, &UrlOpenDialog::downloadRequested);
        auto* primary = dlg.findChild<QPushButton*>(QStringLiteral("urlOpenPrimary"));
        QTest::mouseClick(primary, Qt::LeftButton);
        QCOMPARE(req.count(), 1);
        QCOMPARE(req.takeFirst().at(0).toString(),
                 QStringLiteral("https://a.example/x.jpg"));
        QCOMPARE(acc.count(), 0);
        QVERIFY(dlg.isVisible());
        auto* cancel = dlg.findChild<QPushButton*>(QStringLiteral("urlOpenCancel"));
        QTest::mouseClick(cancel, Qt::LeftButton);
        QCOMPARE(rej.count(), 1);
    }

    void loadingStateContract() {
        // 片2:加载卡显隐/主钮压暗/确定与不确定进度/字节读数/卡内取消回输入。
        UrlOpenDialog dlg;
        dlg.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dlg));
        dlg.setUrl(QStringLiteral("https://a.example/x.jpg"));
        auto* box = dlg.findChild<QWidget*>(QStringLiteral("urlOpenLoading"));
        auto* bar = dlg.findChild<QProgressBar*>(QStringLiteral("urlOpenProgress"));
        auto* bytes = dlg.findChild<QLabel*>(QStringLiteral("urlOpenBytes"));
        auto* primary = dlg.findChild<QPushButton*>(QStringLiteral("urlOpenPrimary"));
        QVERIFY(box && bar && bytes && primary);
        QVERIFY(box->isHidden());                 // 输入态无加载卡
        dlg.enterLoading();
        QVERIFY(!box->isHidden());
        QVERIFY(!primary->isEnabled());           // 加载中主钮压暗
        QCOMPARE(bar->maximum(), 0);              // 复核修正:总长未知先不确定型
        const qint64 total = qint64(2.4 * 1024 * 1024);   // 2.4 MB
        dlg.setProgress(total / 2, total);
        QCOMPARE(bar->value(), 50);
        QVERIFY(bytes->text().contains(QStringLiteral("1.2")));
        QVERIFY(bytes->text().contains(QStringLiteral("2.4")));
        dlg.setProgress(512, 0);                  // 长度未知 → 不确定型
        QCOMPARE(bar->maximum(), 0);
        // B3-14:底部「取消下载」——发 cancelRequested + 回输入态,不关框。
        QSignalSpy cancelSpy(&dlg, &UrlOpenDialog::cancelRequested);
        auto* cancelLoad =
            dlg.findChild<QPushButton*>(QStringLiteral("urlOpenCancel"));
        QVERIFY(cancelLoad);
        QCOMPARE(cancelLoad->text(), QStringLiteral("取消下载"));
        QTest::mouseClick(cancelLoad, Qt::LeftButton);
        QCOMPARE(cancelSpy.count(), 1);
        QVERIFY(box->isHidden());
        QVERIFY(primary->isEnabled());
        QVERIFY(dlg.isVisible());                 // 卡内取消不关框
    }

    void rejectDuringLoadingEmitsCancel() {
        UrlOpenDialog dlg;
        dlg.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dlg));
        dlg.setUrl(QStringLiteral("https://a.example/x.jpg"));
        dlg.enterLoading();
        QSignalSpy cancelSpy(&dlg, &UrlOpenDialog::cancelRequested);
        QSignalSpy rej(&dlg, &QDialog::rejected);
        QTest::keyClick(&dlg, Qt::Key_Escape);    // 设计:关框同时取消下载
        QCOMPARE(cancelSpy.count(), 1);
        QCOMPARE(rej.count(), 1);
    }

    void successCardShowsThumbAndMeta() {
        // 片3:showSuccess 停留成功卡(缩略/文件名/格式·尺寸·大小),
        // 主钮变「打开图片」,点击才关框。
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        QImage img(80, 60, QImage::Format_RGB32);
        img.fill(QColor(20, 160, 220));
        const QString p = QDir(tmp.path()).absoluteFilePath(
            QStringLiteral("aurora.png"));
        QVERIFY(img.save(p, "PNG"));

        UrlOpenDialog dlg;
        dlg.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dlg));
        dlg.setUrl(QStringLiteral("https://a.example/aurora.png"));
        dlg.enterLoading();
        dlg.showSuccess(p);
        auto* box = dlg.findChild<QWidget*>(QStringLiteral("urlOpenSuccess"));
        auto* name = dlg.findChild<QLabel*>(QStringLiteral("urlOpenOkName"));
        auto* meta = dlg.findChild<QLabel*>(QStringLiteral("urlOpenOkMeta"));
        auto* thumb = dlg.findChild<QLabel*>(QStringLiteral("urlOpenThumb"));
        auto* primary =
            dlg.findChild<QPushButton*>(QStringLiteral("urlOpenPrimary"));
        QVERIFY(box && !box->isHidden());
        QCOMPARE(name->text(), QStringLiteral("aurora.png"));
        QVERIFY(meta->text().contains(QStringLiteral("PNG")));
        QVERIFY(meta->text().contains(QStringLiteral("80 × 60")));
        QVERIFY(!thumb->pixmap().isNull());
        QCOMPARE(primary->text(), QStringLiteral("打开图片"));
        QSignalSpy acc(&dlg, &QDialog::accepted);
        QTest::mouseClick(primary, Qt::LeftButton);
        QCOMPARE(acc.count(), 1);
    }

    void failureKindsShowDistinctCards() {
        // 片3:三分型卡——network(重试可见+主钮「重试」)/not-image/
        // unsupported(带后缀,主钮维持「下载并打开」);取消静默回输入。
        UrlOpenDialog dlg;
        dlg.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dlg));
        dlg.setUrl(QStringLiteral("https://a.example/x.jpg"));
        auto* box = dlg.findChild<QWidget*>(QStringLiteral("urlOpenError"));
        auto* title = dlg.findChild<QLabel*>(QStringLiteral("urlOpenErrTitle"));
        auto* body = dlg.findChild<QLabel*>(QStringLiteral("urlOpenErrBody"));
        auto* retry = dlg.findChild<QPushButton*>(QStringLiteral("urlOpenRetry"));
        auto* primary =
            dlg.findChild<QPushButton*>(QStringLiteral("urlOpenPrimary"));
        QVERIFY(box && title && body && retry && primary);

        dlg.enterLoading();
        dlg.showFailure(0, QStringLiteral("连接超时"), QString());   // Network
        QVERIFY(!box->isHidden());
        QVERIFY(title->text().contains(QStringLiteral("下载失败")));
        QVERIFY(body->text().contains(QStringLiteral("连接超时")));
        QVERIFY(retry->isHidden());               // B3-14:重试只在主按钮上
        QCOMPARE(primary->text(), QStringLiteral("重试"));
        QSignalSpy req(&dlg, &UrlOpenDialog::downloadRequested);
        QTest::mouseClick(primary, Qt::LeftButton);
        QCOMPARE(req.count(), 1);

        dlg.enterLoading();
        dlg.showFailure(1, QStringLiteral("不是图片"), QString());   // NotImage
        QVERIFY(title->text().contains(QStringLiteral("这不是图片文件")));
        QVERIFY(retry->isHidden());
        QCOMPARE(primary->text(), QStringLiteral("重试"));   // B3-14

        dlg.enterLoading();
        dlg.showFailure(2, QStringLiteral("未启用解码器"),
                        QStringLiteral("HEIC"));                     // Unsupported
        QVERIFY(title->text().contains(QStringLiteral("格式不受支持")));
        QVERIFY(body->text().contains(QStringLiteral("HEIC")));

        dlg.enterLoading();
        dlg.showFailure(3, QStringLiteral("已取消"), QString());     // Cancelled
        QVERIFY(box->isHidden());                    // 静默回输入,无卡
        QVERIFY(primary->isEnabled());

        // 错误态下改 URL → 自动回输入态(清卡,设计 §12)。
        dlg.enterLoading();
        dlg.showFailure(0, QStringLiteral("x"), QString());
        QVERIFY(!box->isHidden());
        auto* input = dlg.findChild<QLineEdit*>(QStringLiteral("urlOpenInput"));
        QTest::keyClicks(input, QStringLiteral("2"));
        QVERIFY(box->isHidden());
    }

    void recentUrlsListAndPersistence() {
        // 片4:最近网址——预置显示/点击回填不提交/成功去重置顶上限5/清除。
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        FakeConfig cfg;
        cfg.set(QStringLiteral("ui/openUrl/recentUrls"),
                QStringList{QStringLiteral("https://a.example/1.png"),
                            QStringLiteral("https://a.example/2.png")});
        UrlOpenDialog dlg(&cfg);
        dlg.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dlg));
        auto* box = dlg.findChild<QWidget*>(QStringLiteral("urlOpenRecent"));
        QVERIFY(box && !box->isHidden());
        auto rows = box->findChildren<QPushButton*>(
            QStringLiteral("urlOpenRecentRow"));
        QCOMPARE(rows.size(), 2);
        QSignalSpy req(&dlg, &UrlOpenDialog::downloadRequested);
        QTest::mouseClick(rows.at(0), Qt::LeftButton);   // 回填不提交
        QCOMPARE(dlg.url(), QStringLiteral("https://a.example/1.png"));
        QCOMPARE(req.count(), 0);

        // 成功下载 → 去重置顶 + 上限 5。先塞满 5 条再成功一条旧的。
        cfg.set(QStringLiteral("ui/openUrl/recentUrls"),
                QStringList{QStringLiteral("u1"), QStringLiteral("u2"),
                            QStringLiteral("u3"), QStringLiteral("u4"),
                            QStringLiteral("u5")});
        QImage img(8, 8, QImage::Format_RGB32);
        img.fill(Qt::green);
        const QString p =
            QDir(tmp.path()).absoluteFilePath(QStringLiteral("r.png"));
        QVERIFY(img.save(p, "PNG"));
        dlg.setUrl(QStringLiteral("u3"));
        // u3 非法 URL 主钮禁用,但 enterLoading/showSuccess 是宿主驱动流,
        // 直接走以验记录口径。
        dlg.enterLoading();
        dlg.showSuccess(p);
        const QStringList after =
            cfg.get(QStringLiteral("ui/openUrl/recentUrls")).toStringList();
        QCOMPARE(after.size(), 5);                        // 上限
        QCOMPARE(after.first(), QStringLiteral("u3"));    // 置顶
        QCOMPARE(after.count(QStringLiteral("u3")), 1);   // 去重

        // 加载态不显示最近列表(设计 §8:仅 idle)。
        dlg.setUrl(QStringLiteral("https://a.example/x.png"));
        dlg.enterLoading();
        QVERIFY(box->isHidden());
        dlg.returnToInput();
        QVERIFY(!box->isHidden());

        // 清除入口。
        auto* clearBtn = dlg.findChild<QPushButton*>(
            QStringLiteral("urlOpenRecentClear"));
        QVERIFY(clearBtn);
        QTest::mouseClick(clearBtn, Qt::LeftButton);
        QVERIFY(!cfg.v.contains(QStringLiteral("ui/openUrl/recentUrls")));
        QVERIFY(box->isHidden());                         // 空列表隐藏
    }

    void keepCopySavesByteIdentical() {
        // 片4:勾选「保留副本」→ 成功后字节原样落注入目录,冲突让位命名;
        // 未勾不落盘;copyKept 带实际路径。
        QTemporaryDir in;
        QTemporaryDir out;
        QVERIFY(in.isValid() && out.isValid());
        QImage img(12, 10, QImage::Format_RGB32);
        img.fill(QColor(200, 30, 60));
        const QString p =
            QDir(in.path()).absoluteFilePath(QStringLiteral("keep.png"));
        QVERIFY(img.save(p, "PNG"));

        UrlOpenDialog dlg;
        dlg.setKeepCopyDir(out.path());
        auto* keep = dlg.findChild<QCheckBox*>(QStringLiteral("urlOpenKeepCopy"));
        QVERIFY(keep);
        QVERIFY(!keep->isChecked());                      // 默认不勾(设计 §9)
        dlg.setUrl(QStringLiteral("https://a.example/keep.png"));
        dlg.enterLoading();
        dlg.showSuccess(p);                               // 未勾:不落盘
        QVERIFY(QDir(out.path())
                    .entryList(QDir::Files | QDir::NoDotAndDotDot)
                    .isEmpty());

        keep->setChecked(true);
        QSignalSpy kept(&dlg, &UrlOpenDialog::copyKept);
        // 复核修正:目录不存在自动 mkpath(注入不存在子目录验证)。
        dlg.setKeepCopyDir(QDir(out.path()).absoluteFilePath(
            QStringLiteral("sub/dir")));
        // 确认轮修正(中):连发两份**不等待**——选名+创建同在 worker,
        // 碰撞由 QFile::copy 不覆盖语义原子让位,两份必不同名(TOCTOU 钉子)。
        dlg.enterLoading();
        dlg.showSuccess(p);
        dlg.enterLoading();
        dlg.showSuccess(p);
        QTRY_COMPARE(kept.count(), 2);
        const QString d0 = kept.at(0).at(0).toString();
        const QString d1 = kept.at(1).at(0).toString();
        QVERIFY(d0.contains(QStringLiteral("sub/dir")));
        QVERIFY2(d0 != d1, qPrintable(d0));
        QFile a(p), b(d0);
        QVERIFY(a.open(QIODevice::ReadOnly) && b.open(QIODevice::ReadOnly));
        QCOMPARE(a.readAll(), b.readAll());               // 字节原样
        QCOMPARE(dlg.successFileName(), QStringLiteral("keep.png"));
    }

    void visibleInputIgnoresExternalFinish() {
        // 复核修正(中):可见**输入态**收到外部(粘贴路由)fetched 旁路
        // 不得误 accept 丢用户编辑;错误态同理。
        UrlOpenDialog dlg;
        dlg.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dlg));
        dlg.setUrl(QStringLiteral("https://a.example/editing.png"));
        QSignalSpy acc(&dlg, &QDialog::accepted);
        dlg.finishSuccess();                       // 非 Loading:忽略
        QCOMPARE(acc.count(), 0);
        QVERIFY(dlg.isVisible());
        dlg.enterLoading();
        dlg.showFailure(0, QStringLiteral("x"), QString());   // 错误态
        dlg.finishSuccess();
        QCOMPARE(acc.count(), 0);
    }

    void rejectResetsResultCards() {
        // 复核修正(中):错误/成功态关框复位——重开同 URL(setText 不触发
        // textChanged)不得复现旧卡。
        UrlOpenDialog dlg;
        dlg.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dlg));
        dlg.setUrl(QStringLiteral("https://a.example/x.png"));
        dlg.enterLoading();
        dlg.showFailure(0, QStringLiteral("boom"), QString());
        auto* box = dlg.findChild<QWidget*>(QStringLiteral("urlOpenError"));
        QVERIFY(!box->isHidden());
        QTest::keyClick(&dlg, Qt::Key_Escape);   // reject 为 protected,走真实键路
        dlg.setUrl(QStringLiteral("https://a.example/x.png"));   // 同值预填
        dlg.show();
        QVERIFY(box->isHidden());                  // 旧错误卡不复现
    }

    void recentUrlStripsCredentials() {
        // 复核修正(中):最近网址剥 user-info/fragment(凭据泄露面);
        // query 保留(签名 URL 可用性,记录在案)。
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        QImage img(8, 8, QImage::Format_RGB32);
        img.fill(Qt::blue);
        const QString p =
            QDir(tmp.path()).absoluteFilePath(QStringLiteral("c.png"));
        QVERIFY(img.save(p, "PNG"));
        FakeConfig cfg;
        UrlOpenDialog dlg(&cfg);
        dlg.setUrl(QStringLiteral(
            "https://user:secret@img.example/a.png?sig=tok#frag"));
        dlg.enterLoading();
        dlg.showSuccess(p);
        const QStringList urls =
            cfg.get(QStringLiteral("ui/openUrl/recentUrls")).toStringList();
        QCOMPARE(urls.size(), 1);
        QVERIFY(!urls.first().contains(QStringLiteral("secret")));
        QVERIFY(!urls.first().contains(QStringLiteral("frag")));
        QVERIFY(urls.first().contains(QStringLiteral("sig=tok")));
    }

    void finishSuccessAccepts() {
        UrlOpenDialog dlg;
        dlg.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dlg));
        dlg.setUrl(QStringLiteral("https://a.example/x.jpg"));
        dlg.enterLoading();
        QSignalSpy acc(&dlg, &QDialog::accepted);
        dlg.finishSuccess();
        QCOMPARE(acc.count(), 1);
        QVERIFY(!dlg.isLoading());
    }

    void escapeRejects() {
        UrlOpenDialog dlg;
        dlg.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dlg));
        QSignalSpy rej(&dlg, &QDialog::rejected);
        QTest::keyClick(&dlg, Qt::Key_Escape);
        QCOMPARE(rej.count(), 1);
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(OpenUrlDialog, OpenUrlDialogTest)
#include "OpenUrlDialogTest.moc"
