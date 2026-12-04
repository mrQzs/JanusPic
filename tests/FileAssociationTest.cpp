// F34 片1 纯核心:文件关联格式目录 / 关联状态纯逻辑 / 注销全部关联 /
// 默认应用探测冒烟。纯逻辑跨平台严格断言;注册表与 COM 用例 Win 门控。
#include "FileAssociation.h"

#include <QCoreApplication>
#include <QScopeGuard>
#include <QSet>
#include <QSettings>
#include <QThread>
#include <QtTest/QtTest>

#ifdef Q_OS_WIN
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <objbase.h>
#endif

using namespace janus::ui::fileassoc;

namespace {
// 失败安全清理:注入根用完即清(断言中途退出也生效)。根带 pid 防碰撞。
struct RootGuard {
    QString root;
    ~RootGuard() { QSettings(root, QSettings::NativeFormat).clear(); }
};
QString testRoot(const char* tag) {
    return QStringLiteral("HKEY_CURRENT_USER\\Software\\JanusPicTestFA_%1_%2")
        .arg(QLatin1String(tag))
        .arg(QCoreApplication::applicationPid());
}
}  // namespace

class FileAssociationTest : public QObject {
    Q_OBJECT
private slots:
    // ── 格式目录:分区、展平集、主格式组 ──
    void catalogPartitionsExpectedFormats() {
        // 展平集须与既有注册清单(SettingsDialog kFormats)一致,否则注销漏清。
        const QStringList expected{
            QStringLiteral("jpg"),  QStringLiteral("jpeg"), QStringLiteral("png"),
            QStringLiteral("gif"),  QStringLiteral("bmp"),  QStringLiteral("webp"),
            QStringLiteral("tif"),  QStringLiteral("tiff"), QStringLiteral("heic"),
            QStringLiteral("avif"), QStringLiteral("jxl"),  QStringLiteral("svg"),
            QStringLiteral("ico"),  QStringLiteral("arw"),  QStringLiteral("cr2")};
        QStringList got = allFormats();
        QStringList exp = expected;
        got.sort();
        exp.sort();
        QCOMPARE(got, exp);

        // 无跨组重复。
        QSet<QString> seen;
        for (const auto& g : formatCatalog())
            for (const auto& e : g.exts) {
                QVERIFY2(!seen.contains(e), qPrintable(e));
                seen.insert(e);
            }
        QCOMPARE(int(seen.size()), expected.size());

        // 恰一个主格式组;commonFormats() 即其扩展且为 allFormats() 子集。
        int mains = 0;
        for (const auto& g : formatCatalog())
            if (g.main) ++mains;
        QCOMPARE(mains, 1);
        QVERIFY(!commonFormats().isEmpty());
        for (const auto& e : commonFormats())
            QVERIFY2(allFormats().contains(e), qPrintable(e));
    }

    // ── 片1 复核修正(中1):族闭包——部分族集合补齐,防注册器精确集语义拆族 ──
    void familyClosureCompletesFamilies() {
        // 只点名 jpg → 补齐 jpeg(注册器会移除未入选扩展,部分族会拆散关联)。
        QCOMPARE(familyClosure({QStringLiteral("jpg")}),
                 (QStringList{QStringLiteral("jpg"), QStringLiteral("jpeg")}));
        // tiff 点名 → tif 补齐,保目录序(tif 在前)。
        QCOMPARE(familyClosure({QStringLiteral("tiff")}),
                 (QStringList{QStringLiteral("tif"), QStringLiteral("tiff")}));
        // 已闭包集合幂等;跨族多点名按目录序输出。
        QCOMPARE(familyClosure({QStringLiteral("png"), QStringLiteral("jpeg")}),
                 (QStringList{QStringLiteral("jpg"), QStringLiteral("jpeg"),
                              QStringLiteral("png")}));
        // 归一(大小写/空白);目录外扩展保留附尾;空入参恒空。
        QCOMPARE(familyClosure({QStringLiteral(" JPG ")}),
                 (QStringList{QStringLiteral("jpg"), QStringLiteral("jpeg")}));
        QCOMPARE(familyClosure({QStringLiteral("xyz")}),
                 QStringList{QStringLiteral("xyz")});
        QVERIFY(familyClosure({}).isEmpty());
    }

