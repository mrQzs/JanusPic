#include "SettingsDialog.h"

#include "janus/core/ICoreContext.h"
#include "janus/plugin/CommandRegistry.h"

#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QListWidget>
#include <QPushButton>
#include <QStackedWidget>
#include <QVBoxLayout>
#include <QWidget>

namespace janus::ui {

namespace {
constexpr auto kKeybindingsCommandId = "com.janus.keybindings.manager";
}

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

QWidget* SettingsDialog::buildAppearancePage() { return new QWidget(this); }   // Task 3 填充
QWidget* SettingsDialog::buildPerformancePage() { return new QWidget(this); }  // Task 2 填充
QWidget* SettingsDialog::buildGeneralPage() { return new QWidget(this); }      // Task 4 填充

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

void SettingsDialog::setViewerState(int, bool, bool) {}   // Task 3 填充
void SettingsDialog::restoreDefaults() {}                 // Task 5 填充

int  SettingsDialog::pageCountForTest() const { return m_stack->count(); }
bool SettingsDialog::hasKeysPageForTest() const { return m_hasKeysPage; }

}  // namespace janus::ui
