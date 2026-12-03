#include "PluginMarketWidget.h"

#include <QFrame>
#include <QLabel>
#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QFontDatabase>
#include <QPixmap>
#include <QPushButton>
#include <QStandardPaths>
#include <QThread>
#include <QtTest>

#include <atomic>
#include <memory>
#include <utility>

using janus::ui::PluginMarketWidget;
namespace market = janus::plugin::market;

namespace {
market::Entry entry(const QString& id, const QString& version = QStringLiteral("1.0.0")) {
    market::Entry value;
    value.metadata.id = id;
    value.metadata.name = id == QStringLiteral("alpha") ? QStringLiteral("Alpha Paint") : QStringLiteral("Beta Viewer");
    value.metadata.version = version;
    value.metadata.author = id == QStringLiteral("alpha") ? QStringLiteral("Ada") : QStringLiteral("Bob");
    value.metadata.category = QStringLiteral("edit");
    value.metadata.license = QStringLiteral("MIT");
    value.metadata.permissions = {QStringLiteral("current-image-read")};
    value.description = QStringLiteral("<b>Literal description, not HTML</b>");
    value.host.version = QStringLiteral("1.0.0");
    value.host.platform = QStringLiteral("windows-x64");
    value.host.abi = QStringLiteral("janus-plugin-2.3");
    value.packageBytes = 1250000;
    return value;
}

market::Catalog catalog(QList<market::Entry> entries = {entry(QStringLiteral("alpha")), entry(QStringLiteral("beta"))}) {
    market::Catalog value;
    value.entries = std::move(entries);
    value.source = QStringLiteral("https://example.invalid/signed-catalog.json");
    value.generatedAt = QDateTime::currentDateTimeUtc().addSecs(-60);
    value.expiresAt = QDateTime::currentDateTimeUtc().addDays(1);
    return value;
}

struct FakeStore {
    market::Snapshot snapshot;
    market::Catalog cached = catalog();
    market::Catalog fresh = catalog();
    QString operationError;
    QString lastPath, lastId;
    std::atomic_int snapshots{0}, loads{0}, installs{0}, removes{0};
    std::atomic_bool holdLoad{false}, holdInstall{false}, entered{false}, exited{false};
    bool commitOnCancel = false;
};

void chooseVersion(FakeStore& store, const market::Entry& value) {
    for (auto& installed : store.snapshot.installed)
        if (installed.id == value.metadata.id) { installed.version = value.metadata.version; return; }
    store.snapshot.installed.push_back({value.metadata.id, value.metadata.version, QStringLiteral("sha256")});
}

PluginMarketWidget::Backend backend(const std::shared_ptr<FakeStore>& store) {
    PluginMarketWidget::Backend value;
    value.snapshot = [store](const std::atomic_bool* cancel) {
        ++store->snapshots;
        auto result = store->snapshot;
        result.cancelled = cancel && cancel->load();
        return result;
    };
    value.cachedCatalog = [store](const std::atomic_bool*) { return store->cached; };
    value.loadCatalog = [store](const QString& path, const std::atomic_bool* cancel) {
        ++store->loads;
        store->lastPath = path;
        store->entered.store(true);
        while (store->holdLoad.load() && !cancel->load()) QThread::msleep(2);
        store->exited.store(true);
        auto result = store->fresh;
        result.cancelled = cancel->load();
        return result;
    };
    value.install = [store](const market::Entry& item, const QString& path, const std::atomic_bool* cancel) {
        ++store->installs;
        store->lastId = item.metadata.id;
        store->lastPath = path;
        store->entered.store(true);
        while (store->holdInstall.load() && !cancel->load()) QThread::msleep(2);
        market::Result result;
        result.cancelled = cancel->load();
        result.error = store->operationError;
        if (result.error.isEmpty() && (!result.cancelled || store->commitOnCancel)) {
            chooseVersion(*store, item);
            result.changed = true;
            result.restartRequired = true;
        }
        store->exited.store(true);
        return result;
    };
    value.remove = [store](const QString& id, const std::atomic_bool*) {
        ++store->removes;
        store->lastId = id;
        market::Result result;
        result.error = store->operationError;
        if (result.error.isEmpty()) {
            store->snapshot.installed.removeIf([&](const market::Installed& installed) { return installed.id == id; });
            result.changed = true;
            result.restartRequired = true;
        }
        return result;
    };
    value.plan = [](const market::Entry& item, const market::Snapshot& snapshot,
                    const QList<janus::plugin::PluginEntry>&) {
        market::ActionPlan result;
        for (const auto& installed : snapshot.installed) if (installed.id == item.metadata.id) {
            result.canRemove = true;
            result.selectedVersion = installed.version;
        }
        result.compatible = item.host.platform == QStringLiteral("windows-x64");
        if (!result.compatible) { result.reason = QStringLiteral("Platform is incompatible"); return result; }
        if (!snapshot.trustError.isEmpty()) { result.reason = snapshot.trustError; return result; }
        if (!item.metadata.depends_on.isEmpty()) {
            result.dependencyDiagnostics = {QStringLiteral("Dependency is missing")};
            result.reason = QStringLiteral("Install the missing dependency first");
            return result;
        }
        result.canInstall = result.selectedVersion.isEmpty();
        result.canUpgrade = !result.selectedVersion.isEmpty() && result.selectedVersion != item.metadata.version;
        return result;
    };
    return value;
}

QPushButton* button(PluginMarketWidget& widget, const char* name) {
    return widget.findChild<QPushButton*>(QString::fromLatin1(name));
}
} // namespace

