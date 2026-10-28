#include "DiagnosticsDialog.h"

#include "FileAssociation.h"
#include "janus/core/ThemeTokens.h"

#include <QApplication>
#include <QClipboard>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QSettings>
#include <QSysInfo>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

namespace janus::ui {

using janus::plugin::ThemeMode;
using janus::plugin::ThemeToken;

namespace {

BrandDialog::Frame frame() {
    BrandDialog::Frame f;
    f.title = qtTrId("版本与打开路径诊断");
    f.width = 900;
    f.part = QStringLiteral("diag");
    return f;
}

bool samePath(const QString& a, const QString& b) {
    const auto norm = [](const QString& p) {
        const QFileInfo info(p);
        const QString canonical = info.canonicalFilePath();
        return QDir::cleanPath(canonical.isEmpty() ? info.absoluteFilePath() : canonical);
    };
    return norm(a).compare(norm(b), Qt::CaseInsensitive) == 0;
}

QString installType() {
#ifdef Q_OS_WIN
    // 安装器(packaging/JanusPic.iss,AppId 4F6CCB90…,按用户安装)写的卸载项。
    const QSettings uninstall(QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion"
                                             "\\Uninstall\\{4F6CCB90-BCBB-482A-A2D1-6CF3B5AC56E4}_is1"),
                              QSettings::NativeFormat);
    const QString location = uninstall.value(QStringLiteral("InstallLocation")).toString();
    if (!location.isEmpty() && samePath(location, QCoreApplication::applicationDirPath()))
        return qtTrId("安装版 · 当前用户");
#endif
    return qtTrId("便携版");
}

QString compilerName() {
#if defined(_MSC_VER)
    return QStringLiteral("MSVC %1").arg(_MSC_VER);
#elif defined(__clang__)
    return QStringLiteral("Clang %1").arg(__clang_major__);
#elif defined(__GNUC__)
    return QStringLiteral("GCC %1").arg(__GNUC__);
#else
    return {};
#endif
}

QLabel* monoLabel(const QString& text, QWidget* parent) {
    auto* label = new QLabel(text, parent);
    label->setWordWrap(true);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    label->setStyleSheet(QStringLiteral("font-family:'JetBrains Mono','Cascadia Mono',Consolas;"));
    return label;
}

}  // namespace

DiagnosticsInfo collectDiagnosticsInfo(int pluginsScanned, int pluginsEnabled) {
    DiagnosticsInfo info;
    info.version = QCoreApplication::applicationVersion();
    QString arch = QSysInfo::buildCpuArchitecture();
    if (arch == QLatin1String("x86_64")) arch = QStringLiteral("x64");
    QStringList build{QStringLiteral("Qt ") + QString::fromLatin1(qVersion()), arch};
    if (const QString compiler = compilerName(); !compiler.isEmpty()) build << compiler;
    info.build = build.join(QStringLiteral(" · "));
    info.exePath = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
    info.installType = installType();
    if (pluginsScanned >= 0)
        info.plugins = qtTrId("%1 个 · %2 已启用").arg(pluginsScanned).arg(pluginsEnabled);
    return info;
}

DiagnosticsDialog::DiagnosticsDialog(const DiagnosticsInfo& info, Reregister reregister,
                                     ThemeMode mode, QWidget* parent, const QString& softwareRoot)
    : BrandDialog(frame(), mode, parent),
      m_info(info),
      m_reregister(std::move(reregister)),
      m_root(softwareRoot) {
    setObjectName(QStringLiteral("diagnosticsDialog"));
    const int fh = fontMetrics().height();

    auto* cards = new QHBoxLayout;
    cards->setSpacing(qRound(fh * 0.7));
    cards->addWidget(buildInfoCard(), 1);
    cards->addWidget(buildStaleCard(), 1);
    content()->addLayout(cards);

    auto* tableHead = new QLabel(qtTrId("各扩展名的打开路径"), this);
    tableHead->setObjectName(QStringLiteral("diagTableHead"));
    QFont hf = tableHead->font();
    hf.setWeight(QFont::DemiBold);
    tableHead->setFont(hf);
    content()->addSpacing(qRound(fh * 0.4));
    content()->addWidget(tableHead);

    m_table = new QTreeWidget(this);
    m_table->setObjectName(QStringLiteral("diagAssocTable"));
    m_table->setAccessibleName(qtTrId("各扩展名的打开路径"));
    m_table->setRootIsDecorated(false);
    m_table->setUniformRowHeights(true);
    m_table->setSelectionMode(QAbstractItemView::NoSelection);
    m_table->setFocusPolicy(Qt::NoFocus);
    m_table->setHeaderLabels({qtTrId("扩展名"), qtTrId("关联"), qtTrId("默认应用"), qtTrId("注册的程序路径")});
    m_table->headerItem()->setToolTip(1, qtTrId("「打开方式」里有 JanusPic"));
    m_table->headerItem()->setToolTip(2, qtTrId("Windows 双击时用的程序"));
    m_table->header()->setStretchLastSection(true);
    m_table->setColumnWidth(0, fh * 6);
    m_table->setColumnWidth(1, fh * 6);
    m_table->setColumnWidth(2, fh * 11);
    m_table->setMinimumHeight(fh * 16);
    content()->addWidget(m_table, 1);

    auto* openDefaults = addButton(qtTrId("打开系统默认应用"), ButtonKind::Secondary,
                                   QStringLiteral("diagOpenDefaultApps"));
    connect(openDefaults, &QPushButton::clicked, this,
            [] { QDesktopServices::openUrl(QUrl(QStringLiteral("ms-settings:defaultapps"))); });
    addButtonStretch();
    auto* close = addButton(qtTrId("关闭"), ButtonKind::Secondary, QStringLiteral("diagClose"));
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    auto* copy = addButton(qtTrId("复制诊断信息"), ButtonKind::Primary, QStringLiteral("diagCopy"));
    connect(copy, &QPushButton::clicked, this,
            [this] { QApplication::clipboard()->setText(reportText()); });
    setPreferredButton(copy);

    reload();
}

