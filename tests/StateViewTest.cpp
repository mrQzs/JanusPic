#include "StateView.h"
#include "ThumbnailLoader.h"
#include "ImageSourceTestSupport.h"

#include "janus/core/CoreContext.h"
#include "janus/uikit/ThemeStyleSheet.h"
#include "janus/uikit/ThemeTokens.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/base/ThreadPoolTuning.h"
#include "janus/plugin/IThemeService.h"
#include "janus/plugin/ServiceLocator.h"

#include <QDir>
#include <QFile>
#include <QFrame>
#include <QLabel>
#include <QLocale>
#include <QProgressBar>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalSpy>
#include <QScopeGuard>
#include <QSemaphore>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QtTest/QtTest>
#include <atomic>
#include <limits>
#include <memory>

using namespace janus::ui;

namespace {
class FakeTheme : public janus::plugin::IThemeService {
public:
    janus::plugin::ThemeMode   mode()   const override { return janus::plugin::ThemeMode::Light; }
    janus::plugin::ThemeAccent accent() const override { return janus::plugin::ThemeAccent::Viewer; }
    void setMode(janus::plugin::ThemeMode) override {}
    void setAccent(janus::plugin::ThemeAccent) override {}
    // 每 token 返回可区分颜色,供样式测试断言"用对了 token"(如错误框须用可读
    // 主文本色 Text 而非极淡 TextFaint,F21 手测暴露的可读性回归)。
    QColor color(janus::plugin::ThemeToken t) const override {
        return QColor(int(t) * 9 % 200 + 20, 0x50, 0x60);
    }
};

// 片2 徽标像素断言专用(复核低4):FakeTheme 相邻 token 色距小于容差
// (Surface/Danger 仅差 7),断言恒真假阳性——徽标用例换大色距 token。
class ProbeTheme : public FakeTheme {
public:
    QColor color(janus::plugin::ThemeToken t) const override {
        using janus::plugin::ThemeToken;
        switch (t) {
        case ThemeToken::Surface:        return QColor(255, 255, 255);
        case ThemeToken::Danger:         return QColor(220, 30, 30);
        case ThemeToken::TextFaint:      return QColor(40, 70, 200);
        case ThemeToken::Hairline:
        case ThemeToken::HairlineStrong: return QColor(180, 180, 180);
        default:                         return FakeTheme::color(t);
        }
    }
};

struct RecentDecodeState {
    std::atomic_int opens{0}, reads{0};
    std::atomic_bool block{false};
    QSemaphore release;
};
class RecentDecodeStream final : public janus::core::IImageStream {
public:
    explicit RecentDecodeStream(std::shared_ptr<RecentDecodeState> state) : m_state(std::move(state)) {}
    QSize size() const noexcept override { return {20, 14}; }
    QImage readFrame(int = 0) override {
        ++m_state->reads;
        if (m_state->block.load()) m_state->release.acquire();
        QImage image(20, 14, QImage::Format_RGB32);
        image.fill(Qt::green);
        return image;
    }
private:
    std::shared_ptr<RecentDecodeState> m_state;
};
class RecentDecodeSource final : public janus::core::IImageSource {
public:
    explicit RecentDecodeSource(std::shared_ptr<RecentDecodeState> state) : m_state(std::move(state)) {}
    bool canHandle(const QByteArray&, const QString& path) const override {
        return path.endsWith(QStringLiteral(".recent"));
    }
    std::unique_ptr<janus::core::IImageStream> open(const QString&) override {
        ++m_state->opens;
        return std::make_unique<RecentDecodeStream>(m_state);
    }
    QStringList supportedExtensions() const override { return {QStringLiteral("recent")}; }
    QString name() const override { return QStringLiteral("test.recent-thumbnails"); }
    int priority() const override { return std::numeric_limits<int>::max(); }
private:
    std::shared_ptr<RecentDecodeState> m_state;
};
}  // namespace

class StateViewTest : public QObject {
    Q_OBJECT
    janus::base::ConfigStore* m_cfg = nullptr;
    janus::core::CoreContext* m_ctx = nullptr;
    FakeTheme* m_theme = nullptr;
private slots:
    void init() {
        m_cfg = new janus::base::ConfigStore(QStringLiteral("JanusPicTest"), QStringLiteral("StateView"));
        m_ctx = new janus::core::CoreContext(&janus::base::Logger::instance(), m_cfg);
        m_theme = new FakeTheme;
        m_ctx->services()->registerService<janus::plugin::IThemeService>(m_theme);
    }
    void cleanup() {
        m_ctx->services()->unregisterService<janus::plugin::IThemeService>();
        delete m_ctx; delete m_cfg; delete m_theme;
        m_ctx = nullptr; m_cfg = nullptr; m_theme = nullptr;
    }

    void switchesKindsAndVisibility() {
        StateView v(m_ctx);
        QCOMPARE(v.currentKindForTest(), StateView::Kind::None);
        v.showWelcome();
        QCOMPARE(v.currentKindForTest(), StateView::Kind::Welcome);
        QVERIFY(v.isVisible());
        v.showLoading(QStringLiteral("huge.tiff"));
        QCOMPARE(v.currentKindForTest(), StateView::Kind::Loading);
        QVERIFY(v.loadingTextForTest().contains(QStringLiteral("huge.tiff")));
        v.showError(QStringLiteral("bad.psd"), QStringLiteral("解码失败"));
        QCOMPARE(v.currentKindForTest(), StateView::Kind::Error);
        QVERIFY(v.errorTextForTest().contains(QStringLiteral("bad.psd")));
        QVERIFY(v.errorTextForTest().contains(QStringLiteral("解码失败")));
        v.clear();
        QCOMPARE(v.currentKindForTest(), StateView::Kind::None);
        QVERIFY(!v.isVisible());
    }

    void dailyModePromptEmitsSelectionAndHides() {
        StateView v(m_ctx);
        QSignalSpy selected(&v, &StateView::dailyModeSelected);
        QSignalSpy skipped(&v, &StateView::usageModeSkipped);
        v.showWelcome();

        auto* prompt = v.findChild<QWidget*>(QStringLiteral("stateDailyModePrompt"));
        auto* start = v.findChild<QPushButton*>(QStringLiteral("stateDailyModeStart"));
        auto* skip = v.findChild<QPushButton*>(QStringLiteral("stateDailyModeSkip"));
        QVERIFY(prompt && prompt->isVisible());
        QVERIFY(start && skip);

        QTest::mouseClick(start, Qt::LeftButton);
        QCOMPARE(selected.count(), 1);
        QVERIFY(!prompt->isVisible());

        v.setDailyModePromptVisible(true);
        QTest::mouseClick(skip, Qt::LeftButton);
        QCOMPARE(skipped.count(), 1);
        QVERIFY(!prompt->isVisible());
    }

