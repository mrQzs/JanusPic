#include "UrlOpenDialog.h"

#include "UrlImageFetcher.h"

#include "janus/ui/IconRepository.h"

#include <QApplication>
#include <QClipboard>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QUrl>
#include <QVBoxLayout>

namespace janus::ui {

UrlOpenDialog::UrlOpenDialog(QWidget* parent) : QDialog(parent) {
    setObjectName(QStringLiteral("urlOpenDialog"));
    setModal(true);
    setWindowTitle(QStringLiteral("打开网络图片"));

    const int fh = fontMetrics().height();
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(fh, fh, fh, fh);
    root->setSpacing(qRound(fh * 0.6));

    // ---- 头部:globe 徽 + 标题/副题(设计 3.1;系统标题栏承担关闭)----
    auto* head = new QHBoxLayout();
    head->setSpacing(qRound(fh * 0.65));
    auto* badge = new QLabel(this);
    const int tile = qRound(fh * 2.1);
    badge->setFixedSize(tile, tile);
    badge->setAlignment(Qt::AlignCenter);
    badge->setProperty("janusChip", true);   // accent-soft 底近似设计徽
    badge->setPixmap(IconRepository::pixmap(
        QStringLiteral("globe"), palette().color(QPalette::Highlight),
        qRound(fh * 1.2)));
    head->addWidget(badge);
    auto* titleCol = new QVBoxLayout();
    titleCol->setSpacing(qRound(fh * 0.12));
    auto* title = new QLabel(QStringLiteral("打开网络图片"), this);
    title->setProperty("janusRole", QStringLiteral("dialogTitle"));
    auto* sub = new QLabel(
        QStringLiteral("从 URL 下载并打开 · 支持 http / https · Ctrl+U"),
        this);
    sub->setProperty("janusRole", QStringLiteral("dialogTitleSub"));
    titleCol->addWidget(title);
    titleCol->addWidget(sub);
    head->addLayout(titleCol, 1);
    root->addLayout(head);

    // ---- 输入区(设计 §4)----
    auto* fieldLabel = new QLabel(QStringLiteral("图片网址"), this);
    fieldLabel->setProperty("janusRole", QStringLiteral("rowTitle"));
    root->addWidget(fieldLabel);

    auto* fieldRow = new QHBoxLayout();
    fieldRow->setSpacing(qRound(fh * 0.55));
    m_input = new QLineEdit(this);
    m_input->setObjectName(QStringLiteral("urlOpenInput"));
    m_input->setPlaceholderText(QStringLiteral("https://…/photo.jpg"));
    m_input->setClearButtonEnabled(true);    // 设计清空钮 → Qt 内建
    m_input->setAccessibleName(QStringLiteral("图片网址"));
    QFont mono = m_input->font();
    mono.setFamilies({QStringLiteral("JetBrains Mono"),
                      QStringLiteral("Consolas")});
    m_input->setFont(mono);
    // 前缀 link 图标(设计输入行前缀)。
    m_input->addAction(
        IconRepository::icon(QStringLiteral("link"),
                             palette().color(QPalette::PlaceholderText),
                             qRound(fh * 0.95)),
        QLineEdit::LeadingPosition);
    connect(m_input, &QLineEdit::textChanged, this,
            [this]() { revalidate(); });
    fieldRow->addWidget(m_input, 1);
    auto* paste = new QPushButton(QStringLiteral("粘贴"), this);
    paste->setObjectName(QStringLiteral("urlOpenPaste"));
    paste->setToolTip(QStringLiteral("从剪贴板粘贴"));
    connect(paste, &QPushButton::clicked, this, [this]() {
        const QString t = QApplication::clipboard()->text().trimmed();
        if (!t.isEmpty()) m_input->setText(t);   // → textChanged → 校验
        m_input->setFocus();                     // 设计:粘贴后聚焦
    });
    fieldRow->addWidget(paste);
    root->addLayout(fieldRow);

    auto* hint = new QLabel(
        QStringLiteral("以 http:// 或 https:// 开头,指向图片文件"
                       "(jpg / png / webp / gif …)。"),
        this);
    hint->setProperty("janusRole", QStringLiteral("rowDesc"));
    hint->setWordWrap(true);
    root->addWidget(hint);

    root->addStretch(1);

    // ---- 底部按钮行(设计 §10;「保留副本」片4 落位)----
    auto* foot = new QHBoxLayout();
    foot->setSpacing(qRound(fh * 0.6));
    foot->addStretch(1);
    auto* cancel = new QPushButton(QStringLiteral("取消"), this);
    cancel->setObjectName(QStringLiteral("urlOpenCancel"));
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    foot->addWidget(cancel);
    m_primary = new QPushButton(QStringLiteral("下载并打开"), this);
    m_primary->setObjectName(QStringLiteral("urlOpenPrimary"));
    m_primary->setDefault(true);             // Enter=主钮(输入框内回车)
    m_primary->setIcon(IconRepository::icon(
        QStringLiteral("download"), palette().color(QPalette::BrightText),
        qRound(fh * 0.95)));
    connect(m_primary, &QPushButton::clicked, this, &QDialog::accept);
    foot->addWidget(m_primary);
    root->addLayout(foot);

    // 初始尺寸:按字体度量派生(设计 524px @13.5px 基准 ≈ fh*32)。
    resize(qRound(fh * 32.0), sizeHint().height());
    revalidate();
    m_input->setFocus();
}

void UrlOpenDialog::setUrl(const QString& url) {
    m_input->setText(url.trimmed());
    m_input->setFocus();
    m_input->selectAll();
}

QString UrlOpenDialog::url() const { return m_input->text().trimmed(); }

void UrlOpenDialog::revalidate() {
    // 与产品准入同径:looksLikeSupportedUrl(http/https/file;StrictMode)。
    const bool ok = UrlImageFetcher::looksLikeSupportedUrl(
        QUrl(url(), QUrl::StrictMode));
    m_primary->setEnabled(ok);
}

}  // namespace janus::ui