class PluginMarketWidgetTest final : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void cachedDirectorySearchAndPlainTextDetails();
    void missingEmptyAndSearchStatesDiffer();
    void unsignedHostCanRemoveOrphanWithoutInstalling();
    void orphanDetailsIdentifyRunningVersionMetadata();
    void builtinVersionCannotBeRemoved();
    void unusableUserVersionIsNotReportedAsPending();
    void incompatibleAndDependenciesDisableInstallation();
    void signedCatalogRefreshFailureKeepsPreviousRows();
    void localPackageInstallUpgradeAndRemoval();
    void operationFailureRecovers();
    void cancellationAfterCommitReportsActualState();
    void cancellationBeforeCommitAndShutdownDrain();
    void selectionCanChangeDuringInstall();
    void sourceFilterCompatibilityNotesAndRevokedRecovery();
};

void PluginMarketWidgetTest::initTestCase() {
    QStringList directories = QStandardPaths::standardLocations(QStandardPaths::FontsLocation);
#ifdef Q_OS_WIN
    const QString windowsDirectory = qEnvironmentVariable("WINDIR");
    if (!windowsDirectory.isEmpty()) directories.prepend(QDir(windowsDirectory).filePath(QStringLiteral("Fonts")));
#endif
    for (const auto& directory : directories)
        for (const auto& file : {QStringLiteral("msyh.ttc"), QStringLiteral("simhei.ttf"),
                                 QStringLiteral("NotoSansCJK-Regular.ttc")}) {
            const QString path = QDir(directory).filePath(file);
            if (!QFileInfo::exists(path)) continue;
            const int id = QFontDatabase::addApplicationFont(path);
            const auto families = QFontDatabase::applicationFontFamilies(id);
            if (id < 0 || families.isEmpty()) continue;
            QFont font;
            font.setFamilies(families);
            font.setPointSize(9);
            QApplication::setFont(font);
            return;
        }
}

void PluginMarketWidgetTest::cachedDirectorySearchAndPlainTextDetails() {
    auto store = std::make_shared<FakeStore>();
    PluginMarketWidget widget(backend(store));
    widget.ensureInitialized();
    QTRY_VERIFY(!widget.busy());
    QCOMPARE(store->snapshots.load(), 1);
    QCOMPARE(store->loads.load(), 0); // Opening the market does not fetch a network catalog.
    QCOMPARE(widget.visibleRowCount(), 2);
    widget.setSearch(QStringLiteral("ADA"));
    QCOMPARE(widget.visibleRowCount(), 1);
    widget.selectEntry(QStringLiteral("alpha"));
    QVERIFY(widget.detailText().contains(QStringLiteral("Alpha Paint")));
    QVERIFY(widget.detailText().contains(QStringLiteral("current-image-read")));
    QVERIFY(widget.detailText().contains(QStringLiteral("<b>Literal description, not HTML</b>")));
    QCOMPARE(widget.findChild<QLabel*>(QStringLiteral("marketDetail"))->textFormat(), Qt::PlainText);
    QVERIFY(widget.detailText().contains(qtTrId("声明权限（仅说明，尚非沙箱强制）：")));
    QVERIFY(button(widget, "marketInstall")->isEnabled());
    const QString screenshot = qEnvironmentVariable("JANUS_MARKET_UI_SCREENSHOT");
    if (!screenshot.isEmpty()) {
        widget.resize(980, 680);
        widget.show();
        QVERIFY(QTest::qWaitForWindowExposed(&widget));
        QVERIFY(QDir().mkpath(QFileInfo(screenshot).absolutePath()));
        QVERIFY(widget.grab().save(screenshot));
    }
    widget.setSearch(QStringLiteral("beta"));
    QCOMPARE(widget.visibleRowCount(), 1);
    QVERIFY(!button(widget, "marketInstall")->isEnabled()); // Filtered selection is cleared.
    widget.setSearch(QStringLiteral("missing-query"));
    QCOMPARE(widget.visibleRowCount(), 0);
    QCOMPARE(widget.findChild<QLabel*>(QStringLiteral("marketEmpty"))->text(), qtTrId("没有匹配的插件。"));
}