    // ── 确认轮修正(低):待接管族数聚合(设置横幅/主窗提示共用口径) ──
    void pendingFamilyCountAggregatesToFamilies() {
        QCOMPARE(pendingFamilyCount({}), 0);
        // JPEG 双扩展同族只计 1(「N 种常用图片格式」不得数成 2)。
        QCOMPARE(pendingFamilyCount(
                     {QStringLiteral("jpg"), QStringLiteral("jpeg")}), 1);
        QCOMPARE(pendingFamilyCount(
                     {QStringLiteral("jpeg"), QStringLiteral("png")}), 2);
        // 全部主格式待接管:6 个扩展 = 5 个族。
        QCOMPARE(pendingFamilyCount(commonFormats()), 5);
        // 目录外扩展不计族。
        QCOMPARE(pendingFamilyCount({QStringLiteral("xyz")}), 0);
    }

    // ── S-SETTINGS 片1:条目层(设计 .fmt 富卡)与展平集的派生一致性 ──
    void catalogEntriesFlattenToGroupExts() {
        for (const auto& g : formatCatalog()) {
            QVERIFY2(!g.entries.isEmpty(), qPrintable(g.id));
            QStringList flat;
            QSet<QString> firsts;
            for (const auto& e : g.entries) {
                QVERIFY2(!e.name.isEmpty(), qPrintable(g.id));
                QVERIFY2(!e.exts.isEmpty(), qPrintable(e.name));
                // 首扩展是磁贴 objectName(assoc_<首扩展>),须组内唯一。
                QVERIFY2(!firsts.contains(e.exts.first()), qPrintable(e.name));
                firsts.insert(e.exts.first());
                flat += e.exts;
            }
            // 展平派生不变式:注销/注册清单来自 exts,条目仅是 UI 分卡视图,
            // 两者必须逐序一致(机器派生保证;此测防日后手改回两份)。
            QCOMPARE(flat, g.exts);
        }
    }

    // ── computeAssocSummary:注册计数 / 分组计数 / 待接管集 ──
    void computeSummaryCountsRegisteredAndGroups() {
        // 已注册 jpg/png/heic;有效默认仅 jpg 是本程序。
        const QStringList selected{
            QStringLiteral("jpg"), QStringLiteral("png"), QStringLiteral("heic")};
        auto isDefault = [](const QString& e) { return e == QLatin1String("jpg"); };

        const AssocSummary s = computeAssocSummary(selected, isDefault);
        QCOMPARE(s.total, 15);
        QCOMPARE(s.registered, 3);
        // 目录序:common / modern / raw → [2,1,0]
        QCOMPARE(s.perGroupRegistered, (QList<int>{2, 1, 0}));
        // 主格式(6)中非本程序默认者:除 jpg 外 5 个。
        QStringList notDef = s.commonNotDefault;
        notDef.sort();
        QStringList expNotDef{QStringLiteral("bmp"), QStringLiteral("gif"),
                              QStringLiteral("jpeg"), QStringLiteral("png"),
                              QStringLiteral("webp")};
        expNotDef.sort();
        QCOMPARE(notDef, expNotDef);
        QVERIFY(s.bannerVisible());
    }

    void computeSummaryNormalizesSelectedCaseAndSpace() {
        const QStringList selected{QStringLiteral("  JPG "), QStringLiteral("Png")};
        auto never = [](const QString&) { return false; };
        const AssocSummary s = computeAssocSummary(selected, never);
        QCOMPARE(s.registered, 2);   // 归一后仍命中 jpg/png
    }

