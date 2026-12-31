#include "UpdateDialog.h"

#include "BrandBadge.h"
#include "UpdateChecker.h"
#include "janus/base/ByteSizeFormat.h"
#include "janus/uikit/ThemeTokens.h"

#include <QClipboard>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>

namespace janus::ui {

using janus::plugin::ThemeMode;
using janus::plugin::ThemeToken;

// 检查 / 下载 / 校验签名 / 安装 四段条:已完成 = 成功色、当前 = 强调色、失败 = 危险色,
// 其余 hairline;当前与失败那一段的字加粗。读屏念「第 N 步:名称」。
class UpdateStepsBar final : public QWidget {
public:
    UpdateStepsBar(ThemeMode mode, QWidget* parent) : QWidget(parent), m_mode(mode) {
        setMinimumHeight(fontMetrics().height() + 12);
    }
    void setState(int done, int current, int failed) {
        m_done = done;
        m_current = current;
        m_failed = failed;
        const QStringList names = labels();
        const int at = failed >= 0 ? failed : current >= 0 ? current : done - 1;
        setAccessibleName(at >= 0 && at < names.size()
            ? qtTrId("第 %1 步：%2").arg(at + 1).arg(names.at(at)) : QString());
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QStringList names = labels();
        const int gap = 6;
        const qreal w = (width() - gap * (names.size() - 1)) / qreal(names.size());
        for (int i = 0; i < names.size(); ++i) {
            const qreal x = i * (w + gap);
            const bool fail = i == m_failed, cur = i == m_current, done = i < m_done;
            const QColor c = fail ? janus::uikit::tokenColor(ThemeToken::Danger, m_mode)
                : done ? janus::uikit::tokenColor(ThemeToken::Success, m_mode)
                : cur ? janus::uikit::chromeColor(janus::uikit::ChromeToken::AccentRing, m_mode)
                : janus::uikit::tokenColor(ThemeToken::Hairline, m_mode);
            p.setPen(Qt::NoPen);
            p.setBrush(c);
            p.drawRoundedRect(QRectF(x, 0, w, 4), 2, 2);
            QFont f = font();
            f.setPixelSize(qMax(10, qRound(fontMetrics().height() * 0.62)));
            f.setBold(cur || fail);
            p.setFont(f);
            p.setPen(fail ? c : (done || cur) ? janus::uikit::tokenColor(ThemeToken::Text, m_mode)
                                              : janus::uikit::tokenColor(ThemeToken::TextFaint, m_mode));
            p.drawText(QRectF(x, 8, w, height() - 8), Qt::AlignLeft | Qt::AlignTop, names.at(i));
        }
    }

private:
    static QStringList labels() {
        return {qtTrId("检查"), qtTrId("下载"), qtTrId("校验签名"), qtTrId("安装")};
    }
    ThemeMode m_mode;
    int m_done = 0, m_current = 0, m_failed = -1;
};

namespace {
BrandDialog::Frame frame() {
    BrandDialog::Frame f;
    f.title = qtTrId("在线更新");
    f.width = 580;
    f.part = QStringLiteral("update");
    return f;
}
QString mb(qint64 bytes) {
    return janus::base::formatMegabytes(bytes, 1, true);
}
}  // namespace

UpdateDialog::UpdateDialog(ThemeMode mode, QWidget* parent) : BrandDialog(frame(), mode, parent) {
    setObjectName(QStringLiteral("updateDialog"));
    setModal(false);
    const int fh = fontMetrics().height();
    auto* row = new QHBoxLayout;
    row->setSpacing(qRound(fh * 0.9));
    auto* badge = new QLabel(this);
    const bool dark = mode == ThemeMode::Dark;
    const auto bar = janus::uikit::metalBarPalette(janus::uikit::MetalBar::Title, mode);
    badge->setPixmap(BrandBadge::composeBadge(qRound(fh * 3.1), devicePixelRatioF(),
                                              bar.badge, bar.badgeRing));
    row->addWidget(badge, 0, Qt::AlignTop);
    auto* col = new QVBoxLayout;
    col->setSpacing(qRound(fh * 0.35));
    m_head = new QLabel(this);
    m_head->setObjectName(QStringLiteral("updateDialogHead"));
    QFont hf = m_head->font();
    hf.setPixelSize(px(16));
    hf.setBold(true);
    m_head->setFont(hf);
    m_body = new QLabel(this);
    m_body->setObjectName(QStringLiteral("updateDialogBody"));
    m_body->setWordWrap(true);
    m_body->setStyleSheet(QStringLiteral("color: %1;").arg(color(ThemeToken::TextMuted).name()));
    m_steps = new UpdateStepsBar(mode, this);
    m_steps->setObjectName(QStringLiteral("updateDialogSteps"));
    col->addWidget(m_head);
    col->addWidget(m_body);
    col->addSpacing(qRound(fh * 0.2));
    col->addWidget(m_steps);

    m_progressRow = new QWidget(this);
    {
        auto* pl = new QVBoxLayout(m_progressRow);
        pl->setContentsMargins(0, 0, 0, 0);
        pl->setSpacing(qRound(fh * 0.3));
        m_progress = new QProgressBar(m_progressRow);
        m_progress->setObjectName(QStringLiteral("updateDialogProgress"));
        m_progress->setRange(0, 100);
        m_progress->setTextVisible(false);
        m_progress->setFixedHeight(qMax(6, qRound(fh * 0.45)));
        m_progress->setAccessibleName(qtTrId("下载进度"));
        auto* texts = new QHBoxLayout;
        m_progressText = new QLabel(m_progressRow);
        m_progressBytes = new QLabel(m_progressRow);
        const QString mono = QStringLiteral("color: %1; font-family: 'JetBrains Mono','SF Mono','Menlo','Cascadia Mono','Consolas';")
                                 .arg(color(ThemeToken::TextMuted).name());
        m_progressText->setStyleSheet(mono);
        m_progressBytes->setStyleSheet(mono);
        texts->addWidget(m_progressText, 1);
        texts->addWidget(m_progressBytes);
        pl->addWidget(m_progress);
        pl->addLayout(texts);
    }
    col->addWidget(m_progressRow);

    m_notesBox = new QLabel(this);
    m_notesBox->setObjectName(QStringLiteral("updateDialogNotesBox"));
    m_notesBox->setWordWrap(true);
    m_notesBox->setTextFormat(Qt::RichText);   // 只有标题加粗;要点逐条 toHtmlEscaped
    m_notesBox->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_notesBox->setContentsMargins(12, 10, 12, 10);
    m_notesBox->setStyleSheet(QStringLiteral("QLabel#updateDialogNotesBox { background: %1;"
                                             " border-radius: 8px; color: %2; }")
                                  .arg(color(ThemeToken::SurfaceSunken).name(), color(ThemeToken::TextMuted).name()));
    m_notesBox->hide();
    col->addWidget(m_notesBox);

    m_notes = new QPushButton(qtTrId("查看更新说明"), this);
    m_notes->setObjectName(QStringLiteral("updateDialogNotes"));
    m_notes->setProperty("janusToolFlat", QStringLiteral("accent"));
    m_notes->setAutoDefault(false);
    connect(m_notes, &QPushButton::clicked, this, [this] {
        if (!m_notesUrl.isEmpty()) QDesktopServices::openUrl(QUrl(m_notesUrl));
    });
    col->addWidget(m_notes, 0, Qt::AlignLeft);

    m_error = new QLabel(this);
    m_error->setObjectName(QStringLiteral("updateDialogError"));
    m_error->setWordWrap(true);
    m_error->setContentsMargins(12, 9, 12, 9);
    m_error->setStyleSheet(QStringLiteral("QLabel#updateDialogError { background: %1; border: 1px solid %2;"
                                          " border-radius: 8px; color: %3; }")
                               .arg(QColor(color(ThemeToken::Danger).red(), color(ThemeToken::Danger).green(),
                                           color(ThemeToken::Danger).blue(), dark ? 46 : 30).name(QColor::HexArgb),
                                    color(ThemeToken::Danger).name(), color(ThemeToken::Text).name()));
    col->addWidget(m_error);
    m_foot = new QLabel(this);
    m_foot->setObjectName(QStringLiteral("updateDialogFoot"));
    m_foot->setWordWrap(true);
    m_foot->setStyleSheet(QStringLiteral("color: %1;").arg(color(ThemeToken::TextFaint).name()));
    col->addWidget(m_foot);
    row->addLayout(col, 1);
    content()->addLayout(row);

    m_skip = addButton(qtTrId("跳过此版本"), ButtonKind::Secondary, QStringLiteral("updateDialogSkip"));
    addButtonStretch();
    m_later = addButton(qtTrId("稍后"), ButtonKind::Secondary, QStringLiteral("updateDialogLater"));
    m_cancel = addButton(qtTrId("取消"), ButtonKind::Secondary, QStringLiteral("updateDialogCancel"));
    m_background = addButton(qtTrId("后台继续"), ButtonKind::Secondary, QStringLiteral("updateDialogBackground"));
    m_copy = addButton(qtTrId("复制详情"), ButtonKind::Secondary, QStringLiteral("updateDialogCopy"));
    m_retry = addButton(qtTrId("重试"), ButtonKind::Primary, QStringLiteral("updateDialogRetry"));
    m_close = addButton(qtTrId("关闭"), ButtonKind::Primary, QStringLiteral("updateDialogClose"));
    m_install = addButton(qtTrId("下载并安装"), ButtonKind::Primary, QStringLiteral("updateDialogInstall"));
    connect(m_skip, &QPushButton::clicked, this, [this] {
        emit skipRequested(m_version);
        close();
    });
    connect(m_later, &QPushButton::clicked, this, &QWidget::close);
    connect(m_close, &QPushButton::clicked, this, &QWidget::close);
    connect(m_background, &QPushButton::clicked, this, &QWidget::hide);   // 下载照常,状态栏报进度
    connect(m_cancel, &QPushButton::clicked, this, [this] {
        if (m_progressRow->isVisible()) emit cancelDownloadRequested();
        else close();
    });
    connect(m_copy, &QPushButton::clicked, this, [this] {
        QGuiApplication::clipboard()->setText(m_errorText);
    });
    connect(m_retry, &QPushButton::clicked, this, [this] { emit retryRequested(m_retryDownload); });
    connect(m_install, &QPushButton::clicked, this, [this] {
        if (m_usable) emit installRequested();
        else {
            emit downloadPageRequested();
            close();
        }
    });
    showChecking();
}

UpdateDialog::~UpdateDialog() = default;

void UpdateDialog::setButtons(std::initializer_list<QPushButton*> visible, QPushButton* preferred) {
    for (QPushButton* b : {m_skip, m_later, m_cancel, m_background, m_copy, m_retry, m_close, m_install})
        b->setVisible(std::find(visible.begin(), visible.end(), b) != visible.end());
    if (preferred) setPreferredButton(preferred);
}

void UpdateDialog::showChecking() {
    m_body->show();
    m_foot->show();
    m_head->setText(qtTrId("正在检查…"));
    m_body->setText(qtTrId("读取官方更新源的版本号。不会下载任何文件。"));
    m_steps->setState(0, 0, -1);
    m_progressRow->hide();
    m_notes->hide();
    m_notesBox->hide();
    m_error->hide();
    m_foot->setText(qtTrId("当前版本 %1").arg(QCoreApplication::applicationVersion()));
    setButtons({m_cancel}, nullptr);
}

void UpdateDialog::showLatest(bool checkOnLaunch) {
    m_body->show();
    m_foot->show();
    m_head->setText(qtTrId("已是最新版本"));
    m_body->setText(qtTrId("JanusPic %1 · 刚刚检查").arg(QCoreApplication::applicationVersion()));
    m_steps->setState(1, -1, -1);
    m_progressRow->hide();
    m_notes->hide();
    m_notesBox->hide();
    m_error->hide();
    m_foot->setText(checkOnLaunch ? qtTrId("启动时检查更新：开（可在 设置 ▸ 常规 修改）")
                                  : qtTrId("启动时检查更新：关（可在 设置 ▸ 常规 打开）"));
    setButtons({m_close}, m_close);
}

void UpdateDialog::showFound(const UpdateRelease& release) {
    m_version = release.version;
    m_notesUrl = release.releaseNotesUrl.toString();
    m_usable = release.installer.isUsable() || release.portable.isPortableUsable();
    const qint64 pkgSize = release.installer.isUsable()
        ? release.installer.size
        : release.portable.size;
    m_body->show();
    m_head->setText(qtTrId("发现新版本 %1").arg(release.version));
    m_body->setText(m_usable
        ? qtTrId("检测到 JanusPic %1（当前 %2）。下载官方更新包并校验通过后将自动静默完成升级。")
              .arg(release.version, QCoreApplication::applicationVersion())
        : qtTrId("检测到 JanusPic %1（当前 %2）。这个版本请从下载页获取。")
              .arg(release.version, QCoreApplication::applicationVersion()));
    m_steps->setState(1, 1, -1);
    m_progressRow->hide();
    showNotes(release);
    m_notes->setVisible(m_usable && !m_notesUrl.isEmpty());
    m_error->hide();
    m_foot->setText(m_usable
        ? qtTrId("更新包 %1 · SHA-256 与官方签名校验 · 全程无安装向导，升级前先检查未保存编辑。").arg(mb(pkgSize))
        : QString());
    m_foot->setVisible(!m_foot->text().isEmpty());
    m_install->setText(m_usable ? qtTrId("下载并安装") : qtTrId("前往下载页"));
    setButtons({m_skip, m_later, m_install}, m_install);
}

void UpdateDialog::showNotes(const UpdateRelease& release) {
    QString html = QStringLiteral("<b style=\"color:%1\">%2</b>")
                       .arg(color(ThemeToken::Text).name(),
                            qtTrId("%1 更新说明").arg(release.version).toHtmlEscaped());
    for (const QString& note : release.notes)
        html += QStringLiteral("<br>· ") + note.toHtmlEscaped();
    m_notesBox->setText(html);
    m_notesBox->setVisible(!release.notes.isEmpty());
}

void UpdateDialog::showDownloading(qint64 received, qint64 total) {
    const int percent = total > 0 ? int((received * 100) / total) : 0;
    if (!m_progressRow->isVisible()) {
        m_body->show();
        m_head->setText(qtTrId("正在下载 %1").arg(m_version));
        m_body->setText(qtTrId("可以继续看图；下载完成并校验通过后才会询问是否安装。"));
        m_steps->setState(1, 1, -1);
        m_notes->hide();
        m_notesBox->hide();
        m_error->hide();
        m_foot->hide();
        m_progressRow->show();
        setButtons({m_background, m_cancel}, nullptr);
    }
    // 进度每个包都会来:只换数值与两段字。
    m_progress->setValue(percent);
    m_progressText->setText(qtTrId("正在下载并校验安装器… %1%").arg(percent));
    m_progressBytes->setText(total > 0 ? QStringLiteral("%1 / %2").arg(mb(received), mb(total)) : QString());
}

void UpdateDialog::showVerified() {
    m_body->show();
    m_head->setText(qtTrId("签名校验通过，正在启动安装器…"));
    m_body->setText(qtTrId("JanusPic 会在安装器启动后退出。"));
    m_steps->setState(3, 3, -1);
    m_progressRow->hide();
    m_notes->hide();
    m_notesBox->hide();
    m_error->hide();
    m_foot->hide();
    setButtons({}, nullptr);
}

void UpdateDialog::showFailed(const QString& error, bool duringDownload) {
    m_errorText = error;
    m_retryDownload = duringDownload;
    m_head->setText(qtTrId("更新失败"));
    m_body->clear();
    m_body->hide();
    m_steps->setState(duringDownload ? 1 : 0, -1, duringDownload ? 2 : 0);
    m_progressRow->hide();
    m_notes->hide();
    m_notesBox->hide();
    m_error->setText(qtTrId("更新失败：%1。当前版本 %2 不受影响。")
                         .arg(error, QCoreApplication::applicationVersion()));
    m_error->show();
    m_foot->setText(qtTrId("可以稍后重试，或到官网手动下载。"));
    m_foot->show();
    setButtons({m_copy, m_retry}, m_retry);
}

void UpdateDialog::showInstallCancelled() {
    m_body->show();
    m_head->setText(qtTrId("发现新版本 %1").arg(m_version));
    m_body->setText(qtTrId("已取消安装，图片和编辑都没有改动。"));
    m_steps->setState(2, 3, -1);
    m_progressRow->hide();
    m_error->hide();
    m_foot->hide();
    m_install->setText(qtTrId("下载并安装"));
    setButtons({m_later, m_install}, m_install);
}

}  // namespace janus::ui