void PluginMarketWidgetTest::missingEmptyAndSearchStatesDiffer() {
    auto store = std::make_shared<FakeStore>();
    store->cached = {};
    store->cached.error = QStringLiteral("No verified catalog is cached");
    PluginMarketWidget widget(backend(store));
    widget.ensureInitialized();
    QTRY_VERIFY(!widget.busy());
    QVERIFY(!widget.property("catalogAvailable").toBool());
    QVERIFY(widget.statusText().contains(store->cached.error));
    store->fresh = catalog({});
    widget.refreshCatalog();
    QTRY_VERIFY(!widget.busy());
    QVERIFY(widget.property("catalogAvailable").toBool());
    QCOMPARE(widget.visibleRowCount(), 0);
    QCOMPARE(widget.findChild<QLabel*>(QStringLiteral("marketEmpty"))->text(), qtTrId("已验证的目录中暂无插件。"));
}

void PluginMarketWidgetTest::unsignedHostCanRemoveOrphanWithoutInstalling() {
    auto store = std::make_shared<FakeStore>();
    store->snapshot.trustError = QStringLiteral("The application is unsigned; publisher trust cannot be established");
    store->snapshot.installed = {{QStringLiteral("orphan"), QStringLiteral("1.2.3"), QStringLiteral("hash")}};
    PluginMarketWidget widget(backend(store));
    widget.ensureInitialized();
    QTRY_VERIFY(!widget.busy());
    QCOMPARE(widget.visibleRowCount(), 3);
    widget.selectEntry(QStringLiteral("alpha"));
    QVERIFY(!button(widget, "marketInstall")->isEnabled());
    QVERIFY(!button(widget, "marketLocalInstall")->isEnabled());
    widget.installSelected(QStringLiteral("untrusted.jplug"));
    QCOMPARE(store->installs.load(), 0);
    QVERIFY(widget.findChild<QLabel*>(QStringLiteral("marketTrust"))->text().contains(QStringLiteral("unsigned")));
    widget.selectEntry(QStringLiteral("orphan"));
    QVERIFY(button(widget, "marketRemove")->isEnabled());
    QVERIFY(widget.detailText().contains(qtTrId("此用户插件不在当前目录中，仍可移除用户版本。")));
    widget.removeSelected();
    QTRY_VERIFY(!widget.busy());
    QCOMPARE(store->removes.load(), 1);
    QCOMPARE(widget.visibleRowCount(), 2);
    QVERIFY(widget.statusText().contains(qtTrId("%1 的用户版本已移除，下次启动生效；若有随应用提供的版本，将恢复使用。")
        .arg(QStringLiteral("orphan"))));
}

void PluginMarketWidgetTest::orphanDetailsIdentifyRunningVersionMetadata() {
    auto store = std::make_shared<FakeStore>();
    store->snapshot.installed = {{QStringLiteral("orphan"), QStringLiteral("2.0.0"), QStringLiteral("hash")}};
    janus::plugin::PluginEntry running;
    running.metadata = entry(QStringLiteral("orphan"), QStringLiteral("1.0.0")).metadata;
    running.metadata.permissions = {QStringLiteral("old-version-permission")};
    running.state = janus::plugin::PluginState::Active;
    PluginMarketWidget widget(backend(store), {running});
    widget.ensureInitialized();
    QTRY_VERIFY(!widget.busy());
    widget.selectEntry(QStringLiteral("orphan"));
    QVERIFY(widget.detailText().contains(qtTrId("以下说明与权限来自当前运行版本，可能与下次启动的用户版本不同。")));
    QVERIFY(widget.detailText().contains(QStringLiteral("old-version-permission")));
    QVERIFY(widget.detailText().contains(qtTrId("下次启动：%1").arg(QStringLiteral("2.0.0"))));
    QVERIFY(!button(widget, "marketInstall")->isEnabled());
    QVERIFY(button(widget, "marketRemove")->isEnabled());
}