    void computeSummaryBannerHiddenWhenAllDefault() {
        auto always = [](const QString&) { return true; };
        const AssocSummary s = computeAssocSummary(allFormats(), always);
        QVERIFY(s.commonNotDefault.isEmpty());
        QVERIFY(!s.bannerVisible());
        QCOMPARE(s.registered, s.total);
    }

    void computeSummaryBannerFullWhenNoneDefault() {
        auto never = [](const QString&) { return false; };
        const AssocSummary s = computeAssocSummary(QStringList{}, never);
        QStringList a = s.commonNotDefault, b = commonFormats();
        a.sort();
        b.sort();
        QCOMPARE(a, b);   // 全部主格式待接管
        QCOMPARE(s.registered, 0);
    }

    void computeSummaryNullPredicateTreatsAsNotDefault() {
        const AssocSummary s = computeAssocSummary(QStringList{}, nullptr);
        QCOMPARE(int(s.commonNotDefault.size()), commonFormats().size());
    }

    // ── registeredExtensions:注册事实回读(片2 复核修正) ──
    void registeredExtensionsRequiresDualKeys() {
#ifndef Q_OS_WIN
        // 非 Windows 恒空(呈现降级,不假报)。
        QVERIFY(registeredExtensions(QStringLiteral("whatever")).isEmpty());
#else
        const QString root = testRoot("readback");
        RootGuard guard{root};
        QSettings(root, QSettings::NativeFormat).clear();
        // 干净根 → 空。
        QVERIFY(registeredExtensions(root).isEmpty());
        // 注册指针须指向由 root 派生的本能力树(确认轮:指错处即孤儿)。
        const QString capPath =
            root.mid(root.indexOf(QLatin1Char('\\')) + 1)
            + QStringLiteral("\\JanusPic\\Capabilities");
        {
            QSettings sw(root, QSettings::NativeFormat);
            // 全局锚点(片4 复核 M2+确认轮):ProgId open command +
            // ApplicationDescription(必需项)+ 指向正确的注册指针,
            // 缺任一则全部不算(下方再验负向与孤儿形态)。
            sw.setValue(QStringLiteral(
                            "Classes/JanusPic.Image/shell/open/command/."),
                        QStringLiteral("\"C:\\App\\JanusPic.exe\" \"%1\""));
            sw.setValue(QStringLiteral(
                            "JanusPic/Capabilities/ApplicationDescription"),
                        QStringLiteral("JanusPic 图片查看器"));
            sw.setValue(QStringLiteral("RegisteredApplications/JanusPic"),
                        capPath);
            // jpg:双键齐 → 计入。
            sw.setValue(
                QStringLiteral("Classes/.jpg/OpenWithProgids/JanusPic.Image"),
                QString());
            sw.setValue(
                QStringLiteral("JanusPic/Capabilities/FileAssociations/.jpg"),
                QStringLiteral("JanusPic.Image"));
            // png:只有 OpenWithProgids(能力清单缺失)→ 不计。
            sw.setValue(
                QStringLiteral("Classes/.png/OpenWithProgids/JanusPic.Image"),
                QString());
            // gif:只有能力映射(候选缺失)→ 不计。
            sw.setValue(
                QStringLiteral("JanusPic/Capabilities/FileAssociations/.gif"),
                QStringLiteral("JanusPic.Image"));
            // heic:能力映射指向他程序 ProgId → 不计。
            sw.setValue(
                QStringLiteral("Classes/.heic/OpenWithProgids/JanusPic.Image"),
                QString());
            sw.setValue(
                QStringLiteral("JanusPic/Capabilities/FileAssociations/.heic"),
                QStringLiteral("SomeOther.App"));
            sw.sync();
        }
        QCOMPARE(registeredExtensions(root),
                 QStringList{QStringLiteral("jpg")});
        // 负向(确认轮):注册指针指错处 → 能力树成孤儿,全部不算。
        {
            QSettings sw(root, QSettings::NativeFormat);
            sw.setValue(QStringLiteral("RegisteredApplications/JanusPic"),
                        QStringLiteral("Software\\X\\JanusPic\\Capabilities"));
            sw.sync();
        }
        QVERIFY(registeredExtensions(root).isEmpty());
        // 负向(确认轮):缺必需的 ApplicationDescription → 全部不算。
        {
            QSettings sw(root, QSettings::NativeFormat);
            sw.setValue(QStringLiteral("RegisteredApplications/JanusPic"),
                        capPath);   // 指针复原
            sw.remove(QStringLiteral(
                "JanusPic/Capabilities/ApplicationDescription"));
            sw.sync();
        }
        QVERIFY(registeredExtensions(root).isEmpty());
        {
            QSettings sw(root, QSettings::NativeFormat);
            sw.setValue(QStringLiteral(
                            "JanusPic/Capabilities/ApplicationDescription"),
                        QStringLiteral("JanusPic 图片查看器"));   // 复原
            sw.sync();
        }
        QCOMPARE(registeredExtensions(root),
                 QStringList{QStringLiteral("jpg")});
        // 孤儿残留(片4 复核 M2):ProgId 树被删(注销先删 ProgId、后续
        // 部分失败的形态)——外壳会忽略指向死 ProgId 的候选,逐扩展双键
        // 仍在也全部不算已关联。
        QSettings(root, QSettings::NativeFormat)
            .remove(QStringLiteral("Classes/JanusPic.Image"));
        QVERIFY(registeredExtensions(root).isEmpty());
#endif
    }