    void recentChipsCapAndText() {
        StateView v(m_ctx);
        QStringList paths;
        for (int i = 0; i < 8; ++i) paths << QStringLiteral("C:/pics/img%1.png").arg(i);
        v.setRecentFiles(paths);
        v.showWelcome();
        QCOMPARE(v.recentChipCountForTest(), 6);   // 截断到 6
        const auto chips = v.findChildren<QPushButton*>(QStringLiteral("stateRecentChip"));
        QVERIFY(!chips.isEmpty());
        QCOMPARE(chips.first()->text(), QStringLiteral("img0.png"));   // 文本=文件名
    }

    // 用户反馈(2026-10-22):拖放卡片没居中。卡片与模式卡片定宽 460,列宽取
    // 最宽子项;最近 chips 行比 460 宽时,无对齐标志的定宽卡片贴列左缘。
    void welcomeCardsCenteredWhenRecentRowIsWider() {
        StateView v(m_ctx);
        QStringList paths;
        for (int i = 0; i < 6; ++i)
            paths << QStringLiteral("C:/pics/long-recent-file-name-%1.png").arg(i);
        v.setRecentFiles(paths);
        v.showWelcome();
        v.setDailyModePromptVisible(true);
        v.resize(1600, 900);
        v.show();
        QVERIFY(QTest::qWaitForWindowExposed(&v));

        auto* chip = v.findChild<QPushButton*>(QStringLiteral("stateRecentChip"));
        QVERIFY(chip);
        QVERIFY2(chip->parentWidget()->width() > 460, "最近行须比卡片宽才能复现");
        for (const char* name : {"stateDropzone", "stateDailyModePrompt"}) {
            auto* card = v.findChild<QWidget*>(QLatin1String(name));
            QVERIFY2(card && card->isVisible(), name);
            QWidget* page = card->parentWidget();
            const int cardCenter = card->geometry().left() + card->width() / 2;
            QVERIFY2(qAbs(cardCenter - page->width() / 2) <= 1,
                     qPrintable(QStringLiteral("%1 中心 %2,页中心 %3")
                                    .arg(QLatin1String(name)).arg(cardCenter)
                                    .arg(page->width() / 2)));
        }
    }

    // 用户反馈(2026-10-22):欢迎页中间是自绘双色圆,不是品牌 Logo。现用金属版
    // Logo 位图(设计 Main 空窗口 120×120);自绘圆没有 Logo 的金边,以金色像素判定。
    void welcomeShowsMetalBrandLogo() {
        StateView v(m_ctx);
        v.showWelcome();
        v.resize(900, 700);
        v.show();
        QVERIFY(QTest::qWaitForWindowExposed(&v));
        auto* logo = v.findChild<QWidget*>(QStringLiteral("stateLogo"));
        QVERIFY(logo && logo->isVisible());
        QCOMPARE(logo->size(), QSize(120, 120));
        const QImage img = logo->grab().toImage().convertToFormat(QImage::Format_RGB32);
        int gold = 0, cyan = 0, crimson = 0;
        for (int y = 0; y < img.height(); ++y)
            for (int x = 0; x < img.width(); ++x) {
                const QRgb px = img.pixel(x, y);
                const int r = qRed(px), g = qGreen(px), b = qBlue(px);
                if (r > 170 && g > 110 && g < 215 && b < 100 && r > g + 20) ++gold;
                if (b > 180 && g > 120 && r < 100) ++cyan;
                if (r > 150 && g < 60 && b > 50) ++crimson;
            }
        const int area = img.width() * img.height();
        QVERIFY2(gold * 400 > area, qPrintable(QStringLiteral("金边像素 %1").arg(gold)));
        QVERIFY2(cyan * 20 > area, qPrintable(QStringLiteral("青瓣像素 %1").arg(cyan)));
        QVERIFY2(crimson * 20 > area, qPrintable(QStringLiteral("绯瓣像素 %1").arg(crimson)));
        if (const QByteArray dir = qgetenv("JANUS_SNAP_DIR"); !dir.isEmpty())
            v.grab().save(QString::fromLocal8Bit(dir) + QStringLiteral("/welcome-logo.png"));
    }

    // S-STATES 片3(设计 .rchip):最近 chips=药丸+26×18 缩略块(独立
    // ThumbnailLoader 异步回填,缺失文件静默无图)+hover accent 态;
    // 「最近打开」标题行带 clock 图标。
    void recentChipsCarryThumbAndPillStyle() {
        m_ctx->registerBuiltinImageSources();
        StateView v(m_ctx);
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString p1 = tmp.path() + QStringLiteral("/a.png");
        QImage img(20, 14, QImage::Format_RGB32);
        img.fill(Qt::red);
        QVERIFY(img.save(p1));
        v.setRecentFiles({p1, QStringLiteral("C:/missing/xx.png")});
        v.showWelcome();
        v.resize(700, 560);
        v.show();
        QVERIFY(QTest::qWaitForWindowExposed(&v));

        QPointer<QPushButton> chip =
            v.findChild<QPushButton*>(QStringLiteral("stateRecentChip"));
        QVERIFY(chip);
        QCOMPARE(chip->iconSize(), QSize(26, 18));   // 设计 .th 26×18
        // 异步缩略回填:存在的文件 chip 持图;缺失文件保持无图不崩。
        QTRY_VERIFY_WITH_TIMEOUT([&] {
            auto* current = v.findChild<QPushButton*>(QStringLiteral("stateRecentChip"));
            return current && !current->icon().isNull();
        }(), 5000);
        // QSS:chip 药丸段+hover accent 态在位。
        const QString ss = v.styleSheet();
        QVERIFY(ss.contains(QStringLiteral("#stateRecentChip{")));
        QVERIFY(ss.contains(QStringLiteral("#stateRecentChip:hover{")));
        // 标题行 clock 图标(IconRepository)。
        QVERIFY(v.findChild<QLabel*>(QStringLiteral("stateRecentClock")));
        // 重注列表(模拟最近变化):chips 重建后仍能回填不悬空。
        v.setRecentFiles({p1});
        auto* chip2 = v.findChild<QPushButton*>(QStringLiteral("stateRecentChip"));
        QVERIFY(chip2);
        QTRY_VERIFY_WITH_TIMEOUT([&] {
            const auto chips = v.findChildren<QPushButton*>(
                QStringLiteral("stateRecentChip"));
            for (auto* candidate : chips)
                if (candidate && !candidate->icon().isNull()) return true;
            return false;
        }(), 5000);
    }