void PluginMarketWidgetTest::builtinVersionCannotBeRemoved() {
    auto store = std::make_shared<FakeStore>();
    janus::plugin::PluginEntry running;
    running.metadata = entry(QStringLiteral("alpha")).metadata;
    running.state = janus::plugin::PluginState::Active;
    PluginMarketWidget widget(backend(store), {running});
    widget.ensureInitialized();
    QTRY_VERIFY(!widget.busy());
    widget.selectEntry(QStringLiteral("alpha"));
    QVERIFY(button(widget, "marketRemove")->isHidden());
    QVERIFY(widget.detailText().contains(qtTrId("当前版本 %1").arg(QStringLiteral("1.0.0"))));
    widget.removeSelected();
    QCOMPARE(store->removes.load(), 0);
}

void PluginMarketWidgetTest::unusableUserVersionIsNotReportedAsPending() {
    auto store = std::make_shared<FakeStore>();
    market::Installed installed;
    installed.id = QStringLiteral("alpha");
    installed.version = QStringLiteral("1.0.0");
    installed.usable = false;
    store->snapshot.installed = {installed};
    PluginMarketWidget widget(backend(store));
    widget.ensureInitialized();
    QTRY_VERIFY(!widget.busy());
    widget.selectEntry(QStringLiteral("alpha"));
    QVERIFY(widget.detailText().contains(qtTrId("用户版本 %1 不可用").arg(QStringLiteral("1.0.0"))));
    QVERIFY(!widget.detailText().contains(qtTrId("下次启动：%1").arg(QStringLiteral("1.0.0"))));
    QVERIFY(button(widget, "marketRemove")->isEnabled());
}

void PluginMarketWidgetTest::incompatibleAndDependenciesDisableInstallation() {
    auto store = std::make_shared<FakeStore>();
    store->cached.entries[0].host.platform = QStringLiteral("other-platform");
    store->cached.entries[1].metadata.depends_on = {QStringLiteral("missing-plugin")};
    PluginMarketWidget widget(backend(store));
    widget.ensureInitialized();
    QTRY_VERIFY(!widget.busy());
    widget.selectEntry(QStringLiteral("alpha"));
    QVERIFY(!button(widget, "marketInstall")->isEnabled());
    QVERIFY(widget.detailText().contains(qtTrId("与当前应用不兼容")));
    widget.selectEntry(QStringLiteral("beta"));
    QVERIFY(!button(widget, "marketInstall")->isEnabled());
    QVERIFY(widget.detailText().contains(QStringLiteral("Dependency is missing")));
    widget.installSelected();
    QCOMPARE(store->installs.load(), 0);
}

void PluginMarketWidgetTest::signedCatalogRefreshFailureKeepsPreviousRows() {
    auto store = std::make_shared<FakeStore>();
    PluginMarketWidget widget(backend(store));
    widget.ensureInitialized();
    QTRY_VERIFY(!widget.busy());
    widget.selectEntry(QStringLiteral("alpha"));
    store->fresh = {};
    store->fresh.error = QStringLiteral("Detached catalog signature is invalid");
    widget.importCatalog(QStringLiteral("catalog.json"));
    QTRY_VERIFY(!widget.busy());
    QCOMPARE(store->lastPath, QStringLiteral("catalog.json"));
    QCOMPARE(widget.visibleRowCount(), 2);
    QVERIFY(widget.statusText().contains(QStringLiteral("signature is invalid")));
    QVERIFY(widget.detailText().contains(QStringLiteral("Alpha Paint")));
    store->fresh = catalog();
    store->fresh.expiresAt = QDateTime::currentDateTimeUtc().addSecs(-1);
    widget.refreshCatalog();
    QTRY_VERIFY(!widget.busy());
    QVERIFY(!button(widget, "marketInstall")->isEnabled());
    widget.installSelected();
    QCOMPARE(store->installs.load(), 0);
}