    // ── shouldOfferOnboarding:首运行引导判定(片4) ──
    void shouldOfferOnboardingGates() {
        QVERIFY(shouldOfferOnboarding(false, false));
        QVERIFY(!shouldOfferOnboarding(true, false));    // 不再提示
        QVERIFY(!shouldOfferOnboarding(false, true));    // 已探测过
        QVERIFY(!shouldOfferOnboarding(true, true));
    }

    // ── unregisterAllAssociations:清自有键、留他程序关联 ──
    void unregisterRemovesOwnKeysKeepsOthers() {
#ifndef Q_OS_WIN
        QSKIP("Windows 注册表专属");
#else
        const QString root = testRoot("unreg");
        RootGuard guard{root};
        QSettings(root, QSettings::NativeFormat).clear();

        // 预置 register 会写下的全套键 + 两处他程序 OpenWithProgids(须存活)。
        {
            QSettings sw(root, QSettings::NativeFormat);
            sw.setValue(QStringLiteral("Classes/JanusPic.Image/."),
                        QStringLiteral("JanusPic 图片"));
            sw.setValue(QStringLiteral("Classes/JanusPic.Image/DefaultIcon/."),
                        QStringLiteral("C:\\Windows\\System32\\imageres.dll,-72"));
            sw.setValue(
                QStringLiteral("Classes/JanusPic.Image/shell/open/command/."),
                QStringLiteral("\"C:\\App\\JanusPic.exe\" \"%1\""));
            sw.setValue(QStringLiteral("JanusPic/Capabilities/ApplicationName"),
                        QStringLiteral("JanusPic"));
            sw.setValue(
                QStringLiteral("JanusPic/Capabilities/FileAssociations/.jpg"),
                QStringLiteral("JanusPic.Image"));
            sw.setValue(
                QStringLiteral("Classes/.jpg/OpenWithProgids/JanusPic.Image"),
                QString());
            sw.setValue(
                QStringLiteral("Classes/.png/OpenWithProgids/JanusPic.Image"),
                QString());
            sw.setValue(QStringLiteral("RegisteredApplications/JanusPic"),
                        QStringLiteral("Software\\JanusPic\\Capabilities"));
            // 他程序关联:注销后必须原封不动。
            sw.setValue(
                QStringLiteral("Classes/.jpg/OpenWithProgids/SomeOther.App"),
                QString());
            sw.setValue(QStringLiteral("Classes/.jpg/."),
                        QStringLiteral("SomeOther.App"));
            // 应用自有配置(HKCU\Software\JanusPic 下、非 Capabilities):注销后
            // 必须存活(Codex 复核 P2:曾整棵 remove("JanusPic") 误删无关状态)。
            sw.setValue(QStringLiteral("JanusPic/RecentDir"),
                        QStringLiteral("D:\\pics"));
            sw.setValue(QStringLiteral("JanusPic/window/geometry"),
                        QStringLiteral("100,100,800,600"));
            sw.sync();
        }

        QVERIFY(unregisterAllAssociations(root));

        QSettings v(root, QSettings::NativeFormat);
        v.sync();
        QVERIFY(!v.contains(QStringLiteral("Classes/JanusPic.Image/.")));
        QVERIFY(!v.contains(
            QStringLiteral("Classes/JanusPic.Image/shell/open/command/.")));
        QVERIFY(!v.contains(
            QStringLiteral("JanusPic/Capabilities/ApplicationName")));
        QVERIFY(!v.contains(
            QStringLiteral("JanusPic/Capabilities/FileAssociations/.jpg")));
        QVERIFY(!v.contains(QStringLiteral("RegisteredApplications/JanusPic")));
        QVERIFY(!v.contains(
            QStringLiteral("Classes/.jpg/OpenWithProgids/JanusPic.Image")));
        QVERIFY(!v.contains(
            QStringLiteral("Classes/.png/OpenWithProgids/JanusPic.Image")));
        // 他程序关联存活(只删自有 ProgId,不误伤系统扩展键)。
        QVERIFY(v.contains(
            QStringLiteral("Classes/.jpg/OpenWithProgids/SomeOther.App")));
        QCOMPARE(v.value(QStringLiteral("Classes/.jpg/.")).toString(),
                 QStringLiteral("SomeOther.App"));
        // 应用自有配置存活(只删 JanusPic\Capabilities,不动 JanusPic 其余键)。
        QCOMPARE(v.value(QStringLiteral("JanusPic/RecentDir")).toString(),
                 QStringLiteral("D:\\pics"));
        QCOMPARE(v.value(QStringLiteral("JanusPic/window/geometry")).toString(),
                 QStringLiteral("100,100,800,600"));
#endif
    }

