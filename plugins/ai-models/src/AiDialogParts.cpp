#include <QCoreApplication>
#include "AiDialogParts.h"

#include "janus/ai/ModelStore.h"
#include "janus/plugin/IThemeService.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QLabel>
#include <QPushButton>
#include <QRegularExpression>
#include <QTextBrowser>
#include <QVBoxLayout>

namespace ai_models {

using janus::plugin::ThemeToken;

QColor tokenColor(const ThemeColor& theme, const QWidget* host, ThemeToken token) {
    if (theme) return theme(token);
    const QPalette pal = host->palette();
    switch (token) {
    case ThemeToken::Hairline:      return pal.color(QPalette::Mid);
    case ThemeToken::SurfaceSunken: return pal.color(QPalette::AlternateBase);
    case ThemeToken::TextMuted:
    case ThemeToken::TextFaint:     return pal.color(QPalette::PlaceholderText);
    case ThemeToken::AccentCyan:    return pal.color(QPalette::Highlight);
    case ThemeToken::Success:       return QColor(0x2E, 0x9E, 0x6B);
    case ThemeToken::Warning:       return QColor(0xC7, 0x8A, 0x12);
    case ThemeToken::Danger:        return QColor(0xD1, 0x43, 0x43);
    default:                        return pal.color(QPalette::WindowText);
    }
}

int designPx(const QWidget* host, qreal design) {
    return qMax(1, qRound(design * QFontInfo(host->font()).pixelSize() / 13.0));
}

void styleChip(QLabel* chip, const QString& text, ThemeToken tone, const ThemeColor& theme, const QWidget* host) {
    const QColor fg = tokenColor(theme, host, tone);
    QColor bg = fg;
    bg.setAlpha(janus::plugin::themeMode() == janus::plugin::ThemeMode::Dark ? 46 : 30);
    if (tone == ThemeToken::TextMuted) bg = tokenColor(theme, host, ThemeToken::SurfaceSunken);
    chip->setText(text);
    chip->setStyleSheet(QStringLiteral("QLabel{background:%1;color:%2;border-radius:%3px;padding:1px %4px;font-size:%5px;font-weight:600;}")
                            .arg(bg.name(QColor::HexArgb), fg.name())
                            .arg(designPx(host, 10)).arg(designPx(host, 8)).arg(designPx(host, 11)));
}

bool acceptGpuRuntimeLicense(QWidget* parent) {
    QDialog dlg(parent);
    dlg.setObjectName(QStringLiteral("gpuRuntimeLicenseDialog"));
    dlg.setWindowTitle(qtTrId("Windows ML 运行库许可条款"));
    const int fh = dlg.fontMetrics().height();
    dlg.resize(fh * 44, fh * 34);
    auto* lay = new QVBoxLayout(&dlg);
    auto* lead = new QLabel(qtTrId("显卡加速用微软的 Windows ML 运行库（含 DirectML），下载前需要同意它的许可条款。"), &dlg);
    lead->setWordWrap(true);
    lay->addWidget(lead);
    auto* text = new QTextBrowser(&dlg);
    text->setObjectName(QStringLiteral("gpuRuntimeLicenseText"));
    text->setPlainText(janus::ai::gpuRuntimeLicenseText());
    lay->addWidget(text, 1);
    auto* buttons = new QDialogButtonBox(&dlg);
    auto* accept = buttons->addButton(qtTrId("同意并下载"), QDialogButtonBox::AcceptRole);
    accept->setObjectName(QStringLiteral("gpuRuntimeLicenseAccept"));
    accept->setProperty("janusPrimary", true);
    buttons->addButton(QDialogButtonBox::Cancel);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    lay->addWidget(buttons);
    return dlg.exec() == QDialog::Accepted;
}

QString gpuErrorSummary(const QString& detail) {
    static const QRegularExpression hresult(QStringLiteral("\\b(8[0-9A-Fa-f]{7})\\b"));
    const auto m = hresult.match(detail);
    if (!m.hasMatch()) return detail.left(80);
    const QString code = m.captured(1).toUpper();
    QString name;
    if (code == QLatin1String("887A0005")) name = qtTrId("设备已移除");
    else if (code == QLatin1String("887A0006")) name = qtTrId("设备无响应");
    else if (code == QLatin1String("887A0007")) name = qtTrId("设备被重置");
    else if (code == QLatin1String("887A0002")) name = qtTrId("找不到设备");
    else if (code == QLatin1String("8007000E")) name = qtTrId("显存不足");
    return name.isEmpty() ? code : name + QStringLiteral(" · ") + code;
}

}  // namespace ai_models