void PluginMarketWidgetTest::localPackageInstallUpgradeAndRemoval() {
    auto store = std::make_shared<FakeStore>();
    PluginMarketWidget widget(backend(store));
    widget.ensureInitialized();
    QTRY_VERIFY(!widget.busy());
    widget.selectEntry(QStringLiteral("alpha"));
    widget.installSelected(QStringLiteral("signed-alpha.jplug"));
    QTRY_VERIFY(!widget.busy());
    QCOMPARE(store->lastPath, QStringLiteral("signed-alpha.jplug"));
    QCOMPARE(store->installs.load(), 1);
    QVERIFY(widget.statusText().contains(qtTrId("%1 已安装，下次启动生效。").arg(QStringLiteral("Alpha Paint"))));
    QVERIFY(button(widget, "marketRemove")->isEnabled());
    QVERIFY(!button(widget, "marketInstall")->isEnabled());
    store->fresh = catalog({entry(QStringLiteral("alpha"), QStringLiteral("2.0.0"))});
    widget.refreshCatalog();
    QTRY_VERIFY(!widget.busy());
    QCOMPARE(button(widget, "marketInstall")->text(), qtTrId("升级"));
    QVERIFY(button(widget, "marketInstall")->isEnabled());
    widget.installSelected();
    QTRY_VERIFY(!widget.busy());
    QCOMPARE(store->installs.load(), 2);
    QVERIFY(widget.detailText().contains(qtTrId("下次启动：%1").arg(QStringLiteral("2.0.0"))));
    widget.removeSelected();
    QTRY_VERIFY(!widget.busy());
    QVERIFY(store->snapshot.installed.isEmpty());
    QVERIFY(button(widget, "marketInstall")->isEnabled());
    QVERIFY(button(widget, "marketRemove")->isHidden());
}

void PluginMarketWidgetTest::operationFailureRecovers() {
    auto store = std::make_shared<FakeStore>();
    store->operationError = QStringLiteral("Package signature verification failed");
    PluginMarketWidget widget(backend(store));
    widget.ensureInitialized();
    QTRY_VERIFY(!widget.busy());
    widget.selectEntry(QStringLiteral("alpha"));
    widget.installSelected(QStringLiteral("broken.jplug"));
    QTRY_VERIFY(!widget.busy());
    QCOMPARE(widget.statusText(), store->operationError);
    QVERIFY(store->snapshot.installed.isEmpty());
    QVERIFY(button(widget, "marketInstall")->isEnabled());
    QVERIFY(button(widget, "marketImport")->isEnabled());
    store->operationError.clear();
    widget.installSelected();
    QTRY_VERIFY(!widget.busy());
    QCOMPARE(store->snapshot.installed.size(), 1);
}

void PluginMarketWidgetTest::cancellationAfterCommitReportsActualState() {
    auto store = std::make_shared<FakeStore>();
    store->holdInstall.store(true);
    store->commitOnCancel = true;
    PluginMarketWidget widget(backend(store));
    widget.ensureInitialized();
    QTRY_VERIFY(!widget.busy());
    widget.selectEntry(QStringLiteral("alpha"));
    widget.installSelected();
    QTRY_VERIFY(store->entered.load());
    widget.cancelOperation();
    QTRY_VERIFY(!widget.busy());
    QVERIFY(store->exited.load());
    QCOMPARE(store->snapshot.installed.size(), 1);
    QVERIFY(widget.statusText().contains(qtTrId("%1 已安装，下次启动生效。").arg(QStringLiteral("Alpha Paint"))));
    QVERIFY(!widget.statusText().contains(qtTrId("操作已取消。")));
    QVERIFY(button(widget, "marketRemove")->isEnabled());
}

void PluginMarketWidgetTest::cancellationBeforeCommitAndShutdownDrain() {
    auto store = std::make_shared<FakeStore>();
    store->holdInstall.store(true);
    {
        PluginMarketWidget widget(backend(store));
        widget.ensureInitialized();
        QTRY_VERIFY(!widget.busy());
        widget.selectEntry(QStringLiteral("alpha"));
        widget.installSelected();
        QTRY_VERIFY(store->entered.load());
        widget.cancelOperation();
        QTRY_VERIFY(!widget.busy());
        QVERIFY(store->snapshot.installed.isEmpty());
        QCOMPARE(widget.statusText(), qtTrId("操作已取消。"));
        QVERIFY(button(widget, "marketInstall")->isEnabled());
        store->entered.store(false);
        store->exited.store(false);
        widget.installSelected();
        QTRY_VERIFY(store->entered.load());
        widget.shutdown();
    } // Destruction drains the private worker before the backend can disappear.
    QVERIFY(store->exited.load());
    QVERIFY(store->snapshot.installed.isEmpty());
}