QWidget* DiagnosticsDialog::buildInfoCard() {
    auto* card = new QFrame(this);
    card->setObjectName(QStringLiteral("diagInfoCard"));
    card->setStyleSheet(QStringLiteral("QFrame#diagInfoCard{border:1px solid %1;border-radius:10px;}")
                            .arg(color(ThemeToken::Hairline).name()));
    auto* grid = new QGridLayout(card);
    const int fh = fontMetrics().height();
    grid->setContentsMargins(qRound(fh * 1.05), qRound(fh * 0.9), qRound(fh * 1.05), qRound(fh * 0.9));
    grid->setHorizontalSpacing(qRound(fh * 0.9));
    grid->setVerticalSpacing(qRound(fh * 0.45));
    const auto row = [&](const QString& key, QLabel* value, const QString& name) {
        if (value->text().isEmpty()) return;
        auto* k = new QLabel(key, card);
        k->setStyleSheet(QStringLiteral("color:%1;").arg(color(ThemeToken::TextFaint).name()));
        value->setObjectName(name);
        const int r = grid->rowCount();
        grid->addWidget(k, r, 0, Qt::AlignTop);
        grid->addWidget(value, r, 1);
    };
    auto* version = new QLabel(m_info.version, card);
    version->setTextInteractionFlags(Qt::TextSelectableByMouse);
    row(qtTrId("版本"), version, QStringLiteral("diagVersion"));
    row(qtTrId("构建"), monoLabel(m_info.build, card), QStringLiteral("diagBuild"));
    row(qtTrId("程序路径"), monoLabel(m_info.exePath, card), QStringLiteral("diagExePath"));
    row(qtTrId("安装类型"), new QLabel(m_info.installType, card), QStringLiteral("diagInstallType"));
    row(qtTrId("插件"), new QLabel(m_info.plugins, card), QStringLiteral("diagPlugins"));
    grid->setColumnStretch(1, 1);
    grid->setRowStretch(grid->rowCount(), 1);
    return card;
}

QFrame* DiagnosticsDialog::buildStaleCard() {
    m_staleCard = new QFrame(this);
    m_staleCard->setObjectName(QStringLiteral("diagStaleCard"));
    const QColor warning = color(ThemeToken::Warning);
    QColor soft = warning;
    soft.setAlpha(mode() == ThemeMode::Dark ? 46 : 30);
    m_staleCard->setStyleSheet(QStringLiteral("QFrame#diagStaleCard{background:%1;border:1px solid %2;border-radius:10px;}")
                                   .arg(soft.name(QColor::HexArgb), warning.name()));
    auto* col = new QVBoxLayout(m_staleCard);
    const int fh = fontMetrics().height();
    col->setContentsMargins(qRound(fh * 1.05), qRound(fh * 0.9), qRound(fh * 1.05), qRound(fh * 0.9));
    col->setSpacing(qRound(fh * 0.45));
    m_staleTitle = new QLabel(m_staleCard);
    m_staleTitle->setObjectName(QStringLiteral("diagStaleTitle"));
    QFont tf = m_staleTitle->font();
    tf.setWeight(QFont::DemiBold);
    m_staleTitle->setFont(tf);
    m_staleBody = new QLabel(m_staleCard);
    m_staleBody->setObjectName(QStringLiteral("diagStaleBody"));
    m_staleBody->setWordWrap(true);
    m_staleBody->setStyleSheet(QStringLiteral("color:%1;").arg(color(ThemeToken::TextMuted).name()));
    m_stalePath = monoLabel(QString(), m_staleCard);
    m_stalePath->setObjectName(QStringLiteral("diagStalePath"));
    col->addWidget(m_staleTitle);
    col->addWidget(m_staleBody);
    col->addWidget(m_stalePath);
    auto* buttons = new QHBoxLayout;
    auto* fix = new QPushButton(qtTrId("修复为当前路径"), m_staleCard);
    fix->setObjectName(QStringLiteral("diagRepair"));
    fix->setProperty("janusPrimary", true);
    fix->setAutoDefault(false);
    fix->setToolTip(qtTrId("只改当前用户（HKCU）的注册信息"));
    connect(fix, &QPushButton::clicked, this, &DiagnosticsDialog::repair);
    auto* drop = new QPushButton(qtTrId("只移除残留"), m_staleCard);
    drop->setObjectName(QStringLiteral("diagRemoveStale"));
    drop->setAutoDefault(false);
    drop->setToolTip(qtTrId("只改当前用户（HKCU）的注册信息"));
    connect(drop, &QPushButton::clicked, this, &DiagnosticsDialog::removeStale);
    buttons->addWidget(fix);
    buttons->addWidget(drop);
    buttons->addStretch(1);
    col->addStretch(1);
    col->addLayout(buttons);
    return m_staleCard;
}

