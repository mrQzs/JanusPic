#include "SettingsDialog.h"

#include "janus/core/ICoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/core/SafeSaver.h"
#include "janus/base/ConfigStore.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/IThemeService.h"
#include "janus/plugin/ServiceLocator.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QRadioButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QStackedWidget>
#include <QVBoxLayout>
#include <QWidget>

namespace janus::ui {

namespace {
constexpr auto kKeybindingsCommandId = "com.janus.keybindings.manager";

struct PresetVals { int mb; int mp; };
PresetVals valuesFor(const QString& preset) {
    if (preset == QLatin1String("low"))         return {128, 16};
    if (preset == QLatin1String("performance")) return {512, 64};
    return {256, 32};   // balanced
}
}  // namespace

SettingsDialog::SettingsDialog(janus::core::ICoreContext* ctx, QWidget* parent)
    : QDialog(parent), m_ctx(ctx) {
    setWindowTitle(QStringLiteral("设置"));
    resize(720, 520);

    m_nav   = new QListWidget(this);
    m_nav->setFixedWidth(160);
    m_stack = new QStackedWidget(this);
    connect(m_nav, &QListWidget::currentRowChanged, m_stack, &QStackedWidget::setCurrentIndex);

    addPage(QStringLiteral("外观与主题"), buildAppearancePage());
    addPage(QStringLiteral("性能与缓存"), buildPerformancePage());
    addPage(QStringLiteral("常规"), buildGeneralPage());
    if (QWidget* keys = buildKeysPage()) { m_hasKeysPage = true; addPage(QStringLiteral("快捷键"), keys); }
    if (m_nav->count() > 0) m_nav->setCurrentRow(0);

    auto* body = new QHBoxLayout;
    body->addWidget(m_nav);
    body->addWidget(m_stack, 1);

    auto* restore = new QPushButton(QStringLiteral("恢复默认"), this);
    restore->setObjectName(QStringLiteral("btnRestoreDefaults"));
    connect(restore, &QPushButton::clicked, this, &SettingsDialog::restoreDefaults);
    auto* closeBtn = new QPushButton(QStringLiteral("关闭"), this);
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::accept);
    auto* foot = new QHBoxLayout;
    foot->addWidget(restore);
    foot->addStretch(1);
    foot->addWidget(closeBtn);

    auto* root = new QVBoxLayout(this);
    root->addLayout(body, 1);
    root->addLayout(foot);
}

void SettingsDialog::addPage(const QString& title, QWidget* page) {
    m_nav->addItem(title);
    m_stack->addWidget(page);
}