    void unregisterOnCleanRootSucceeds() {
#ifndef Q_OS_WIN
        QSKIP("Windows 注册表专属");
#else
        const QString root = testRoot("clean");
        RootGuard guard{root};
        QSettings(root, QSettings::NativeFormat).clear();
        // 从未注册过 → 注销应报成功(全键本就不存在)。
        QVERIFY(unregisterAllAssociations(root));
#endif
    }

    // ── registerFileAssociations:注册→回读→部分更新→注销闭环与负向测试 ──
    void registerFileAssociationsRoundTripAndNegative() {
#ifndef Q_OS_WIN
        QSKIP("Windows 注册表专属");
#else
        const QString root = testRoot("roundtrip");
        RootGuard guard{root};
        QSettings(root, QSettings::NativeFormat).clear();
        const QString exe = QStringLiteral("C:\\App\\JanusPic.exe");

        // 1. 注册 jpg + jpeg + png -> 回读一致
        const QStringList initial{QStringLiteral("jpg"), QStringLiteral("jpeg"),
                                  QStringLiteral("png")};
        QVERIFY(registerFileAssociations(initial, allFormats(), exe, root));
        QCOMPARE(registeredExtensions(root), initial);
        QCOMPARE(registeredExePath(root), exe);

        // 2. 部分更新(移除 png) -> png 双键均移除,jpg/jpeg 保留
        const QStringList updated{QStringLiteral("jpg"), QStringLiteral("jpeg")};
        QVERIFY(registerFileAssociations(updated, allFormats(), exe, root));
        QCOMPARE(registeredExtensions(root), updated);
        QSettings sw(root, QSettings::NativeFormat);
        QVERIFY(!sw.contains(
            QStringLiteral("Classes/.png/OpenWithProgids/JanusPic.Image")));
        QVERIFY(!sw.contains(
            QStringLiteral("JanusPic/Capabilities/FileAssociations/.png")));

        // 3. 注销全部 -> 回读为空
        QVERIFY(unregisterAllAssociations(root));
        QVERIFY(registeredExtensions(root).isEmpty());
        QVERIFY(registeredExePath(root).isEmpty());

        // 4. 负向路径(未知/不可写根):winValueDefinitelyAbsent 拒认未知根且 sync 失败闭环返回 false
        const QString badRoot = QStringLiteral("HKEY_USERS\\JanusPicNonExistent_%1")
                                    .arg(QCoreApplication::applicationPid());
        QVERIFY(!registerFileAssociations(
            {QStringLiteral("jpg")}, {QStringLiteral("jpg"), QStringLiteral("png")},
            exe, badRoot));
#endif
    }