bool DiagnosticsDialog::registeredPathIsStale() const {
    return !m_registered.isEmpty() && !m_registeredExe.isEmpty()
        && !samePath(m_registeredExe, m_info.exePath);
}

void DiagnosticsDialog::reload() {
    m_registeredExe = fileassoc::registeredExePath(m_root);
    m_registered = fileassoc::registeredExtensions(m_root);
    const bool stale = registeredPathIsStale();
    const bool missing = stale && !QFileInfo::exists(m_registeredExe);

    m_staleCard->setVisible(stale);
    if (stale) {
        QStringList shown = m_registered.mid(0, 4);
        for (QString& ext : shown) ext.prepend(QLatin1Char('.'));
        QString exts = shown.join(QStringLiteral("、"));
        if (m_registered.size() > shown.size())
            exts = qtTrId("%1 等 %2 种").arg(exts).arg(m_registered.size());
        m_staleTitle->setText(qtTrId("发现 %1 处旧路径残留").arg(m_registered.size()));
        m_staleBody->setText(missing
            ? qtTrId("%1 的「打开方式」仍指向已经不存在的旧安装位置，双击会报错。").arg(exts)
            : qtTrId("%1 的「打开方式」指向另一份 JanusPic，双击会打开那一份。").arg(exts));
        m_stalePath->setText(QDir::toNativeSeparators(m_registeredExe));
    }

    const fileassoc::DefaultAppProbe probe;
    const QColor ok = color(ThemeToken::Success);
    const QColor faint = color(ThemeToken::TextFaint);
    const QColor warning = color(ThemeToken::Warning);
    QColor warningSoft = warning;
    warningSoft.setAlpha(mode() == ThemeMode::Dark ? 46 : 30);
    QFont mono = font();
    mono.setFamilies({QStringLiteral("JetBrains Mono"), QStringLiteral("Cascadia Mono"), QStringLiteral("Consolas")});
    m_table->clear();
    for (const QString& ext : fileassoc::allFormats()) {
        const bool associated = m_registered.contains(ext);
        const QString app = fileassoc::defaultAppName(ext);
        auto* item = new QTreeWidgetItem(m_table);
        item->setText(0, QLatin1Char('.') + ext);
        item->setFont(0, mono);
        item->setText(1, associated ? qtTrId("已关联") : qtTrId("未关联"));
        item->setForeground(1, associated ? ok : faint);
        item->setText(2, app.isEmpty() ? QStringLiteral("—") : app);
        if (probe.isDefaultFor(ext)) item->setForeground(2, ok);
        item->setText(3, associated ? QDir::toNativeSeparators(m_registeredExe) : QStringLiteral("—"));
        item->setFont(3, mono);
        item->setForeground(3, associated && stale ? warning : faint);
        if (associated && stale)
            for (int c = 0; c < 4; ++c) item->setBackground(c, warningSoft);
    }
}

void DiagnosticsDialog::repair() {
    if (!m_reregister || !m_reregister(m_registered, m_info.exePath))
        m_staleBody->setText(qtTrId("没能写入注册表（HKCU），请检查系统策略后重试。"));
    else
        reload();
}

void DiagnosticsDialog::removeStale() {
    if (!fileassoc::unregisterAllAssociations(m_root))
        m_staleBody->setText(qtTrId("没能写入注册表（HKCU），请检查系统策略后重试。"));
    else
        reload();
}

QString DiagnosticsDialog::reportText() const {
    QStringList lines{QStringLiteral("JanusPic ") + qtTrId("版本与打开路径诊断"),
                      qtTrId("版本") + QStringLiteral(": ") + m_info.version,
                      qtTrId("构建") + QStringLiteral(": ") + m_info.build,
                      qtTrId("程序路径") + QStringLiteral(": ") + m_info.exePath,
                      qtTrId("安装类型") + QStringLiteral(": ") + m_info.installType};
    if (!m_info.plugins.isEmpty()) lines << qtTrId("插件") + QStringLiteral(": ") + m_info.plugins;
    lines << QString();
    for (int i = 0; i < m_table->topLevelItemCount(); ++i) {
        const QTreeWidgetItem* item = m_table->topLevelItem(i);
        lines << QStringList{item->text(0), item->text(1), item->text(2), item->text(3)}.join(QLatin1Char('\t'));
    }
    return lines.join(QLatin1Char('\n'));
}

}  // namespace janus::ui