QWidget* SettingsDialog::buildAppearancePage() {
    auto* page = new QWidget(this);
    page->setObjectName(QStringLiteral("appearancePage"));

    auto* ts = (m_ctx && m_ctx->services())
        ? m_ctx->services()->get<janus::plugin::IThemeService>() : nullptr;

    // 主题:浅色/深色,经主题服务即时切换。
    m_themeLight = new QRadioButton(QStringLiteral("浅色"), page);
    m_themeLight->setObjectName(QStringLiteral("themeLight"));
    m_themeDark = new QRadioButton(QStringLiteral("深色"), page);
    m_themeDark->setObjectName(QStringLiteral("themeDark"));
    auto* themeGroup = new QButtonGroup(page);
    themeGroup->addButton(m_themeLight);
    themeGroup->addButton(m_themeDark);
    {
        QSignalBlocker bl(m_themeLight);
        QSignalBlocker bd(m_themeDark);
        const bool dark = ts && ts->mode() == janus::plugin::ThemeMode::Dark;
        m_themeLight->setChecked(!dark);
        m_themeDark->setChecked(dark);
    }
    connect(m_themeDark, &QRadioButton::toggled, page, [this](bool on) {
        if (!on) return;
        if (auto* t = (m_ctx && m_ctx->services())
                ? m_ctx->services()->get<janus::plugin::IThemeService>() : nullptr)
            t->setMode(janus::plugin::ThemeMode::Dark);
    });
    connect(m_themeLight, &QRadioButton::toggled, page, [this](bool on) {
        if (!on) return;
        if (auto* t = (m_ctx && m_ctx->services())
                ? m_ctx->services()->get<janus::plugin::IThemeService>() : nullptr)
            t->setMode(janus::plugin::ThemeMode::Light);
    });

    // 缩略图大小:滑块 + 数值标签,变化即发信号。
    m_thumbSize = new QSlider(Qt::Horizontal, page);
    m_thumbSize->setObjectName(QStringLiteral("thumbSize"));
    m_thumbSize->setRange(32, 256);
    m_thumbSize->setSingleStep(16);
    m_thumbSizeLabel = new QLabel(QString::number(m_thumbSize->value()), page);
    connect(m_thumbSize, &QSlider::valueChanged, page, [this](int v) {
        m_thumbSizeLabel->setText(QString::number(v));
        emit thumbnailSizeChanged(v);
    });
    auto* sizeRow = new QHBoxLayout;
    sizeRow->addWidget(new QLabel(QStringLiteral("缩略图大小"), page));
    sizeRow->addWidget(m_thumbSize, 1);
    sizeRow->addWidget(m_thumbSizeLabel);

    // HUD 默认显示 / 缩略图条默认可见。
    m_hudDefault = new QCheckBox(QStringLiteral("HUD 默认显示"), page);
    m_hudDefault->setObjectName(QStringLiteral("hudDefault"));
    connect(m_hudDefault, &QCheckBox::toggled, page,
            [this](bool on) { emit hudDefaultChanged(on); });
    m_thumbStrip = new QCheckBox(QStringLiteral("缩略图条默认可见"), page);
    m_thumbStrip->setObjectName(QStringLiteral("thumbStripVisible"));
    connect(m_thumbStrip, &QCheckBox::toggled, page,
            [this](bool on) { emit thumbStripVisibleChanged(on); });

    auto* lay = new QVBoxLayout(page);
    lay->addWidget(new QLabel(QStringLiteral("主题"), page));
    lay->addWidget(m_themeLight);
    lay->addWidget(m_themeDark);
    lay->addSpacing(12);
    lay->addLayout(sizeRow);
    lay->addWidget(m_hudDefault);
    lay->addWidget(m_thumbStrip);
    lay->addStretch(1);
    return page;
}
QWidget* SettingsDialog::buildPerformancePage() {
    auto* page = new QWidget(this);
    page->setObjectName(QStringLiteral("perfPage"));

    auto* low  = new QRadioButton(QStringLiteral("省内存（缓存 128 MB，单图上限 16 MP）"), page);
    low->setObjectName(QStringLiteral("memLow"));
    m_memBalanced = new QRadioButton(QStringLiteral("平衡（缓存 256 MB，单图上限 32 MP）"), page);
    m_memBalanced->setObjectName(QStringLiteral("memBalanced"));
    auto* perf = new QRadioButton(QStringLiteral("流畅（缓存 512 MB，单图上限 64 MP）"), page);
    perf->setObjectName(QStringLiteral("memPerf"));
    auto* custom = new QRadioButton(QStringLiteral("自定义"), page);
    custom->setObjectName(QStringLiteral("memCustom"));

    m_memGroup = new QButtonGroup(page);
    m_memGroup->addButton(low);
    m_memGroup->addButton(m_memBalanced);
    m_memGroup->addButton(perf);
    m_memGroup->addButton(custom);

    m_memBudget = new QSpinBox(page);
    m_memBudget->setObjectName(QStringLiteral("memBudget"));
    m_memBudget->setRange(64, 4096);
    m_memBudget->setSingleStep(64);
    m_memBudget->setSuffix(QStringLiteral(" MB"));
    m_memMaxMp = new QSpinBox(page);
    m_memMaxMp->setObjectName(QStringLiteral("memMaxMp"));
    m_memMaxMp->setRange(4, 256);
    m_memMaxMp->setSuffix(QStringLiteral(" MP"));

    auto* customRow = new QHBoxLayout;
    customRow->addSpacing(20);
    customRow->addWidget(new QLabel(QStringLiteral("缓存"), page));
    customRow->addWidget(m_memBudget);
    customRow->addSpacing(12);
    customRow->addWidget(new QLabel(QStringLiteral("单图上限"), page));
    customRow->addWidget(m_memMaxMp);
    customRow->addStretch();

    auto* tip = new QLabel(
        QStringLiteral("超过“单图上限”的图不进缓存，改走异步加载（不卡，但翻页有短暂加载）。"), page);
    tip->setWordWrap(true);
    tip->setStyleSheet(QStringLiteral("color:#888;"));

    auto* lay = new QVBoxLayout(page);
    lay->addWidget(low);
    lay->addWidget(m_memBalanced);
    lay->addWidget(perf);
    lay->addWidget(custom);
    lay->addLayout(customRow);
    lay->addWidget(tip);
    lay->addStretch(1);

    // 即时落库 + 调整文档缓存预算
    auto applyMemory = [this](const QString& preset, int mb, int mp) {
        auto* cfg = m_ctx ? m_ctx->config() : nullptr;
        if (!cfg) return;
        cfg->set(QStringLiteral("memory/preset"), preset);
        cfg->set(QStringLiteral("memory/cacheBudgetMB"), mb);
        cfg->set(QStringLiteral("memory/maxFrameMP"), mp);
        if (m_ctx->document())
            m_ctx->document()->setCacheBudget(qint64(mb) * 1048576, qint64(mp) * 4000000);
    };

    auto presetOf = [low, perf, custom]() -> QString {
        if (low->isChecked())    return QStringLiteral("low");
        if (perf->isChecked())   return QStringLiteral("performance");
        if (custom->isChecked()) return QStringLiteral("custom");
        return QStringLiteral("balanced");
    };

    // 预设单选切换:非自定义时回填并禁用 spins 并 applyMemory(预设值);自定义时启用 spins。
    auto onPresetToggled = [this, applyMemory, presetOf, custom](bool on) {
        if (!on) return;
        const bool isCustom = custom->isChecked();
        m_memBudget->setEnabled(isCustom);
        m_memMaxMp->setEnabled(isCustom);
        if (isCustom) {
            applyMemory(QStringLiteral("custom"), m_memBudget->value(), m_memMaxMp->value());
        } else {
            const QString p = presetOf();
            const PresetVals v = valuesFor(p);
            { QSignalBlocker b1(m_memBudget); QSignalBlocker b2(m_memMaxMp);
              m_memBudget->setValue(v.mb); m_memMaxMp->setValue(v.mp); }
            applyMemory(p, v.mb, v.mp);
        }
    };
    for (QRadioButton* r : {low, m_memBalanced, perf, custom})
        connect(r, &QRadioButton::toggled, page, onPresetToggled);

    // 自定义模式下 spins 变化即落库(由预设回填触发的变化已被 QSignalBlocker 屏蔽)。
    auto onSpinChanged = [this, applyMemory, custom](int) {
        if (custom->isChecked())
            applyMemory(QStringLiteral("custom"), m_memBudget->value(), m_memMaxMp->value());
    };
    connect(m_memBudget, qOverload<int>(&QSpinBox::valueChanged), page, onSpinChanged);
    connect(m_memMaxMp,  qOverload<int>(&QSpinBox::valueChanged), page, onSpinChanged);

    // 初值:读 config(默认 balanced),全程 QSignalBlocker 防止初始化触发 apply。
    auto* cfg = m_ctx ? m_ctx->config() : nullptr;
    const QString initPreset = cfg
        ? cfg->get(QStringLiteral("memory/preset"), QStringLiteral("balanced")).toString()
        : QStringLiteral("balanced");
    {
        QSignalBlocker bl(low);
        QSignalBlocker bba(m_memBalanced);
        QSignalBlocker bp(perf);
        QSignalBlocker bc(custom);
        QSignalBlocker bb(m_memBudget);
        QSignalBlocker bm(m_memMaxMp);
        if (initPreset == QLatin1String("low"))              low->setChecked(true);
        else if (initPreset == QLatin1String("performance")) perf->setChecked(true);
        else if (initPreset == QLatin1String("custom"))      custom->setChecked(true);
        else                                                 m_memBalanced->setChecked(true);

        const bool isCustom = (initPreset == QLatin1String("custom"));
        m_memBudget->setEnabled(isCustom);
        m_memMaxMp->setEnabled(isCustom);
        if (isCustom) {
            m_memBudget->setValue(cfg ? cfg->get(QStringLiteral("memory/cacheBudgetMB"), 256).toInt() : 256);
            m_memMaxMp->setValue(cfg ? cfg->get(QStringLiteral("memory/maxFrameMP"), 32).toInt() : 32);
        } else {
            const PresetVals v = valuesFor(initPreset);
            m_memBudget->setValue(v.mb);
            m_memMaxMp->setValue(v.mp);
        }
    }
    return page;
}
QWidget* SettingsDialog::buildGeneralPage() {
    auto* page = new QWidget(this);
    page->setObjectName(QStringLiteral("generalPage"));
    auto* cfg = m_ctx ? m_ctx->config() : nullptr;

    // 安全另存策略:擦除全部 / 保留拍摄参数(仅 JPG)。即时落库 ui/safeSaveStrategy。
    m_safeAll = new QRadioButton(QStringLiteral("擦除全部元数据"), page);
    m_safeAll->setObjectName(QStringLiteral("safeAll"));
    m_safeKeep = new QRadioButton(QStringLiteral("保留拍摄参数（仅 JPG）"), page);
    m_safeKeep->setObjectName(QStringLiteral("safeKeep"));
    auto* safeGroup = new QButtonGroup(page);
    safeGroup->addButton(m_safeAll);
    safeGroup->addButton(m_safeKeep);
    connect(m_safeAll, &QRadioButton::toggled, page, [this](bool on) {
        if (!on) return;
        if (auto* c = m_ctx ? m_ctx->config() : nullptr)
            c->set(QStringLiteral("ui/safeSaveStrategy"), QStringLiteral("all"));
    });
    connect(m_safeKeep, &QRadioButton::toggled, page, [this](bool on) {
        if (!on) return;
        if (auto* c = m_ctx ? m_ctx->config() : nullptr)
            c->set(QStringLiteral("ui/safeSaveStrategy"), QStringLiteral("keepShooting"));
    });
    {   // 初值:屏蔽信号,避免打开对话框就回写 config。
        QSignalBlocker ba(m_safeAll);
        QSignalBlocker bk(m_safeKeep);
        const QString s = cfg
            ? cfg->get(QStringLiteral("ui/safeSaveStrategy"), QStringLiteral("all")).toString()
            : QStringLiteral("all");
        if (s == QLatin1String("keepShooting")) m_safeKeep->setChecked(true);
        else                                    m_safeAll->setChecked(true);
    }
    // libexif 门禁:无 libexif 构建无法回填拍摄参数,禁用并强制全擦(对齐 MainWindow)。
    if (!janus::core::SafeSaver::keepShootingSupported()) {
        m_safeKeep->setEnabled(false);
        m_safeKeep->setChecked(false);
        m_safeAll->setChecked(true);
    }

    // 快速另存目录:原目录 / 桌面 / 自定义。即时落库 ui/quickSaveDirMode + ui/quickSaveDirPath。
    m_qsSame = new QRadioButton(QStringLiteral("原目录"), page);
    m_qsSame->setObjectName(QStringLiteral("qsSame"));
    m_qsDesktop = new QRadioButton(QStringLiteral("桌面"), page);
    m_qsDesktop->setObjectName(QStringLiteral("qsDesktop"));
    m_qsCustom = new QRadioButton(QStringLiteral("自定义"), page);
    m_qsCustom->setObjectName(QStringLiteral("qsCustom"));
    auto* qsGroup = new QButtonGroup(page);
    qsGroup->addButton(m_qsSame);
    qsGroup->addButton(m_qsDesktop);
    qsGroup->addButton(m_qsCustom);

    m_qsPath = new QLineEdit(page);
    m_qsPath->setObjectName(QStringLiteral("qsPath"));
    m_qsPath->setReadOnly(true);
    auto* browse = new QPushButton(QStringLiteral("浏览…"), page);
    auto syncCustom = [this, browse](bool on) {   // 自定义时才启用/显示路径栏 + 浏览
        m_qsPath->setEnabled(on);
        m_qsPath->setVisible(on);
        browse->setEnabled(on);
        browse->setVisible(on);
    };
    connect(m_qsSame, &QRadioButton::toggled, page, [this](bool on) {
        if (!on) return;
        if (auto* c = m_ctx ? m_ctx->config() : nullptr)
            c->set(QStringLiteral("ui/quickSaveDirMode"), QStringLiteral("same"));
    });
    connect(m_qsDesktop, &QRadioButton::toggled, page, [this](bool on) {
        if (!on) return;
        if (auto* c = m_ctx ? m_ctx->config() : nullptr)
            c->set(QStringLiteral("ui/quickSaveDirMode"), QStringLiteral("desktop"));
    });
    connect(m_qsCustom, &QRadioButton::toggled, page, [this, syncCustom](bool on) {
        syncCustom(on);
        if (!on) return;
        if (auto* c = m_ctx ? m_ctx->config() : nullptr)
            c->set(QStringLiteral("ui/quickSaveDirMode"), QStringLiteral("custom"));
    });
    connect(browse, &QPushButton::clicked, page, [this] {
        const QString d = QFileDialog::getExistingDirectory(
            this, QStringLiteral("选择文件夹"), m_qsPath->text());
        if (d.isEmpty()) return;
        m_qsPath->setText(d);
        if (!m_qsCustom->isChecked()) m_qsCustom->setChecked(true);   // 触发 mode=custom
        if (auto* c = m_ctx ? m_ctx->config() : nullptr)
            c->set(QStringLiteral("ui/quickSaveDirPath"), d);
    });
    {   // 初值:屏蔽信号,避免打开对话框就回写 config。
        QSignalBlocker bs(m_qsSame);
        QSignalBlocker bd(m_qsDesktop);
        QSignalBlocker bc(m_qsCustom);
        const QString mode = cfg
            ? cfg->get(QStringLiteral("ui/quickSaveDirMode"), QStringLiteral("same")).toString()
            : QStringLiteral("same");
        m_qsPath->setText(cfg ? cfg->get(QStringLiteral("ui/quickSaveDirPath")).toString() : QString());
        if (mode == QLatin1String("desktop"))     m_qsDesktop->setChecked(true);
        else if (mode == QLatin1String("custom")) m_qsCustom->setChecked(true);
        else                                      m_qsSame->setChecked(true);
        syncCustom(m_qsCustom->isChecked());
    }

    auto* pathRow = new QHBoxLayout;
    pathRow->addSpacing(20);
    pathRow->addWidget(m_qsPath, 1);
    pathRow->addWidget(browse);

    auto* lay = new QVBoxLayout(page);
    lay->addWidget(new QLabel(QStringLiteral("安全另存策略"), page));
    lay->addWidget(m_safeAll);
    lay->addWidget(m_safeKeep);
    lay->addSpacing(12);
    lay->addWidget(new QLabel(QStringLiteral("快速另存目录"), page));
    lay->addWidget(m_qsSame);
    lay->addWidget(m_qsDesktop);
    lay->addWidget(m_qsCustom);
    lay->addLayout(pathRow);
    lay->addStretch(1);
    return page;
}