void PluginMarketWidgetTest::selectionCanChangeDuringInstall() {
    auto store = std::make_shared<FakeStore>();
    store->holdInstall.store(true);
    PluginMarketWidget widget(backend(store));
    widget.ensureInitialized();
    QTRY_VERIFY(!widget.busy());
    widget.selectEntry(QStringLiteral("alpha"));
    widget.installSelected();
    QTRY_VERIFY(store->entered.load());
    widget.selectEntry(QStringLiteral("beta"));
    QVERIFY(widget.detailText().contains(QStringLiteral("Beta Viewer")));
    QVERIFY(!button(widget, "marketInstall")->isEnabled());
    store->holdInstall.store(false);
    QTRY_VERIFY(!widget.busy());
    QCOMPARE(store->lastId, QStringLiteral("alpha"));
    QVERIFY(widget.statusText().contains(QStringLiteral("Alpha Paint")));
    QVERIFY(widget.detailText().contains(QStringLiteral("Beta Viewer")));
    QVERIFY(button(widget, "marketInstall")->isEnabled());
}

void PluginMarketWidgetTest::sourceFilterCompatibilityNotesAndRevokedRecovery() {
    auto store = std::make_shared<FakeStore>();
    auto makeHostEntry = [](const QString& id, const QString& name, market::Maintainer maintainer) {
        market::Entry value = entry(id);
        value.metadata.name = name;
        value.host = market::currentHost();
        value.metadata.abi = value.host.abi;
        value.maintainer = maintainer;
        return value;
    };

    auto officialItem = makeHostEntry(QStringLiteral("com.janus.official-tool"), QStringLiteral("Official Tool"),
                                      market::Maintainer::Official);
    officialItem.compatibilityNote = QStringLiteral("<script>Requires AVX2 CPU</script>");

    auto thirdItem = makeHostEntry(QStringLiteral("org.vendor.third-tool"), QStringLiteral("Third-Party Filter"),
                                   market::Maintainer::ThirdParty);
    thirdItem.compatibilityNote = QStringLiteral("Windows 11 22H2 or later");

    auto withdrawnItem = makeHostEntry(QStringLiteral("org.vendor.withdrawn"), QStringLiteral("Withdrawn Codec"),
                                       market::Maintainer::ThirdParty);
    withdrawnItem.revoked = true;
    withdrawnItem.revocationReason = QStringLiteral("Out-of-bounds read in header parser");

    store->cached = catalog({officialItem, thirdItem, withdrawnItem});
    store->cached.revocations = {{QStringLiteral("com.janus.pulled"), QStringLiteral("1.0.0"),
                                  QStringLiteral("Pulled due to regression")}};

    market::Installed revokedInstalled;
    revokedInstalled.id = QStringLiteral("com.janus.pulled");
    revokedInstalled.version = QStringLiteral("1.0.0");
    revokedInstalled.usable = false;
    revokedInstalled.revoked = true;
    revokedInstalled.revocationReason = QStringLiteral("Pulled due to regression");
    store->snapshot.installed = {revokedInstalled};
    store->snapshot.warnings = {QStringLiteral("com.janus.pulled: Pulled due to regression")};

    auto realPlanBackend = backend(store);
    realPlanBackend.plan = [](const market::Entry& item, const market::Snapshot& snapshot,
                              const QList<janus::plugin::PluginEntry>& running) {
        return market::plan(item, snapshot, running);
    };

    PluginMarketWidget widget(realPlanBackend);
    widget.ensureInitialized();
    QTRY_VERIFY(!widget.busy());
    QCOMPARE(widget.visibleRowCount(), 4);
    QCOMPARE(widget.sourceFilter(), PluginMarketWidget::SourceFilter::All);

    // Filter chips isolate Official vs Third-Party catalog entries cleanly.
    button(widget, "marketFilterOfficial")->click();
    QCOMPARE(widget.sourceFilter(), PluginMarketWidget::SourceFilter::Official);
    QCOMPARE(widget.visibleRowCount(), 1);
    widget.selectEntry(QStringLiteral("com.janus.official-tool"));
    QVERIFY(widget.detailText().contains(qtTrId("来源：官方维护")));
    QVERIFY(widget.detailText().contains(QStringLiteral("<script>Requires AVX2 CPU</script>")));
    QVERIFY(button(widget, "marketInstall")->isEnabled());

    button(widget, "marketFilterThirdParty")->click();
    QCOMPARE(widget.sourceFilter(), PluginMarketWidget::SourceFilter::ThirdParty);
    QCOMPARE(widget.visibleRowCount(), 2);
    widget.selectEntry(QStringLiteral("org.vendor.third-tool"));
    QVERIFY(widget.detailText().contains(qtTrId("来源：第三方来源（经发布签名分发，由外部作者维护）")));
    QVERIFY(widget.detailText().contains(QStringLiteral("Windows 11 22H2 or later")));

    // Revoked catalog entry blocks install and renders danger action box.
    widget.selectEntry(QStringLiteral("org.vendor.withdrawn"));
    QVERIFY(widget.detailText().contains(qtTrId("已撤回")));
    QVERIFY(widget.detailText().contains(QStringLiteral("Out-of-bounds read in header parser")));
    QCOMPARE(widget.findChild<QFrame*>(QStringLiteral("marketActionBox"))->property("janusHubMsg").toString(),
             QStringLiteral("fail"));
    QVERIFY(!button(widget, "marketInstall")->isEnabled());
    QVERIFY(!button(widget, "marketLocalInstall")->isEnabled());
    widget.installSelected(QStringLiteral("withdrawn.jplug"));
    QCOMPARE(store->installs.load(), 0);

    // Return to All filter: installed revoked orphan offers 1-click user version removal.
    button(widget, "marketFilterAll")->click();
    QCOMPARE(widget.visibleRowCount(), 4);
    widget.selectEntry(QStringLiteral("com.janus.pulled"));
    QVERIFY(widget.detailText().contains(qtTrId("已撤回 %1").arg(QStringLiteral("1.0.0"))));
    QVERIFY(widget.detailText().contains(QStringLiteral("Pulled due to regression")));
    QVERIFY(!button(widget, "marketInstall")->isEnabled());
    QVERIFY(button(widget, "marketRemove")->isEnabled());
    widget.removeSelected();
    QTRY_VERIFY(!widget.busy());
    QCOMPARE(store->removes.load(), 1);
    QCOMPARE(widget.visibleRowCount(), 3);

    // Regression: Job::Catalog must run loadCatalog() BEFORE snapshot() so newly revoked
    // installed plugins reflect revoked status immediately after catalog refresh.
    int loadOrder = 0;
    int snapshotOrder = 0;
    int seq = 0;
    auto orderBackend = realPlanBackend;
    orderBackend.loadCatalog = [&](const QString& p, const std::atomic_bool* c) {
        loadOrder = ++seq;
        market::Installed newlyRevoked;
        newlyRevoked.id = QStringLiteral("com.janus.official-tool");
        newlyRevoked.version = QStringLiteral("1.0.0");
        newlyRevoked.usable = false;
        newlyRevoked.revoked = true;
        newlyRevoked.revocationReason = QStringLiteral("Just revoked in new catalog");
        store->snapshot.installed = {newlyRevoked};
        return realPlanBackend.loadCatalog(p, c);
    };
    orderBackend.snapshot = [&](const std::atomic_bool* c) {
        snapshotOrder = ++seq;
        return realPlanBackend.snapshot(c);
    };
    store->fresh = catalog({officialItem});
    PluginMarketWidget orderWidget(orderBackend);
    orderWidget.ensureInitialized();
    QTRY_VERIFY(!orderWidget.busy());
    seq = 0; loadOrder = 0; snapshotOrder = 0;
    orderWidget.refreshCatalog();
    QTRY_VERIFY(!orderWidget.busy());
    QVERIFY2(loadOrder > 0 && snapshotOrder > loadOrder,
             "loadCatalog must run before snapshot during catalog refresh");
    orderWidget.selectEntry(QStringLiteral("com.janus.official-tool"));
    QVERIFY(orderWidget.detailText().contains(QStringLiteral("Just revoked in new catalog")));
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(PluginMarketWidget, PluginMarketWidgetTest)
#include "PluginMarketWidgetTest.moc"
