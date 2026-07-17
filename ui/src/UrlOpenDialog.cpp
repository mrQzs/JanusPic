#include "UrlOpenDialog.h"

#include "UrlImageFetcher.h"

#include "janus/ui/IconRepository.h"

#include <QApplication>
#include <QClipboard>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>

namespace janus::ui {

namespace {

// 字节读数:MB 一位小数,<1MB 退 KB(设计 §5「0.0 / 2.4 MB」口径)。
QString fmtBytes(qint64 bytes) {
    if (bytes < 0) return QStringLiteral("—");
    if (bytes >= 1024 * 1024)
        return QStringLiteral("%1 MB").arg(bytes / (1024.0 * 1024.0), 0, 'f', 1);
    return QStringLiteral("%1 KB").arg(bytes / 1024.0, 0, 'f', 0);
}

}  // namespace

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

    // ---- 加载态卡(设计 §5:进度条+百分比/字节/速度读数+取消)----
    m_loadingBox = new QWidget(this);
    m_loadingBox->setObjectName(QStringLiteral("urlOpenLoading"));
    auto* lv = new QVBoxLayout(m_loadingBox);
    lv->setContentsMargins(qRound(fh * 0.8), qRound(fh * 0.7),
                           qRound(fh * 0.8), qRound(fh * 0.7));
    lv->setSpacing(qRound(fh * 0.5));
    auto* lrow = new QHBoxLayout();
    lrow->setSpacing(qRound(fh * 0.55));
    m_loadText = new QLabel(QStringLiteral("正在下载… 0%"), m_loadingBox);
    m_loadText->setObjectName(QStringLiteral("urlOpenLoadText"));
    m_loadText->setProperty("janusRole", QStringLiteral("rowTitle"));
    lrow->addWidget(m_loadText, 1);
    auto* cancelLoad = new QPushButton(QStringLiteral("取消"), m_loadingBox);
    cancelLoad->setObjectName(QStringLiteral("urlOpenCancelLoad"));
    cancelLoad->setFlat(true);
    connect(cancelLoad, &QPushButton::clicked, this, [this]() {
        emit cancelRequested();   // 宿主 abort 在飞下载
        returnToInput();
    });
    lrow->addWidget(cancelLoad);
    lv->addLayout(lrow);
    m_bar = new QProgressBar(m_loadingBox);
    m_bar->setObjectName(QStringLiteral("urlOpenProgress"));
    m_bar->setTextVisible(false);
    m_bar->setFixedHeight(std::max(5, qRound(fh * 0.4)));   // 设计 6px 档
    lv->addWidget(m_bar);
    auto* brow = new QHBoxLayout();
    m_bytes = new QLabel(m_loadingBox);
    m_bytes->setObjectName(QStringLiteral("urlOpenBytes"));
    m_bytes->setProperty("janusRole", QStringLiteral("rowDesc"));
    m_speed = new QLabel(m_loadingBox);
    m_speed->setObjectName(QStringLiteral("urlOpenSpeed"));
    m_speed->setProperty("janusRole", QStringLiteral("rowDesc"));
    QFont bmono = m_bytes->font();
    bmono.setFamilies({QStringLiteral("JetBrains Mono"),
                       QStringLiteral("Consolas")});
    m_bytes->setFont(bmono);
    m_speed->setFont(bmono);
    brow->addWidget(m_bytes);
    brow->addStretch(1);
    brow->addWidget(m_speed);
    lv->addLayout(brow);
    m_loadingBox->hide();
    root->addWidget(m_loadingBox);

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
    // 片2:主钮改发 downloadRequested(对话框留在原地进加载态,由宿主
    // 受理后调 enterLoading;下载完成 finishSuccess 才关框)。
    connect(m_primary, &QPushButton::clicked, this, [this]() {
        if (m_loading) return;
        emit downloadRequested(url());
    });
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

void UrlOpenDialog::enterLoading() {
    m_loading = true;
    m_startedAt.start();
    m_bar->setRange(0, 100);
    m_bar->setValue(0);
    m_loadText->setText(QStringLiteral("正在下载… 0%"));
    m_bytes->setText(QStringLiteral("0 KB / —"));
    m_speed->setText(QStringLiteral("—"));
    m_loadingBox->show();
    revalidate();   // 主钮压暗禁用
}

void UrlOpenDialog::setProgress(qint64 receivedBytes, qint64 totalBytes) {
    if (!m_loading) return;
    if (totalBytes > 0) {
        if (m_bar->maximum() == 0) m_bar->setRange(0, 100);
        const int pct = int(std::clamp<qint64>(
            receivedBytes * 100 / totalBytes, 0, 100));
        m_bar->setValue(pct);
        m_loadText->setText(QStringLiteral("正在下载… %1%").arg(pct));
        m_bytes->setText(QStringLiteral("%1 / %2")
                             .arg(fmtBytes(receivedBytes),
                                  fmtBytes(totalBytes)));
    } else {
        m_bar->setRange(0, 0);   // 长度未知:不确定型(设计 §13 退化口径)
        m_loadText->setText(QStringLiteral("正在下载…"));
        m_bytes->setText(QStringLiteral("%1 / —").arg(fmtBytes(receivedBytes)));
    }
    const qint64 ms = m_startedAt.isValid() ? m_startedAt.elapsed() : 0;
    m_speed->setText(ms >= 200
        ? QStringLiteral("%1/s").arg(fmtBytes(receivedBytes * 1000 / ms))
        : QStringLiteral("—"));
}

void UrlOpenDialog::finishSuccess() {
    if (!m_loading && !isVisible()) return;   // 非本框发起的下载不惊动
    m_loading = false;
    m_loadingBox->hide();
    accept();
}

void UrlOpenDialog::returnToInput() {
    if (!m_loading) return;
    m_loading = false;
    m_loadingBox->hide();
    revalidate();
    m_input->setFocus();
}

void UrlOpenDialog::reject() {
    // 设计 §12:关框(Esc/底部取消)同时取消进行中的下载。
    if (m_loading) {
        emit cancelRequested();
        m_loading = false;
        m_loadingBox->hide();
    }
    QDialog::reject();
}

void UrlOpenDialog::revalidate() {
    // 产品准入 looksLikeSupportedUrl 之上,对话框层再加严(片1复核中2):
    // QUrl 视 http:/image.png 为合法但 host 为空,直提交必然异步失败——
    // http/https 须有主机,file 须能落到本地路径。加载中主钮压暗(设计 §5)。
    const QUrl u(url(), QUrl::StrictMode);
    bool ok = UrlImageFetcher::looksLikeSupportedUrl(u);
    if (ok) {
        const QString scheme = u.scheme().toLower();
        if (scheme == QLatin1String("http") || scheme == QLatin1String("https"))
            ok = !u.host().isEmpty();
        else if (scheme == QLatin1String("file"))
            ok = !u.toLocalFile().isEmpty();
    }
    m_primary->setEnabled(ok && !m_loading);
}

}  // namespace janus::ui