QWidget* SettingsDialog::buildKeysPage() {
    if (!m_ctx || !m_ctx->commands()) return nullptr;
    bool found = false;
    for (const auto& c : m_ctx->commands()->all())
        if (c.id == QLatin1String(kKeybindingsCommandId)) { found = true; break; }
    if (!found) return nullptr;
    auto* page = new QWidget(this);
    auto* lay = new QVBoxLayout(page);
    auto* btn = new QPushButton(QStringLiteral("打开快捷键管理器…"), page);
    connect(btn, &QPushButton::clicked, this, [this] {
        if (m_ctx && m_ctx->commands())
            m_ctx->commands()->trigger(QString::fromLatin1(kKeybindingsCommandId));
    });
    lay->addWidget(btn);
    lay->addStretch(1);
    return page;
}

void SettingsDialog::setViewerState(int size, bool hud, bool strip) {
    // 初值注入:屏蔽信号,不触发 viewer-state 发射(主题在 ctor 已从服务读取)。
    QSignalBlocker bs(m_thumbSize);
    QSignalBlocker bh(m_hudDefault);
    QSignalBlocker bt(m_thumbStrip);
    m_thumbSize->setValue(size);
    m_thumbSizeLabel->setText(QString::number(m_thumbSize->value()));
    m_hudDefault->setChecked(hud);
    m_thumbStrip->setChecked(strip);
}
void SettingsDialog::restoreDefaults() {
    auto* cfg = m_ctx ? m_ctx->config() : nullptr;

    // 主题 → Light(经服务即时生效)
    if (m_ctx && m_ctx->services()) {
        if (auto* ts = m_ctx->services()->get<janus::plugin::IThemeService>()) {
            ts->setMode(janus::plugin::ThemeMode::Light);
            if (m_themeLight) { QSignalBlocker b(m_themeLight); m_themeLight->setChecked(true); }
        }
    }

    // 内存 → balanced(256/32):显式写 config + 应用 + 同步 UI
    if (cfg) {
        cfg->set(QStringLiteral("memory/preset"), QStringLiteral("balanced"));
        cfg->set(QStringLiteral("memory/cacheBudgetMB"), 256);
        cfg->set(QStringLiteral("memory/maxFrameMP"), 32);
    }
    if (m_ctx && m_ctx->document())
        m_ctx->document()->setCacheBudget(qint64(256) * 1048576, qint64(32) * 4000000);
    if (m_memBalanced) { QSignalBlocker b(m_memBalanced); m_memBalanced->setChecked(true); }
    if (m_memBudget)  { QSignalBlocker b(m_memBudget);  m_memBudget->setValue(256); m_memBudget->setEnabled(false); }
    if (m_memMaxMp)   { QSignalBlocker b(m_memMaxMp);   m_memMaxMp->setValue(32);   m_memMaxMp->setEnabled(false); }

    // 安全另存 → all;快速另存 → same(显式写 + 同步 UI)
    if (cfg) cfg->set(QStringLiteral("ui/safeSaveStrategy"), QStringLiteral("all"));
    if (m_safeAll) { QSignalBlocker b(m_safeAll); m_safeAll->setChecked(true); }
    if (cfg) cfg->set(QStringLiteral("ui/quickSaveDirMode"), QStringLiteral("same"));
    if (m_qsSame) { QSignalBlocker b(m_qsSame); m_qsSame->setChecked(true); }

    // 视图态 → 默认:setViewerState 同步 UI(blocked,更新标签,不发信号),随后各发一次交 MainWindow 应用
    setViewerState(96, false, true);
    emit thumbnailSizeChanged(96);
    emit hudDefaultChanged(false);
    emit thumbStripVisibleChanged(true);
}

int  SettingsDialog::pageCountForTest() const { return m_stack->count(); }
bool SettingsDialog::hasKeysPageForTest() const { return m_hasKeysPage; }

}  // namespace janus::ui