    // ── DefaultAppProbe:Win 冒烟(不断言真实系统态,仅不崩溃/可调用)──
    void defaultAppProbeSmoke() {
#ifndef Q_OS_WIN
        QSKIP("Windows COM 专属");
#else
        DefaultAppProbe probe;
        // 任一扩展查询都应正常返回布尔(COM 建不起时走 UserChoice 回退)。
        const bool a = probe.isDefaultFor(QStringLiteral("jpg"));
        const bool b = probe.isDefaultFor(QStringLiteral("PNG"));  // 大小写不敏感
        Q_UNUSED(a);
        Q_UNUSED(b);
        // 空扩展安全。
        QVERIFY(!probe.isDefaultFor(QString()));
        // 便捷子集不超过输入集。
        const QStringList sub = probe.defaultExtensions(allFormats());
        QVERIFY(sub.size() <= allFormats().size());
        for (const auto& e : sub)
            QVERIFY(allFormats().contains(e));
#endif
    }

    void defaultExtensionsMatchesIndividualProbeAcrossApartments() {
#ifndef Q_OS_WIN
        QSKIP("Windows COM 专属");
#else
        DefaultAppProbe probe;
        QVERIFY(probe.defaultExtensions({}).isEmpty());

        QStringList inputs = allFormats();
        inputs << QString() << QStringLiteral("  ") << QStringLiteral("JPG")
               << QStringLiteral(" Png ");

        auto expectedIndividual = [&](const QStringList& list) {
            QStringList out;
            for (const QString& e : list)
                if (probe.isDefaultFor(e)) out << e;
            return out;
        };

        // 1. STA main thread
        QCOMPARE(probe.defaultExtensions(inputs), expectedIndividual(inputs));

        // 2. MTA worker thread (exercises RPC_E_CHANGED_MODE inside ComApartmentScope)
        QStringList mtaBatched;
        QStringList mtaSingle;
        auto* worker = QThread::create([&] {
            const HRESULT hr = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            const auto uninit = qScopeGuard([hr] {
                if (hr == S_OK || hr == S_FALSE) ::CoUninitialize();
            });
            mtaBatched = probe.defaultExtensions(inputs);
            mtaSingle = expectedIndividual(inputs);
        });
        QVERIFY(worker != nullptr);
        worker->start();
        QVERIFY(worker->wait(10000));
        delete worker;
        QCOMPARE(mtaBatched, mtaSingle);
#endif
    }

