#include "QrCodeDialog.h"

#include "janus/base/ThreadPoolTuning.h"
#include "janus/uikit/ThemeTokens.h"
#include "janus/plugin/IThemeService.h"
#include "janus/uikit/IconRepository.h"

#include <QApplication>
#include <QButtonGroup>
#include <QClipboard>
#include <QCloseEvent>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QEvent>
#include <QFileDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QScopeGuard>
#include <QScrollArea>
#include <QTimer>
#include <QPlainTextEdit>
#include <QPixmap>
#include <QPushButton>
#include <QSpinBox>
#include <QTabWidget>
#include <QUrl>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <utility>

namespace janus::qrcode {

namespace {

QUrl actionableUrl(const QString& text) {
    const QUrl url(text.trimmed(), QUrl::StrictMode);
    if (!url.isValid() || url.isRelative()) return {};
    const QString scheme = url.scheme().toLower();
    if (scheme != QStringLiteral("https") && scheme != QStringLiteral("http")
        && scheme != QStringLiteral("mailto") && scheme != QStringLiteral("tel")) {
        return {};
    }
    return url;
}

// 结果卡片右侧的类型字:网址 / 邮箱 / 电话 / 文本(非 UTF-8 = 二进制数据)。
QString codeKind(const DecodedCode& code) {
    if (!code.validUtf8) return qtTrId("二进制数据");
    const QUrl url = actionableUrl(code.text);
    if (url.isEmpty()) return qtTrId("文本");
    const QString scheme = url.scheme().toLower();
    if (scheme == QStringLiteral("mailto")) return qtTrId("邮箱");
    if (scheme == QStringLiteral("tel")) return qtTrId("电话");
    return qtTrId("网址");
}

// 字节模式下各纠错等级的最大容量(版本 40)。
int byteCapacity(ErrorCorrection level) {
    switch (level) {
        case ErrorCorrection::Low:      return 2953;
        case ErrorCorrection::Medium:   return 2331;
        case ErrorCorrection::Quartile: return 1663;
        case ErrorCorrection::High:     return 1273;
    }
    return 2331;
}

using plugin::monoFont;

QLabel* fieldLabel(const QString& text, QWidget* parent) {
    auto* label = new QLabel(text, parent);
    QFont f = label->font();
    f.setPixelSize(12);
    f.setWeight(QFont::DemiBold);
    label->setFont(f);
    return label;
}

}  // namespace

QrCodeDialog::QrCodeDialog(const QImage& source, Page page, QWidget* parent)
    : QDialog(parent), m_source(source) {
    setObjectName(QStringLiteral("qrCodeDialog"));
    setWindowTitle(qtTrId("二维码"));
    setWindowFlag(Qt::WindowMaximizeButtonHint, true);
    setSizeGripEnabled(true);
    // B4-06:约 600 宽;关闭交给标题栏与 Esc,底部不再放「关闭」。
    resize(fontMetrics().height() * 35, fontMetrics().height() * 30);
    m_pool.setMaxThreadCount(1);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    m_tabs = new QTabWidget(this);
    m_tabs->setObjectName(QStringLiteral("qrTabs"));
    m_tabs->setDocumentMode(true);
    m_tabs->addTab(buildRecognizePage(), qtTrId("识别"));
    m_tabs->addTab(buildGeneratePage(), qtTrId("生成"));
    root->addWidget(m_tabs, 1);

    connect(&m_watcher, &QFutureWatcher<DecodeResult>::finished, this,
            [this]() {
                applyDecoded(m_watcher.result());
                if (std::exchange(m_rescanPending, false)) startRecognition();
            });
    setCurrentPage(page);
    if (page == Page::Recognize) startRecognition();
}

QrCodeDialog::~QrCodeDialog() {
    m_watcher.disconnect();
    m_watcher.cancel();
    m_pool.clear();
    m_pool.waitForDone();
}

void QrCodeDialog::setSourceImage(const QImage& source) {
    m_source = source;
    if (m_watcher.isRunning()) {
        m_rescanPending = true;
    } else {
        startRecognition();
    }
}

void QrCodeDialog::setCurrentPage(Page page) {
    m_tabs->setCurrentIndex(page == Page::Recognize ? 0 : 1);
}

void QrCodeDialog::closeEvent(QCloseEvent* event) {
    if (m_watcher.isRunning()) {
        setScanSummary(QStringLiteral("clock"), {}, qtTrId("正在识别，请稍候…"));
        event->ignore();
        return;
    }
    QDialog::closeEvent(event);
}

QWidget* QrCodeDialog::buildRecognizePage() {
    auto* page = new QWidget(this);
    auto* root = new QVBoxLayout(page);
    root->setContentsMargins(18, 14, 18, 14);
    root->setSpacing(10);
    // 摘要行:语气图标 + 粗体「在当前图片中找到 N 个二维码」。识别随打开 / 换图自动进行,
    // 不另设「重新识别」钮。
    auto* top = new QHBoxLayout;
    top->setSpacing(8);
    m_scanIcon = new QLabel(page);
    m_scanIcon->setFixedSize(16, 16);
    top->addWidget(m_scanIcon);
    m_scanStatus = new QLabel(page);
    m_scanStatus->setObjectName(QStringLiteral("qrScanStatus"));
    m_scanStatus->setWordWrap(true);
    QFont bold = m_scanStatus->font();
    bold.setWeight(QFont::DemiBold);
    m_scanStatus->setFont(bold);
    top->addWidget(m_scanStatus, 1);
    root->addLayout(top);

    auto* scroll = new QScrollArea(page);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    m_results = new QWidget(scroll);
    m_results->setObjectName(QStringLiteral("qrResults"));
    m_resultsLayout = new QVBoxLayout(m_results);
    m_resultsLayout->setContentsMargins(0, 0, 0, 0);
    m_resultsLayout->setSpacing(10);
    m_resultsLayout->addStretch(1);
    scroll->setWidget(m_results);
    root->addWidget(scroll, 1);

    if (m_source.isNull())
        setScanSummary(QStringLiteral("info"), {}, qtTrId("请先打开一张包含二维码的图片。"));
    else
        setScanSummary(QStringLiteral("info"), {}, qtTrId("等待识别。"));
    return page;
}

void QrCodeDialog::setScanSummary(const QString& iconId, const QColor& tone,
                                  const QString& text) {
    m_scanIconId = iconId;
    m_scanToneDefault = !tone.isValid();
    const QColor color = tone.isValid()
        ? tone : uikit::tokenColor(plugin::ThemeToken::TextMuted, plugin::themeMode());
    m_scanIcon->setPixmap(janus::uikit::IconRepository::pixmap(iconId, color, 16));
    m_scanStatus->setText(text);
}

// 一张结果卡:编号徽 + 「二维码 N」+ 类型,等宽内容框,复制内容 / 打开链接(仅可打开的协议)。
QWidget* QrCodeDialog::buildResultCard(const DecodedCode& code, int number) {
    const auto mode = plugin::themeMode();
    auto* card = new QFrame(m_results);
    card->setObjectName(QStringLiteral("qrCard%1").arg(number));
    card->setProperty("qrCardNumber", number);
    card->setStyleSheet(QStringLiteral("QFrame#qrCard%1{border:1px solid %2;border-radius:8px;}")
                            .arg(number)
                            .arg(uikit::tokenColor(plugin::ThemeToken::Hairline, mode).name()));
    auto* col = new QVBoxLayout(card);
    col->setContentsMargins(12, 10, 12, 10);
    col->setSpacing(8);

    auto* head = new QHBoxLayout;
    head->setSpacing(8);
    auto* badge = new QLabel(QString::number(number), card);
    badge->setObjectName(QStringLiteral("qrCardBadge%1").arg(number));
    badge->setFixedSize(22, 22);
    badge->setAlignment(Qt::AlignCenter);
    QFont badgeFont = monoFont(badge->font(), 12);
    badgeFont.setWeight(QFont::DemiBold);
    badge->setFont(badgeFont);
    badge->setStyleSheet(QStringLiteral("background:%1;color:#FFFFFF;border-radius:5px;")
        .arg(uikit::chromeColor(uikit::ChromeToken::AccentRing, mode).name()));
    head->addWidget(badge);
    auto* title = new QLabel(qtTrId("二维码 %1").arg(number), card);
    QFont bold = title->font();
    bold.setWeight(QFont::DemiBold);
    title->setFont(bold);
    head->addWidget(title);
    auto* kind = new QLabel(codeKind(code), card);
    kind->setProperty("janusRole", QStringLiteral("rowDesc"));
    head->addWidget(kind);
    head->addStretch(1);
    col->addLayout(head);

    QString shown = code.text;
    if (!code.validUtf8)
        shown = qtTrId("原始字节（十六进制）：%1%2")
                    .arg(QStringLiteral("\n"), QString::fromLatin1(code.payload.toHex(' ')));
    auto* value = new QLabel(shown, card);
    value->setObjectName(QStringLiteral("qrCardText%1").arg(number));
    value->setFont(monoFont(value->font(), 12));
    value->setWordWrap(true);
    value->setTextInteractionFlags(Qt::TextSelectableByMouse);
    value->setStyleSheet(QStringLiteral("background:%1;border-radius:6px;padding:7px 10px;")
        .arg(uikit::tokenColor(plugin::ThemeToken::SurfaceSunken, mode).name()));
    col->addWidget(value);

    auto* actions = new QHBoxLayout;
    actions->setSpacing(8);
    auto* copy = new QPushButton(qtTrId("复制内容"), card);
    copy->setObjectName(QStringLiteral("qrCopyResult%1").arg(number));
    copy->setAutoDefault(false);
    const QString text = code.text;
    connect(copy, &QPushButton::clicked, this, [text] {
        QApplication::clipboard()->setText(text);
    });
    actions->addWidget(copy);
    const QUrl url = actionableUrl(code.text);
    if (!url.isEmpty()) {
        // 只有 http / https / mailto / tel 给「打开链接」;其他内容只能复制。
        auto* open = new QPushButton(qtTrId("打开链接"), card);
        open->setObjectName(QStringLiteral("qrOpenUrl%1").arg(number));
        open->setAutoDefault(false);
        open->setLayoutDirection(Qt::RightToLeft);   // 外链图标在字后
        open->setIcon(janus::uikit::IconRepository::icon(
            QStringLiteral("share"), palette().color(QPalette::ButtonText), 12));
        connect(open, &QPushButton::clicked, this, [url] { QDesktopServices::openUrl(url); });
        actions->addWidget(open);
    }
    actions->addStretch(1);
    col->addLayout(actions);
    return card;
}

QWidget* QrCodeDialog::buildGeneratePage() {
    auto* page = new QWidget(this);
    auto* outer = new QVBoxLayout(page);
    outer->setContentsMargins(18, 14, 18, 16);
    outer->setSpacing(14);
    auto* grid = new QHBoxLayout;
    grid->setSpacing(18);
    auto* left = new QVBoxLayout;
    left->setSpacing(12);

    // 内容 + 字节计数
    auto* contentCol = new QVBoxLayout;
    contentCol->setSpacing(6);
    contentCol->addWidget(fieldLabel(qtTrId("内容"), page));
    m_input = new QPlainTextEdit(page);
    m_input->setObjectName(QStringLiteral("qrInput"));
    m_input->setPlaceholderText(qtTrId("输入文字、网址或联系方式。"));
    m_input->setAccessibleName(qtTrId("二维码内容"));
    m_input->setFont(monoFont(m_input->font(), 12));
    m_input->setFixedHeight(76);
    contentCol->addWidget(m_input);
    m_bytes = new QLabel(page);
    m_bytes->setObjectName(QStringLiteral("qrBytes"));
    m_bytes->setProperty("janusRole", QStringLiteral("rowDesc"));
    contentCol->addWidget(m_bytes);
    left->addLayout(contentCol);

    // 纠错等级:L / M / Q / H 分段(等宽字母 + 百分比)
    auto* levelCol = new QVBoxLayout;
    levelCol->setSpacing(6);
    levelCol->addWidget(fieldLabel(qtTrId("纠错等级"), page));
    auto* seg = new QHBoxLayout;
    seg->setSpacing(0);
    m_correction = new QButtonGroup(page);
    m_correction->setExclusive(true);
    const struct { const char* key; const char* pct; ErrorCorrection level; } levels[] = {
        {"L", "7%", ErrorCorrection::Low}, {"M", "15%", ErrorCorrection::Medium},
        {"Q", "25%", ErrorCorrection::Quartile}, {"H", "30%", ErrorCorrection::High}};
    for (int k = 0; k < 4; ++k) {
        auto* b = new QPushButton(QStringLiteral("%1  %2").arg(QLatin1String(levels[k].key),
                                                               QLatin1String(levels[k].pct)), page);
        b->setObjectName(QStringLiteral("qrLevel%1").arg(QLatin1String(levels[k].key)));
        b->setCheckable(true);
        b->setAutoDefault(false);
        b->setProperty("janusSegment", true);
        if (k == 0) b->setProperty("janusSegmentPos", QStringLiteral("first"));
        if (k == 3) b->setProperty("janusSegmentPos", QStringLiteral("last"));
        b->setAccessibleName(qtTrId("纠错等级 %1").arg(QLatin1String(levels[k].key)));
        m_correction->addButton(b, int(levels[k].level));
        seg->addWidget(b);
    }
    m_correction->button(int(ErrorCorrection::Medium))->setChecked(true);
    seg->addStretch(1);
    levelCol->addLayout(seg);
    left->addLayout(levelCol);

    // 尺寸(px);范围由输入框本身夹取,不另写「128 – 2048」
    auto* sizeCol = new QVBoxLayout;
    sizeCol->setSpacing(6);
    sizeCol->addWidget(fieldLabel(qtTrId("尺寸"), page));
    auto* sizeRow = new QHBoxLayout;
    sizeRow->setSpacing(8);
    m_size = new QSpinBox(page);
    m_size->setObjectName(QStringLiteral("qrSize"));
    m_size->setRange(128, 2048);
    m_size->setSingleStep(128);
    m_size->setValue(512);
    m_size->setFont(monoFont(m_size->font(), 13));
    m_size->setFixedWidth(90);
    m_size->setAccessibleName(qtTrId("尺寸"));
    sizeRow->addWidget(m_size);
    auto* px = new QLabel(QStringLiteral("px"), page);
    px->setProperty("janusRole", QStringLiteral("rowDesc"));
    sizeRow->addWidget(px);
    sizeRow->addStretch(1);
    sizeCol->addLayout(sizeRow);
    left->addLayout(sizeCol);
    left->addStretch(1);
    grid->addLayout(left, 1);

    // 右侧 200px 白卡预览
    m_preview = new QLabel(page);
    m_preview->setObjectName(QStringLiteral("qrPreview"));
    m_preview->setAlignment(Qt::AlignCenter);
    m_preview->setFixedSize(200, 200);
    m_preview->setAccessibleName(qtTrId("二维码预览"));
    m_preview->setStyleSheet(QStringLiteral("background:#FFFFFF;border-radius:8px;border:1px solid %1;")
        .arg(uikit::tokenColor(plugin::ThemeToken::Hairline, plugin::themeMode()).name()));
    grid->addWidget(m_preview, 0, Qt::AlignTop);
    outer->addLayout(grid, 1);

    auto* footer = new QHBoxLayout;
    footer->setSpacing(8);
    // 状态字只在出错时出现(「内容仅在本机生成。」不上界面,规则 6)。
    m_generateStatus = new QLabel(page);
    m_generateStatus->setObjectName(QStringLiteral("qrGenerateStatus"));
    m_generateStatus->setProperty("janusRole", QStringLiteral("rowDesc"));
    m_generateStatus->setWordWrap(true);
    footer->addWidget(m_generateStatus, 1);
    m_saveImage = new QPushButton(qtTrId("保存 PNG…"), page);
    m_saveImage->setObjectName(QStringLiteral("qrSaveImage"));
    m_saveImage->setAutoDefault(false);
    m_copyImage = new QPushButton(qtTrId("复制图片"), page);
    m_copyImage->setObjectName(QStringLiteral("qrCopyImage"));
    m_copyImage->setProperty("janusPrimary", true);
    m_copyImage->setAutoDefault(false);
    m_copyImage->setEnabled(false);
    m_saveImage->setEnabled(false);
    footer->addWidget(m_saveImage);
    footer->addWidget(m_copyImage);
    outer->addLayout(footer);

    // 输入 / 纠错 / 尺寸一变就重新生成(停顿 150 ms,连续敲字不逐键生成)。
    m_regen = new QTimer(this);
    m_regen->setSingleShot(true);
    m_regen->setInterval(150);
    connect(m_regen, &QTimer::timeout, this, &QrCodeDialog::generateCode);
    connect(m_input, &QPlainTextEdit::textChanged, this, [this] {
        updateByteCounter();
        m_regen->start();
    });
    connect(m_correction, &QButtonGroup::idClicked, this, [this] {
        updateByteCounter();
        m_regen->start();
    });
    connect(m_size, &QSpinBox::valueChanged, m_regen, qOverload<>(&QTimer::start));
    connect(m_copyImage, &QPushButton::clicked, this, [this]() {
        if (!m_generated.isNull())
            QApplication::clipboard()->setImage(m_generated);
    });
    connect(m_saveImage, &QPushButton::clicked, this,
            &QrCodeDialog::saveGenerated);
    updateByteCounter();
    return page;
}

void QrCodeDialog::updateByteCounter() {
    const int used = int(m_input->toPlainText().toUtf8().size());
    const int cap = byteCapacity(ErrorCorrection(m_correction->checkedId()));
    m_bytes->setText(qtTrId("%1 / %2 字节").arg(used).arg(cap));
}

void QrCodeDialog::startRecognition() {
    if (m_watcher.isRunning()) return;
    if (m_source.isNull()) {
        applyDecoded({{}, qtTrId("没有可识别的图片。")});
        return;
    }
    const QImage image = m_source;
    setScanSummary(QStringLiteral("clock"), {}, qtTrId("正在离线识别二维码…"));
    m_watcher.setFuture(QtConcurrent::run(&m_pool, [image]() {
        janus::base::HeavyWorkPermit permit;
        return QrCodeEngine::decode(image);
    }));
}

void QrCodeDialog::applyDecoded(const DecodeResult& result) {
    m_codes = result.codes;
    // 清掉上一轮的卡片(末尾的 stretch 留着)。
    while (m_resultsLayout->count() > 1) {
        QLayoutItem* item = m_resultsLayout->takeAt(0);
        if (item->widget()) item->widget()->deleteLater();
        delete item;
    }
    const auto mode = janus::plugin::themeMode();
    if (!result.ok()) {
        setScanSummary(QStringLiteral("x-circle"),
                       uikit::tokenColor(plugin::ThemeToken::Danger, mode), result.error);
        return;
    }
    if (m_codes.isEmpty()) {
        setScanSummary(QStringLiteral("info"), {}, qtTrId("没有发现可解码的二维码。"));
        return;
    }
    setScanSummary(QStringLiteral("check"), uikit::tokenColor(plugin::ThemeToken::Success, mode),
                   qtTrId("在当前图片中找到 %1 个二维码").arg(m_codes.size()));
    for (int index = 0; index < m_codes.size(); ++index)
        m_resultsLayout->insertWidget(index, buildResultCard(m_codes[index], index + 1));
}

void QrCodeDialog::generateCode() {
    QString error;
    m_generated = QrCodeEngine::generate(
        m_input->toPlainText(),
        ErrorCorrection(m_correction->checkedId()),
        m_size->value(), &error);
    if (m_generated.isNull()) {
        m_preview->clear();
        m_copyImage->setEnabled(false);
        m_saveImage->setEnabled(false);
        // 内容为空时不报错,只是没有预览。
        m_generateStatus->setText(m_input->toPlainText().isEmpty() ? QString() : error);
        return;
    }
    // 白卡留 10px 边,二维码 180px 见方(整数倍放大保持锐利)。
    m_preview->setPixmap(QPixmap::fromImage(m_generated).scaled(
        180, 180, Qt::KeepAspectRatio, Qt::FastTransformation));
    m_copyImage->setEnabled(true);
    m_saveImage->setEnabled(true);
    m_generateStatus->clear();
}

void QrCodeDialog::saveGenerated() {
    if (m_generated.isNull()) return;
    const QString path = QFileDialog::getSaveFileName(
        this, qtTrId("保存二维码"), QStringLiteral("qrcode.png"),
        qtTrId("PNG 图片 (*.png)"));
    if (!path.isEmpty() && !m_generated.save(path, "PNG")) {
        QMessageBox::warning(this, qtTrId("保存二维码"),
                             qtTrId("无法保存文件：%1").arg(path));
    }
}

void QrCodeDialog::changeEvent(QEvent* event) {
    QDialog::changeEvent(event);
    if (event->type() == QEvent::PaletteChange
        || event->type() == QEvent::ApplicationPaletteChange
        || event->type() == QEvent::StyleChange) {
        applyTheme();
    }
}

void QrCodeDialog::applyTheme() {
    if (m_applyingTheme) return;
    m_applyingTheme = true;
    const auto resetGuard = qScopeGuard([this] { m_applyingTheme = false; });

    const auto mode = plugin::themeMode();
    const QString hair = uikit::tokenColor(plugin::ThemeToken::Hairline, mode).name();
    const QString sunken = uikit::tokenColor(plugin::ThemeToken::SurfaceSunken, mode).name();
    const QString ring = uikit::chromeColor(uikit::ChromeToken::AccentRing, mode).name();
    if (m_preview) {
        const QString previewQss = QStringLiteral(
            "background:#FFFFFF;border-radius:8px;border:1px solid %1;").arg(hair);
        if (m_preview->styleSheet() != previewQss) m_preview->setStyleSheet(previewQss);
    }
    if (m_scanIcon && m_scanToneDefault && !m_scanIconId.isEmpty()) {
        m_scanIcon->setPixmap(janus::uikit::IconRepository::pixmap(
            m_scanIconId, uikit::tokenColor(plugin::ThemeToken::TextMuted, mode), 16));
    }
    if (m_results) {
        for (QFrame* card : m_results->findChildren<QFrame*>()) {
            const int num = card->property("qrCardNumber").toInt();
            if (num <= 0) continue;
            const QString cardQss = QStringLiteral(
                "QFrame#qrCard%1{border:1px solid %2;border-radius:8px;}").arg(num).arg(hair);
            if (card->styleSheet() != cardQss) card->setStyleSheet(cardQss);
            if (auto* badge = card->findChild<QLabel*>(QStringLiteral("qrCardBadge%1").arg(num))) {
                const QString badgeQss = QStringLiteral(
                    "background:%1;color:#FFFFFF;border-radius:5px;").arg(ring);
                if (badge->styleSheet() != badgeQss) badge->setStyleSheet(badgeQss);
            }
            if (auto* val = card->findChild<QLabel*>(QStringLiteral("qrCardText%1").arg(num))) {
                const QString valQss = QStringLiteral(
                    "background:%1;border-radius:6px;padding:7px 10px;").arg(sunken);
                if (val->styleSheet() != valQss) val->setStyleSheet(valQss);
            }
        }
    }
}

}  // namespace janus::qrcode