    // S-STATES 片4(设计 .sbtn/.dropzone):按钮三态 17px IconRepository
    // 图标;dropzone=44px inbox 图标+sunken 底+dragOver 属性高亮态。
    void buttonsTriStateIconsAndDropzoneHover() {
        using janus::plugin::ThemeToken;
        StateView v(m_ctx);
        v.showWelcome();
        auto* open = v.findChild<QPushButton*>(QStringLiteral("stateOpenBtn"));
        auto* folder =
            v.findChild<QPushButton*>(QStringLiteral("stateOpenFolderBtn"));
        QVERIFY(open && folder);
        QVERIFY(!open->icon().isNull());
        QCOMPARE(open->iconSize(), QSize(17, 17));
        QVERIFY(!folder->icon().isNull());
        v.showError(QStringLiteral("a.psd"), QStringLiteral("x"));
        for (const char* n : {"stateRetryBtn", "stateOpenWithBtn",
                              "stateSkipBtn", "stateCancelBtn"}) {
            auto* b = v.findChild<QPushButton*>(QLatin1String(n));
            QVERIFY2(b && !b->icon().isNull(), n);
        }
        // QSS:primary=accent 底+onAccent 字(欢迎页「打开」+ stateRole=primary);
        // secondary=strong 边 +raised 底。B3-11:跳到下一张 / 打开文件… 是主按钮。
        const QString ss = v.styleSheet();
        const int ip = ss.indexOf(
            QStringLiteral("#stateOpenBtn,QPushButton[stateRole=\"primary\"]{"));
        QVERIFY(ip >= 0);
        const QString primary = ss.mid(ip, ss.indexOf(QLatin1Char('}'), ip) - ip);
        QVERIFY(primary.contains(
            m_theme->color(ThemeToken::AccentCyan).name()));
        QVERIFY(primary.contains(
            m_theme->color(ThemeToken::TextOnAccent).name()));
        QVERIFY(ss.contains(QStringLiteral(
            "#stateOpenFolderBtn,#stateOpenWithBtn,QPushButton[stateRole=\"secondary\"]{")));
        QCOMPARE(v.findChild<QPushButton*>(QStringLiteral("stateSkipBtn"))
                     ->property("stateRole").toString(), QStringLiteral("primary"));
        // dropzone:inbox 图标 + dragOver 态段 + setDropHover 开关。
        auto* icon = v.findChild<QLabel*>(QStringLiteral("stateDropIcon"));
        QVERIFY(icon);
        QVERIFY(icon->pixmap().deviceIndependentSize().width() >= 43);
        QVERIFY(ss.contains(QStringLiteral("#stateDropzone[dragOver=\"true\"]")));
        auto* dz = v.findChild<QFrame*>(QStringLiteral("stateDropzone"));
        QVERIFY(dz);
        v.setDropHover(true);
        QVERIFY(dz->property("dragOver").toBool());
        v.setDropHover(false);
        QVERIFY(!dz->property("dragOver").toBool());
        // 终审中2:窄视口下 dropzone 宽随视口钳制(横滚关闭,固定 460
        // 曾被裁切、按钮不可达)。showWelcome 已 show,resize 派发有效。
        v.showWelcome();
        v.resize(420, 560);
        QCoreApplication::processEvents();
        QVERIFY(dz->width() <= 420 - 40);
        v.resize(900, 560);
        QCoreApplication::processEvents();
        QCOMPARE(dz->width(), 460);   // 宽窗回到设计宽
    }

    // 确认轮高:预检在途/完成后清空列表——旧回投须被路径集指纹丢弃,
    // 不得把已清除路径重新送进解码器(绕过 clearPending 复活卡死风险)。
    // 不论回投先后到达,结果都必须为 0(时序无关的确定性断言)。
    void recentProbeDroppedWhenListCleared() {
        StateView v(m_ctx);
        v.showWelcome();
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString p1 = tmp.path() + QStringLiteral("/keep.png");
        QImage img(8, 8, QImage::Format_RGB32);
        img.fill(Qt::green);
        QVERIFY(img.save(p1));
        v.setRecentFiles({p1});   // 发起预检(存在,会回投)
        v.setRecentFiles({});     // 立即清空:key 清空,在途回投作废
        QTest::qWait(300);
        QCOMPARE(v.recentChipCountForTest(), 0);
        QCOMPARE(v.recentProbedOkCountForTest(), 0);   // 旧回投未复活请求
        // 重新注入同路径:新 key 下预检照常回投。
        v.setRecentFiles({p1});
        QTRY_VERIFY_WITH_TIMEOUT(v.recentProbedOkCountForTest() == 1, 5000);
    }