    void defaultExtensionsHoistsComAndFallsBackPerExtension() {
        struct FakeReg {
            int id = 1;
        } fakeReg;

        const QStringList inputs{
            QString(), QStringLiteral("   "), QStringLiteral("JPG"),
            QStringLiteral(" png "), QStringLiteral("webp")};

        // 1. Happy path: CoCreateInstance hoisted once across all non-empty items;
        // empty/whitespace entries skipped; original casing preserved in return list;
        // partial QueryCurrentDefault failure falls back per extension without breaking loop.
        int createCount = 0;
        int releaseCount = 0;
        QStringList queried;
        QStringList fallbackCalls;
        const QStringList got = janus::ui::fileassoc::detail::collectDefaultExtensions(
            inputs, true,
            [&]() -> FakeReg* {
                ++createCount;
                return &fakeReg;
            },
            [&](FakeReg* reg, const QString& extLower) -> bool {
                Q_ASSERT(reg == &fakeReg);
                queried << extLower;
                if (extLower == QLatin1String("png")) {
                    // Simulate QueryCurrentDefault failure -> per-extension fallback returns false.
                    fallbackCalls << extLower;
                    return false;
                }
                return extLower == QLatin1String("jpg") || extLower == QLatin1String("webp");
            },
            [&](FakeReg* reg) {
                QCOMPARE(reg, &fakeReg);
                ++releaseCount;
            });
        QCOMPARE(createCount, 1);
        QCOMPARE(releaseCount, 1);
        QCOMPARE(queried, (QStringList{QStringLiteral("jpg"), QStringLiteral("png"),
                                       QStringLiteral("webp")}));
        QCOMPARE(fallbackCalls, QStringList{QStringLiteral("png")});
        QCOMPARE(got, (QStringList{QStringLiteral("JPG"), QStringLiteral("webp")}));

        // 2. CoCreateInstance failure: created once, returns nullptr, falls back per non-empty item,
        // release never invoked.
        createCount = 0;
        releaseCount = 0;
        QStringList nullFallbackExts;
        const QStringList failCreateGot = janus::ui::fileassoc::detail::collectDefaultExtensions(
            inputs, true,
            [&]() -> FakeReg* {
                ++createCount;
                return nullptr;
            },
            [&](FakeReg* reg, const QString& extLower) -> bool {
                Q_ASSERT(reg == nullptr);
                nullFallbackExts << extLower;
                return extLower == QLatin1String("png");
            },
            [&](FakeReg*) { ++releaseCount; });
        QCOMPARE(createCount, 1);
        QCOMPARE(releaseCount, 0);
        QCOMPARE(nullFallbackExts, (QStringList{QStringLiteral("jpg"), QStringLiteral("png"),
                                                QStringLiteral("webp")}));
        QCOMPARE(failCreateGot, QStringList{QStringLiteral(" png ")});

        // 3. !comUsable: createReg never called, falls back cleanly.
        createCount = 0;
        releaseCount = 0;
        const QStringList unusableGot = janus::ui::fileassoc::detail::collectDefaultExtensions(
            inputs, false,
            [&]() -> FakeReg* {
                ++createCount;
                return &fakeReg;
            },
            [](FakeReg* reg, const QString& extLower) -> bool {
                Q_ASSERT(reg == nullptr);
                return extLower == QLatin1String("jpg");
            },
            [&](FakeReg*) { ++releaseCount; });
        QCOMPARE(createCount, 0);
        QCOMPARE(releaseCount, 0);
        QCOMPARE(unusableGot, QStringList{QStringLiteral("JPG")});

        // 4. Empty input list skips COM entirely.
        createCount = 0;
        QVERIFY(janus::ui::fileassoc::detail::collectDefaultExtensions(
                    {}, true,
                    [&]() -> FakeReg* {
                        ++createCount;
                        return &fakeReg;
                    },
                    [](FakeReg*, const QString&) { return true; },
                    [](FakeReg*) {})
                    .isEmpty());
        QCOMPARE(createCount, 0);
    }

#ifdef Q_OS_MACOS
    void launchServicesProbeSmokeMac() {
        DefaultAppProbe probe;
        QVERIFY(!probe.isDefaultFor(QString()));
        const bool jpgDefault = probe.isDefaultFor(QStringLiteral("jpg"));
        Q_UNUSED(jpgDefault);
        const QStringList sub = probe.defaultExtensions(allFormats());
        QVERIFY(sub.size() <= allFormats().size());
        for (const QString& ext : sub)
            QVERIFY(allFormats().contains(ext));
    }
#endif
};

#include "SuiteRunner.h"
JANUS_TEST_GUI_MAIN(FileAssociation, FileAssociationTest)
#include "FileAssociationTest.moc"