    void recentThumbnailsRequireVisibleWelcomeAndRevalidateOnReturn() {
        const auto state = std::make_shared<RecentDecodeState>();
        m_ctx->imageSources()->registerSource(std::make_shared<RecentDecodeSource>(state));
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString path = tmp.filePath(QStringLiteral("visible.recent"));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write("image"), qint64(5));
        file.close();
        QWidget parent;
        StateView v(m_ctx, &parent);
        v.setRecentFiles({path});
        QTest::qWait(80);
        QCOMPARE(state->opens.load(), 0); // Hidden recent-menu updates do no decode.
        v.showWelcome(); // Explicitly shown child, but its parent is still hidden.
        QTest::qWait(80);
        QCOMPARE(state->opens.load(), 0);
        parent.show();
        QTRY_COMPARE_WITH_TIMEOUT(state->reads.load(), 1, 5000);
        auto* loader = v.findChild<ThumbnailLoader*>();
        QVERIFY(loader);
        QTRY_VERIFY_WITH_TIMEOUT(!loader->busy(), 5000);
        auto* chip = v.findChild<QPushButton*>(QStringLiteral("stateRecentChip"));
        QVERIFY(chip && !chip->icon().isNull());
        const auto iconKey = chip->icon().cacheKey();
        parent.hide();
        QVERIFY(!v.isVisible());
        QCOMPARE(chip->icon().cacheKey(), iconKey); // No new image cache is added.
        QVERIFY(QFile::remove(path)); // A previous existence check grants no new read.
        parent.show();
        QTest::qWait(100);
        QCOMPARE(state->opens.load(), 1);
        QCOMPARE(v.recentProbedOkCountForTest(), 0);
        QVERIFY(chip->icon().isNull()); // Missing files fall back to text after revalidation.
        parent.hide();
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write("replacement"), qint64(11));
        file.close();
        parent.show();
        QTRY_COMPARE_WITH_TIMEOUT(state->reads.load(), 2, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!loader->busy(), 5000);
        QVERIFY(chip->icon().cacheKey() != iconKey); // Fresh probe/read after replacement.
        for (int page = 0; page < 3; ++page) {
            if (page == 0) v.showLoading(QStringLiteral("other.recent"));
            else if (page == 1) v.showError(QStringLiteral("bad.recent"), QStringLiteral("failed"));
            else v.showEmptyFolder(tmp.path());
            v.setRecentFiles({path});
            QTest::qWait(80);
            QCOMPARE(state->opens.load(), 2);
            QCOMPARE(v.recentProbedOkCountForTest(), 0);
        }
        v.showWelcome();
        QTRY_COMPARE_WITH_TIMEOUT(state->reads.load(), 3, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!loader->busy(), 5000);
    }

    void recentThumbnailsCancelQueuedAndRunningResultsWhenLeavingWelcome() {
        const auto state = std::make_shared<RecentDecodeState>();
        state->block = true;
        m_ctx->imageSources()->registerSource(std::make_shared<RecentDecodeSource>(state));
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        QStringList paths;
        for (int index = 0; index < 6; ++index) {
            const QString path = tmp.filePath(QStringLiteral("queued-%1.recent").arg(index));
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write("image"), qint64(5));
            paths.append(path);
        }
        StateView v(m_ctx);
        // Release opaque fake codecs even if an assertion fails.
        const auto release = qScopeGuard([&] { state->block = false; state->release.release(16); });
        v.setRecentFiles(paths);
        v.showWelcome();
        auto* loader = v.findChild<ThumbnailLoader*>();
        QVERIFY(loader);
        QTRY_COMPARE_WITH_TIMEOUT(state->reads.load(), janus::base::heavyWorkLimit(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(v.recentProbedOkCountForTest(), 6, 5000);
        v.showLoading(QStringLiteral("target.recent"));
        QCOMPARE(v.recentProbedOkCountForTest(), 0);
        state->block = false;
        state->release.release(6);
        QTRY_VERIFY_WITH_TIMEOUT(!loader->busy(), 5000);
        QCOMPARE(state->opens.load(), janus::base::heavyWorkLimit());
        for (auto* chip : v.findChildren<QPushButton*>(QStringLiteral("stateRecentChip")))
            QVERIFY(chip->icon().isNull()); // Cancelled old results did not reach hidden chips.
        v.showWelcome();
        QTRY_COMPARE_WITH_TIMEOUT(state->reads.load(), janus::base::heavyWorkLimit() + 6, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!loader->busy(), 5000);
        for (auto* chip : v.findChildren<QPushButton*>(QStringLiteral("stateRecentChip")))
            QVERIFY(!chip->icon().isNull());
    }

    // 终审中2:长文件名 chip elide+上限宽,不再撑宽页面。
    void longRecentNameElidedAndBounded() {
        StateView v(m_ctx);
        v.setRecentFiles({QStringLiteral("C:/x/%1.png")
                              .arg(QString(120, QChar(u'图')))});
        v.showWelcome();
        auto* chip = v.findChild<QPushButton*>(QStringLiteral("stateRecentChip"));
        QVERIFY(chip);
        QVERIFY(chip->maximumWidth() <= 260);
        QVERIFY(chip->minimumWidth() <= 240);
        QVERIFY(chip->text().contains(QStringLiteral("…")));   // ElideMiddle
        QVERIFY(chip->toolTip().contains(QStringLiteral(".png")));  // 全路径保留
    }

    // Codex P2 回归：最近清空后欢迎屏 chips 必须同步清掉。
    void recentChipsClearWhenEmpty() {
        StateView v(m_ctx);
        v.setRecentFiles({QStringLiteral("C:/pics/a.png"), QStringLiteral("C:/pics/b.png")});
        v.showWelcome();
        QCOMPARE(v.recentChipCountForTest(), 2);
        v.setRecentFiles({});                       // 清空
        QCOMPARE(v.recentChipCountForTest(), 0);
    }

    // Codex P2 回归：状态层必须有不透明主题底，遮住 ImageView 深色画布。
    void hasOpaqueThemedBackground() {
        StateView v(m_ctx);
        QCOMPARE(v.backgroundForTest().alpha(), 255);                 // 不透明
        // 底色取自主题 Surface token(FakeTheme 现每 token 异色,按实际 token 比对)。
        QCOMPARE(v.backgroundForTest(),
                 m_theme->color(janus::plugin::ThemeToken::Surface));
    }

    // 回归:错误框字体栈须含 CJK 回退(否则中文错误信息/文件名渲染成豆腐块),
    // 且须用**可读主文本色**而非极淡 TextFaint(F21 手测:加密档原因 encrypted.rar
    // — 压缩包已加密 用 faint 色几乎不可见)。
    void errorBoxReadableWithCjkFallback() {
        using janus::plugin::ThemeToken;
        StateView v(m_ctx);
        v.showError(QStringLiteral("照片.psd"), QStringLiteral("解码失败：无法读取"));
        auto* box = v.findChild<QLabel*>(QStringLiteral("stateErrBox"));
        QVERIFY(box);
        // 隔离 #stateErrBox 规则块(faint 色被 subtitle 等复用,须只看本块)。
        const QString ss = v.styleSheet();
        const int i = ss.indexOf(QStringLiteral("#stateErrBox{"));
        QVERIFY(i >= 0);
        const QString block = ss.mid(i, ss.indexOf(QLatin1Char('}'), i) - i);
        QVERIFY(block.contains(QStringLiteral("'Microsoft YaHei'")));               // CJK 回退
        QVERIFY(block.contains(m_theme->color(ThemeToken::Text).name()));           // 可读主文本色
        QVERIFY(!block.contains(m_theme->color(ThemeToken::TextFaint).name()));     // 非极淡色(防回归)
    }

    // P24 空文件夹整页态:路径展示 + 格式 chips + 双动作信号。
    void emptyFolderPageShowsPathAndEmits() {
        // chips 按注册表实际支持展示(终审低1:空交集不再回退假清单),
        // 须先注册内建源。
        m_ctx->registerBuiltinImageSources();
        // Exercise optional-format chips without requiring libheif on CI.
        m_ctx->imageSources()->registerSource(
            std::make_shared<janus::test::ExtensionOnlyImageSource>(
                QStringList{QStringLiteral("heic"), QStringLiteral("avif")}));
        StateView v(m_ctx);
        v.showEmptyFolder(QStringLiteral("D:/Photos/空目录"));
        QCOMPARE(v.currentKindForTest(), StateView::Kind::EmptyFolder);
        auto* path = v.findChild<QLabel*>(QStringLiteral("stateEmptyPath"));
        QVERIFY(path);
        QCOMPARE(path->text(), QStringLiteral("D:/Photos/空目录"));
        // 片5:副行说明为设计原文。
        bool hasSub = false;
        for (QLabel* l : v.findChildren<QLabel*>())
            if (l->text() == QStringLiteral("未找到 JanusPic 可显示的图片文件。"))
                hasSub = true;
        QVERIFY(hasSub);
        const auto chips = v.findChildren<QLabel*>(
            QStringLiteral("stateFormatChip"));
        QStringList chipTexts;
        for (QLabel* c : chips) chipTexts << c->text();
        QVERIFY(chipTexts.contains(QStringLiteral("JPG")));
        QVERIFY(chipTexts.contains(QStringLiteral("HEIC")));
        QVERIFY(chipTexts.contains(QStringLiteral("AVIF")));
        QSignalSpy dirSpy(&v, &StateView::openFolderRequested);
        QSignalSpy openSpy(&v, &StateView::openRequested);
        v.findChild<QPushButton*>(QStringLiteral("stateOtherFolderBtn"))->click();
        v.findChild<QPushButton*>(QStringLiteral("stateEmptyOpenBtn"))->click();
        QCOMPARE(dirSpy.count(), 1);
        QCOMPARE(openSpy.count(), 1);
    }

    // S-STATES 片1(设计 .load-card):加载卡=渐变预览块(280×187,3:2)
    // +52px conic 环形 spinner(仅可见时驱动)+统计行(真实文件大小,
    // 不伪造尺寸/进度)+280×5 不确定进度条+ghost 取消钮。
    void loadingCardMatchesDesign() {
        using janus::plugin::ThemeToken;
        StateView v(m_ctx);
        QTemporaryFile f(QDir::tempPath() + QStringLiteral("/stateXXXXXX.bin"));
        QVERIFY(f.open());
        f.write(QByteArray(2048, 'x'));
        f.flush();
        v.showLoading(QStringLiteral("huge.tiff"), f.fileName());
        v.resize(600, 500);
        v.show();
        QVERIFY(QTest::qWaitForWindowExposed(&v));

        auto* wrap = v.findChild<QWidget*>(QStringLiteral("stateLoadWrap"));
        QVERIFY(wrap);
        QCOMPARE(wrap->size(), QSize(280, 187));   // 设计 3:2 预览档
        // spinner 动画:可见后角度前进。
        const qreal a0 = v.loadingSpinnerAngleForTest();
        QTRY_VERIFY_WITH_TIMEOUT(v.loadingSpinnerAngleForTest() != a0, 2000);
        // 统计行:「正在解码」+ 真实文件大小(复核中1:元数据下线程池
        // 异步回投,QTRY 等待;尺寸解码前不可知,不伪造)。
        auto* stat = v.findChild<QLabel*>(QStringLiteral("stateLoadStat"));
        QVERIFY(stat);
        QVERIFY(stat->text().contains(QStringLiteral("正在解码")));
        QTRY_VERIFY_WITH_TIMEOUT(
            stat->text().contains(QLocale().formattedDataSize(2048)), 5000);
        // 进度条:280×5 pill,保持不确定态 range(0,0)。
        auto* busy = v.findChild<QProgressBar*>(QStringLiteral("stateBusy"));
        QVERIFY(busy);
        QCOMPARE(busy->width(), 280);
        QCOMPARE(busy->height(), 5);
        QCOMPARE(busy->minimum(), 0);
        QCOMPARE(busy->maximum(), 0);
        // QSS:进度 chunk 走 accent;取消钮 ghost(透明底)。
        const QString ss = v.styleSheet();
        const int i = ss.indexOf(QStringLiteral("#stateBusy::chunk{"));
        QVERIFY(i >= 0);
        QVERIFY(ss.mid(i, ss.indexOf(QLatin1Char('}'), i) - i)
                    .contains(m_theme->color(ThemeToken::AccentCyan).name()));
        const int j = ss.indexOf(QStringLiteral("#stateCancelBtn{"));
        QVERIFY(j >= 0);
        QVERIFY(ss.mid(j, ss.indexOf(QLatin1Char('}'), j) - j)
                    .contains(QStringLiteral("transparent")));
        // 旧签名(无路径)兼容:统计行退化为纯「正在解码…」;世代守卫
        // 保证旧文件的迟到大小回投不再污染(泵事件后仍无旧大小)。
        v.showLoading(QStringLiteral("other.png"));
        QVERIFY(!stat->text().contains(QLocale().formattedDataSize(2048)));
        QTest::qWait(200);
        QVERIFY(!stat->text().contains(QLocale().formattedDataSize(2048)));
        // 终审低4:真「在途迟到」时序——发起后不等回投立刻换文件,泵足
        // 时间让旧任务完成回投,世代守卫须丢弃。
        v.showLoading(QStringLiteral("huge.tiff"), f.fileName());
        v.showLoading(QStringLiteral("swap.png"));
        QTest::qWait(300);
        QVERIFY(!stat->text().contains(QLocale().formattedDataSize(2048)));
        // 隐藏后 spinner 停驱动(不后台空转)。
        v.clear();
        QTest::qWait(80);
        const qreal a1 = v.loadingSpinnerAngleForTest();
        QTest::qWait(150);
        QCOMPARE(v.loadingSpinnerAngleForTest(), a1);
    }

    // S-STATES 片2(设计 .state-ic):92px 圆徽标——error=image-off 图标
    // danger 色;emptyf=folder 图标+右下 26px search 角标。FakeTheme 每
    // token 异色,像素级验证图标确用对应 token 染色。
    void stateBadgeOnErrorAndEmptyFolder() {
        using janus::plugin::ThemeToken;
        // 复核低4:换大色距 ProbeTheme(danger 纯红/faint 纯蓝/surface 白),
        // 容差 30 下相邻 token 不可能互相误命中;结束恢复默认 FakeTheme。
        ProbeTheme probe;
        m_ctx->services()->unregisterService<janus::plugin::IThemeService>();
        m_ctx->services()->registerService<janus::plugin::IThemeService>(&probe);
        const auto restore = qScopeGuard([this] {
            m_ctx->services()->unregisterService<janus::plugin::IThemeService>();
            m_ctx->services()->registerService<janus::plugin::IThemeService>(
                m_theme);
        });
        StateView v(m_ctx);
        v.resize(600, 520);
        v.showError(QStringLiteral("bad.psd"), QStringLiteral("解码失败"));
        v.show();
        QVERIFY(QTest::qWaitForWindowExposed(&v));

        auto* err = v.findChild<QWidget*>(QStringLiteral("stateErrorBadge"));
        QVERIFY(err);
        QCOMPARE(err->size(), QSize(92, 92));
        QVERIFY(err->isVisible());
        const auto renderOf = [](QWidget* w) {
            QImage s(w->size(), QImage::Format_ARGB32);
            s.fill(Qt::white);
            w->render(&s);
            return s;
        };
        const auto hasNear = [](const QImage& s, const QRect& r, QColor want,
                                int tol) {
            for (int y = r.top(); y <= r.bottom(); ++y)
                for (int x = r.left(); x <= r.right(); ++x) {
                    const QColor c = s.pixelColor(x, y);
                    if (qAbs(c.red() - want.red()) <= tol
                        && qAbs(c.green() - want.green()) <= tol
                        && qAbs(c.blue() - want.blue()) <= tol)
                        return true;
                }
            return false;
        };
        // error:中心 40px 图标区出现 danger 纯红描边像素(白底不可误中)。
        QVERIFY2(hasNear(renderOf(err), QRect(26, 26, 40, 40),
                         QColor(220, 30, 30), 30),
                 "error 徽标未渲出 danger 色 image-off 图标");

        v.showEmptyFolder(QStringLiteral("D:/空"));
        auto* emp = v.findChild<QWidget*>(QStringLiteral("stateEmptyBadge"));
        QVERIFY(emp);
        QCOMPARE(emp->size(), QSize(92, 92));
        const QImage es = renderOf(emp);
        // 中心 folder 图标 faint 纯蓝染色。
        QVERIFY2(hasNear(es, QRect(26, 26, 40, 40), QColor(40, 70, 200), 40),
                 "emptyf 徽标未渲出 faint 色 folder 图标");
        // 右下角标:验证 search 图形本身(faint 蓝描边落在角标区),
        // 而非只找圆底(复核低4:圆底断言验不出 glyph 缺失)。
        QVERIFY2(hasNear(es, QRect(66, 66, 26, 26), QColor(40, 70, 200), 60),
                 "emptyf 右下 search 角标图形未渲出");
    }

    // S-STATES 片5:格式 chips 改按注册表实际支持归组(RAW 族并一枚),
    // 不再硬编码假可用;chips 设计样式段(10px mono/radius 4)。
    void formatChipsFollowRegistry() {
        // Control the catalog: check case folding, aliases, RAW deduplication
        // and absence of unsupported groups in every dependency profile.
        m_ctx->imageSources()->registerSource(
            std::make_shared<janus::test::ExtensionOnlyImageSource>(
                QStringList{QStringLiteral("jpeg"), QStringLiteral("TIFF"),
                            QStringLiteral("arw"), QStringLiteral("CR2"),
                            QStringLiteral("svgz"), QStringLiteral("dds")}));
        StateView v(m_ctx);
        v.showEmptyFolder(QStringLiteral("D:/x"));
        const auto chips =
            v.findChildren<QLabel*>(QStringLiteral("stateFormatChip"));
        QStringList t;
        for (QLabel* c : chips) t << c->text();
        QCOMPARE(t, (QStringList{QStringLiteral("JPG"), QStringLiteral("TIFF"),
                                 QStringLiteral("SVG"), QStringLiteral("DDS"),
                                 QStringLiteral("RAW")}));
        const QString ss = v.styleSheet();
        const int i = ss.indexOf(QStringLiteral("#stateFormatChip{"));
        QVERIFY(i >= 0);
        const QString block = ss.mid(i, ss.indexOf(QLatin1Char('}'), i) - i);
        QVERIFY(block.contains(QStringLiteral("font-size:10px")));
        QVERIFY(block.contains(QStringLiteral("border-radius:9px")));   // B3-11:格式药丸全圆角
    }

    void emptyRegistryDoesNotClaimFormats() {
        StateView v(m_ctx);
        v.showEmptyFolder(QStringLiteral("D:/empty"));
        QVERIFY(v.findChildren<QLabel*>(QStringLiteral("stateFormatChip")).isEmpty());
    }

    // S-STATES 片5:四态整件视觉快照(JANUS_SNAP_DIR 门控)——挂真主题
    // 色(core tokenColor)+全局真 QSS,供人工目检。
    void statesSnapshot() {
        const QByteArray snap = qgetenv("JANUS_SNAP_DIR");
        if (snap.isEmpty()) QSKIP("设 JANUS_SNAP_DIR 输出快照");
        class RealTheme : public FakeTheme {
        public:
            QColor color(janus::plugin::ThemeToken t) const override {
                return janus::uikit::tokenColor(t,
                                               janus::plugin::ThemeMode::Light);
            }
        };
        RealTheme real;
        m_ctx->registerBuiltinImageSources();
        m_ctx->services()->unregisterService<janus::plugin::IThemeService>();
        m_ctx->services()->registerService<janus::plugin::IThemeService>(&real);
        // 终审低3:保存并恢复进入用例前的全局 QSS(而非一律清空)。
        const QString prevQss = qApp->styleSheet();
        qApp->setStyleSheet(janus::uikit::generateStyleSheet(
            janus::plugin::ThemeMode::Light,
            janus::plugin::ThemeAccent::Viewer, 100));
        const auto restore = qScopeGuard([this, prevQss] {
            qApp->setStyleSheet(prevQss);
            m_ctx->services()->unregisterService<janus::plugin::IThemeService>();
            m_ctx->services()->registerService<janus::plugin::IThemeService>(
                m_theme);
        });

        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        QStringList recents;
        for (int i = 0; i < 3; ++i) {
            const QString p = tmp.path() + QStringLiteral("/r%1.png").arg(i);
            QImage img(48, 32, QImage::Format_RGB32);
            img.fill(QColor(60 + i * 60, 120, 180));
            QVERIFY(img.save(p));
            recents << p;
        }
        StateView v(m_ctx);
        v.resize(960, 680);
        v.setRecentFiles(recents);
        const QString dir = QString::fromLocal8Bit(snap);
        QVERIFY2(QDir().mkpath(dir), qPrintable(dir));

        v.showWelcome();
        v.show();
        QVERIFY(QTest::qWaitForWindowExposed(&v));
        // 终审低4:等**全部** chips 缩略齐备再抓(只等第一枚会抓到
        // 其余占位)。
        const auto allChipsHaveThumbs = [&v] {
            const auto chips = v.findChildren<QPushButton*>(
                QStringLiteral("stateRecentChip"));
            if (chips.isEmpty()) return false;
            for (QPushButton* c : chips)
                if (c->icon().isNull()) return false;
            return true;
        };
        QTRY_VERIFY_WITH_TIMEOUT(allChipsHaveThumbs(), 8000);
        QVERIFY(v.grab().save(dir + QStringLiteral("/s_states_welcome.png")));

        v.showLoading(QStringLiteral("fjord_pano_huge.tiff"), recents.first());
        auto* stat = v.findChild<QLabel*>(QStringLiteral("stateLoadStat"));
        QVERIFY(stat);
        QTRY_VERIFY_WITH_TIMEOUT(stat->text().contains(QStringLiteral("·")),
                                 5000);   // 异步大小落定
        QVERIFY(v.grab().save(dir + QStringLiteral("/s_states_loading.png")));

        v.showError(QStringLiteral("corrupt_layered.psd"),
                    QStringLiteral("解码失败：文件可能已损坏"));
        QVERIFY(v.grab().save(dir + QStringLiteral("/s_states_error.png")));

        v.showEmptyFolder(QStringLiteral("D:/Documents/胶片扫描/2025"));
        QVERIFY(v.grab().save(dir + QStringLiteral("/s_states_emptyf.png")));
    }

    // P24 加载态取消钮 + 错误态"用其他程序打开/跳到下一张"。
    void loadingCancelAndErrorExtraActions() {
        StateView v(m_ctx);
        v.showLoading(QStringLiteral("huge.tiff"));
        QSignalSpy cancelSpy(&v, &StateView::cancelRequested);
        v.findChild<QPushButton*>(QStringLiteral("stateCancelBtn"))->click();
        QCOMPARE(cancelSpy.count(), 1);

        v.showError(QStringLiteral("bad.psd"), QStringLiteral("解码失败"));
        // 说明段为设计原文。
        bool hasDesc = false;
        for (QLabel* l : v.findChildren<QLabel*>())
            if (l->text() == QStringLiteral(
                    "文件可能已损坏，或当前格式尚无对应解码插件。"))
                hasDesc = true;
        QVERIFY(hasDesc);
        QSignalSpy withSpy(&v, &StateView::openWithRequested);
        QSignalSpy skipSpy(&v, &StateView::skipRequested);
        v.findChild<QPushButton*>(QStringLiteral("stateOpenWithBtn"))->click();
        v.findChild<QPushButton*>(QStringLiteral("stateSkipBtn"))->click();
        QCOMPARE(withSpy.count(), 1);
        QCOMPARE(skipSpy.count(), 1);
    }

    // F21 手测回归:encrypted.rar 错误页在矮窗下须**滚动而非裁切**。每状态页包在
    // QScrollArea(见 StateView::wrapScroll)。把视图压到远低于错误内容自然高:错误
    // 页对应的滚动壳内容高应超过视口高 → 走滚动;动作按钮不因裁切被删(经滚动可达)。
    void errorPageScrollsWhenViewportShort() {
        StateView v(m_ctx);
        v.showError(QStringLiteral("encrypted.rar"),
                    QStringLiteral("压缩包已加密，暂不支持"));
        v.resize(420, 120);                 // 远低于「标题+说明+错误盒+三动作」自然高
        v.show();
        QCoreApplication::processEvents();  // 触发布局

        // 定位错误盒所在的那个滚动壳(四页同名,须顺父链取当前错误页的)。
        auto* box = v.findChild<QLabel*>(QStringLiteral("stateErrBox"));
        QVERIFY(box);
        QScrollArea* sa = nullptr;
        for (QWidget* w = box->parentWidget(); w; w = w->parentWidget())
            if (auto* s = qobject_cast<QScrollArea*>(w)) { sa = s; break; }
        QVERIFY(sa);                                       // 错误页确实包了滚动壳
        QVERIFY(sa->widget());
        QVERIFY(sa->widget()->sizeHint().height()          // 内容自然高 > 视口 → 需滚动
                > sa->viewport()->height());
        // 三动作按钮仍在(未被裁切删除,经滚动可达)。
        QVERIFY(v.findChild<QPushButton*>(QStringLiteral("stateRetryBtn")));
        QVERIFY(v.findChild<QPushButton*>(QStringLiteral("stateSkipBtn")));
    }

    // B8-04:压缩包打不开的几种原因各有标题与按钮;按钮发对应信号。
    void archiveProblemsHaveOwnPages() {
        struct Case { StateView::ArchiveProblem problem; const char* title; QStringList buttons; };
        const QList<Case> cases = {
            {StateView::ArchiveProblem::Encrypted, "压缩包需要密码",
             {QStringLiteral("stateMsgOpenWith"), QStringLiteral("stateMsgSkip")}},
            {StateView::ArchiveProblem::Corrupt, "压缩包损坏或不完整",
             {QStringLiteral("stateMsgRetry"), QStringLiteral("stateMsgSkip")}},
            {StateView::ArchiveProblem::NoImages, "压缩包里没有可显示的图片",
             {QStringLiteral("stateMsgReveal"), QStringLiteral("stateMsgSkip")}},
            {StateView::ArchiveProblem::DiskFull, "磁盘空间不足，无法解压",
             {QStringLiteral("stateMsgSkip"), QStringLiteral("stateMsgRetry")}},
            {StateView::ArchiveProblem::TooLarge, "压缩包超出可读取的上限",
             {QStringLiteral("stateMsgOpenWith"), QStringLiteral("stateMsgSkip")}},
            {StateView::ArchiveProblem::CantOpen, "无法打开这个压缩包",
             {QStringLiteral("stateMsgReveal"), QStringLiteral("stateMsgRetry")}},
        };
        for (const Case& c : cases) {
            StateView v(m_ctx);
            v.showArchiveError(QStringLiteral("D:/漫画/书.cbz"), c.problem);
            QCOMPARE(v.kind(), StateView::Kind::Archive);
            bool titled = false;
            for (QLabel* l : v.findChildren<QLabel*>(QStringLiteral("stateTitle")))
                titled = titled || l->text() == QString::fromUtf8(c.title);
            QVERIFY2(titled, c.title);
            for (const QString& name : c.buttons)
                QVERIFY2(v.findChild<QPushButton*>(name), qPrintable(name));
        }
        // 有条目统计时把细节写进说明(损坏在第几个条目 / 还有几个其他文件与文件夹)。
        {
            StateView d(m_ctx);
            const auto body = [&d] {
                QString text;
                for (QLabel* l : d.findChildren<QLabel*>(QStringLiteral("stateSubtitle")))
                    if (!l->isHidden()) text += l->text();
                return text;
            };
            d.showArchiveError(QStringLiteral("D:/漫画/书.cbz"), StateView::ArchiveProblem::Corrupt, {27, 0, 0});
            QVERIFY2(body().contains(QStringLiteral("第 27 个条目")), qPrintable(body()));
            d.showArchiveError(QStringLiteral("D:/漫画/书.cbz"), StateView::ArchiveProblem::NoImages, {0, 3, 1});
            QVERIFY2(body().contains(QStringLiteral("3 个其他文件和 1 个文件夹")), qPrintable(body()));
        }
        StateView v(m_ctx);
        v.showArchiveError(QStringLiteral("D:/漫画/书.cbz"), StateView::ArchiveProblem::CantOpen);
        QSignalSpy reveal(&v, &StateView::revealRequested);
        QSignalSpy retry(&v, &StateView::retryRequested);
        v.findChild<QPushButton*>(QStringLiteral("stateMsgReveal"))->click();
        v.findChild<QPushButton*>(QStringLiteral("stateMsgRetry"))->click();
        QCOMPARE(reveal.count(), 1);
        QCOMPARE(retry.count(), 1);
    }

    // 设计文案对齐:欢迎标题/按钮/最近打开。
    void welcomeCopyMatchesDesign() {
        StateView v(m_ctx);
        v.showWelcome();
        bool hasTitle = false;
        const auto labels = v.findChildren<QLabel*>();
        for (QLabel* l : labels)
            if (l->text() == QStringLiteral("打开图片，开始浏览")) hasTitle = true;
        QVERIFY(hasTitle);
        QVERIFY(v.findChild<QPushButton*>(QStringLiteral("stateOpenBtn"))
                    ->text().contains(QStringLiteral("打开文件")));
    }

    void emitsOpenAndFolderSignals() {
        StateView v(m_ctx);
        v.showWelcome();
        QSignalSpy openSpy(&v, &StateView::openRequested);
        QSignalSpy dirSpy(&v, &StateView::openFolderRequested);
        v.findChild<QPushButton*>(QStringLiteral("stateOpenBtn"))->click();
        v.findChild<QPushButton*>(QStringLiteral("stateOpenFolderBtn"))->click();
        QCOMPARE(openSpy.count(), 1);
        QCOMPARE(dirSpy.count(), 1);
    }

    void emitsRetryAndRecentSignals() {
        StateView v(m_ctx);
        v.setRecentFiles({QStringLiteral("C:/pics/keep.jpg")});
        v.showWelcome();
        QSignalSpy recentSpy(&v, &StateView::recentActivated);
        v.findChild<QPushButton*>(QStringLiteral("stateRecentChip"))->click();
        QCOMPARE(recentSpy.count(), 1);
        QCOMPARE(recentSpy.first().first().toString(), QStringLiteral("C:/pics/keep.jpg"));

        v.showError(QStringLiteral("x.psd"), QStringLiteral("坏了"));
        QSignalSpy retrySpy(&v, &StateView::retryRequested);
        v.findChild<QPushButton*>(QStringLiteral("stateRetryBtn"))->click();
        QCOMPARE(retrySpy.count(), 1);
    }

    void lazyThemeAndRecentLoaderStayDeferredUntilShown() {
        StateView v(m_ctx);
        // Startup image-open path: zero ThumbnailLoader, zero SVG icon tinting, zero 4.5 KB QSS until shown.
        QVERIFY(!v.findChild<ThumbnailLoader*>());
        QVERIFY(v.styleSheet().isEmpty());
        auto* openBtn = v.findChild<QPushButton*>(QStringLiteral("stateOpenBtn"));
        QVERIFY(openBtn);
        QVERIFY(openBtn->icon().isNull());

        // Early setters before showWelcome() must be remembered without forcing theme/loader setup.
        v.setDailyModePromptVisible(true);
        v.setRecentFiles({QStringLiteral("C:/pics/lazy.png")});
        QVERIFY(!v.findChild<ThumbnailLoader*>());
        QVERIFY(v.styleSheet().isEmpty());

        // Showing Missing (showMessagePage) applies theme QSS once without building Welcome chips
        // or losing dirty recent-chip state for a subsequent showWelcome().
        v.showMissing(QStringLiteral("C:/pics/gone.png"));
        QVERIFY(!v.styleSheet().isEmpty());
        QVERIFY(!openBtn->icon().isNull());
        QVERIFY(!v.findChild<ThumbnailLoader*>());
        QCOMPARE(v.recentChipCountForTest(), 0);

        // Showing Error also keeps recent ThumbnailLoader unbuilt.
        v.showError(QStringLiteral("broken.png"), QStringLiteral("损坏"));
        QVERIFY(!v.findChild<ThumbnailLoader*>());
        QVERIFY(v.errorTextForTest().contains(QStringLiteral("损坏")));

        // Showing Welcome then materializes both the recent-chips ThumbnailLoader and dirty chips.
        v.showWelcome();
        QVERIFY(v.findChild<ThumbnailLoader*>());
        QCOMPARE(v.recentChipCountForTest(), 1);
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(StateView, StateViewTest)
#include "StateViewTest.moc"
