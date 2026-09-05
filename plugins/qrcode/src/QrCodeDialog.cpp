#include "QrCodeDialog.h"

#include "janus/base/ThreadPoolTuning.h"

#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QComboBox>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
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

QString oneLineSummary(const DecodedCode& code, int number) {
    QString summary = code.text.simplified();
    if (summary.isEmpty()) summary = QString::fromLatin1(code.payload.toHex(' '));
    if (summary.size() > 80) summary = summary.left(77) + QStringLiteral("…");
    return qtTrId("二维码 %1：%2").arg(number).arg(summary);
}

}  // namespace

QrCodeDialog::QrCodeDialog(const QImage& source, Page page, QWidget* parent)
    : QDialog(parent), m_source(source) {
    setObjectName(QStringLiteral("qrCodeDialog"));
    setWindowTitle(qtTrId("二维码工具"));
    resize(fontMetrics().height() * 46, fontMetrics().height() * 34);
    m_pool.setMaxThreadCount(1);

    auto* root = new QVBoxLayout(this);
    m_tabs = new QTabWidget(this);
    m_tabs->setObjectName(QStringLiteral("qrTabs"));
    m_tabs->addTab(buildRecognizePage(), qtTrId("识别"));
    m_tabs->addTab(buildGeneratePage(), qtTrId("生成"));
    root->addWidget(m_tabs, 1);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::close);
    root->addWidget(buttons);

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
        m_scanStatus->setText(qtTrId("正在识别，请稍候…"));
        event->ignore();
        return;
    }
    QDialog::closeEvent(event);
}

QWidget* QrCodeDialog::buildRecognizePage() {
    auto* page = new QWidget(this);
    auto* root = new QVBoxLayout(page);
    auto* top = new QHBoxLayout;
    m_scanStatus = new QLabel(page);
    m_scanStatus->setObjectName(QStringLiteral("qrScanStatus"));
    m_scanStatus->setWordWrap(true);
    top->addWidget(m_scanStatus, 1);
    m_scan = new QPushButton(qtTrId("重新识别"), page);
    m_scan->setObjectName(QStringLiteral("qrScan"));
    top->addWidget(m_scan);
    root->addLayout(top);

    auto* body = new QHBoxLayout;
    m_results = new QListWidget(page);
    m_results->setObjectName(QStringLiteral("qrResults"));
    m_results->setMinimumWidth(fontMetrics().horizontalAdvance(
                                   QString(28, QLatin1Char('M'))));
    body->addWidget(m_results, 2);
    m_decodedText = new QPlainTextEdit(page);
    m_decodedText->setObjectName(QStringLiteral("qrDecodedText"));
    m_decodedText->setReadOnly(true);
    m_decodedText->setPlaceholderText(qtTrId("识别结果将显示在这里。"));
    body->addWidget(m_decodedText, 3);
    root->addLayout(body, 1);

    auto* actions = new QHBoxLayout;
    m_copyResult = new QPushButton(qtTrId("复制内容"), page);
    m_copyResult->setObjectName(QStringLiteral("qrCopyResult"));
    m_openUrl = new QPushButton(qtTrId("打开链接"), page);
    m_openUrl->setObjectName(QStringLiteral("qrOpenUrl"));
    m_copyResult->setEnabled(false);
    m_openUrl->setEnabled(false);
    actions->addStretch(1);
    actions->addWidget(m_copyResult);
    actions->addWidget(m_openUrl);
    root->addLayout(actions);

    connect(m_scan, &QPushButton::clicked, this,
            &QrCodeDialog::startRecognition);
    connect(m_results, &QListWidget::currentRowChanged, this,
            &QrCodeDialog::selectDecoded);
    connect(m_copyResult, &QPushButton::clicked, this, [this]() {
        const int row = m_results->currentRow();
        if (row >= 0 && row < m_codes.size())
            QApplication::clipboard()->setText(m_codes[row].text);
    });
    connect(m_openUrl, &QPushButton::clicked, this, [this]() {
        const int row = m_results->currentRow();
        if (row < 0 || row >= m_codes.size()) return;
        const QUrl url = actionableUrl(m_codes[row].text);
        if (!url.isEmpty()) QDesktopServices::openUrl(url);
    });
    m_scanStatus->setText(m_source.isNull()
        ? qtTrId("请先打开一张包含二维码的图片。")
        : qtTrId("等待识别。"));
    return page;
}

QWidget* QrCodeDialog::buildGeneratePage() {
    auto* page = new QWidget(this);
    auto* root = new QVBoxLayout(page);
    root->addWidget(new QLabel(qtTrId("二维码内容"), page));
    m_input = new QPlainTextEdit(page);
    m_input->setObjectName(QStringLiteral("qrInput"));
    m_input->setPlaceholderText(qtTrId("输入文字、网址或联系方式。"));
    m_input->setMaximumHeight(fontMetrics().height() * 7);
    root->addWidget(m_input);

    auto* settings = new QHBoxLayout;
    settings->addWidget(new QLabel(qtTrId("纠错等级"), page));
    m_correction = new QComboBox(page);
    m_correction->setObjectName(QStringLiteral("qrCorrection"));
    m_correction->addItem(QStringLiteral("L (7%)"),
                          int(ErrorCorrection::Low));
    m_correction->addItem(QStringLiteral("M (15%)"),
                          int(ErrorCorrection::Medium));
    m_correction->addItem(QStringLiteral("Q (25%)"),
                          int(ErrorCorrection::Quartile));
    m_correction->addItem(QStringLiteral("H (30%)"),
                          int(ErrorCorrection::High));
    m_correction->setCurrentIndex(1);
    settings->addWidget(m_correction);
    settings->addSpacing(fontMetrics().horizontalAdvance(QStringLiteral("MM")));
    settings->addWidget(new QLabel(qtTrId("图片尺寸"), page));
    m_size = new QSpinBox(page);
    m_size->setObjectName(QStringLiteral("qrSize"));
    m_size->setRange(128, 2048);
    m_size->setSingleStep(128);
    m_size->setValue(512);
    m_size->setSuffix(qtTrId(" 像素"));
    settings->addWidget(m_size);
    auto* generate = new QPushButton(qtTrId("生成二维码"), page);
    generate->setObjectName(QStringLiteral("qrGenerate"));
    settings->addWidget(generate);
    settings->addStretch(1);
    root->addLayout(settings);

    m_preview = new QLabel(page);
    m_preview->setObjectName(QStringLiteral("qrPreview"));
    m_preview->setAlignment(Qt::AlignCenter);
    m_preview->setMinimumSize(fontMetrics().height() * 12,
                              fontMetrics().height() * 12);
    root->addWidget(m_preview, 1);

    auto* footer = new QHBoxLayout;
    m_generateStatus = new QLabel(qtTrId("内容仅在本机生成。"), page);
    m_generateStatus->setObjectName(QStringLiteral("qrGenerateStatus"));
    footer->addWidget(m_generateStatus, 1);
    m_copyImage = new QPushButton(qtTrId("复制图片"), page);
    m_copyImage->setObjectName(QStringLiteral("qrCopyImage"));
    m_saveImage = new QPushButton(qtTrId("保存 PNG…"), page);
    m_saveImage->setObjectName(QStringLiteral("qrSaveImage"));
    m_copyImage->setEnabled(false);
    m_saveImage->setEnabled(false);
    footer->addWidget(m_copyImage);
    footer->addWidget(m_saveImage);
    root->addLayout(footer);

    connect(generate, &QPushButton::clicked, this,
            &QrCodeDialog::generateCode);
    connect(m_copyImage, &QPushButton::clicked, this, [this]() {
        if (!m_generated.isNull())
            QApplication::clipboard()->setImage(m_generated);
    });
    connect(m_saveImage, &QPushButton::clicked, this,
            &QrCodeDialog::saveGenerated);
    return page;
}

void QrCodeDialog::startRecognition() {
    if (m_watcher.isRunning()) return;
    if (m_source.isNull()) {
        applyDecoded({{}, qtTrId("没有可识别的图片。")});
        return;
    }
    const QImage image = m_source;
    m_scan->setEnabled(false);
    m_copyResult->setEnabled(false);
    m_openUrl->setEnabled(false);
    m_results->clear();
    m_decodedText->clear();
    m_scanStatus->setText(qtTrId("正在离线识别二维码…"));
    m_watcher.setFuture(QtConcurrent::run(&m_pool, [image]() {
        janus::base::HeavyWorkPermit permit;
        return QrCodeEngine::decode(image);
    }));
}

void QrCodeDialog::applyDecoded(const DecodeResult& result) {
    m_scan->setEnabled(true);
    m_codes = result.codes;
    m_results->clear();
    if (!result.ok()) {
        m_scanStatus->setText(result.error);
        return;
    }
    for (int index = 0; index < m_codes.size(); ++index)
        m_results->addItem(oneLineSummary(m_codes[index], index + 1));
    if (m_codes.isEmpty()) {
        m_scanStatus->setText(qtTrId("没有发现可解码的二维码。"));
        return;
    }
    m_scanStatus->setText(qtTrId("识别完成：发现 %1 个二维码。")
                              .arg(m_codes.size()));
    m_results->setCurrentRow(0);
}

void QrCodeDialog::selectDecoded(int row) {
    const bool valid = row >= 0 && row < m_codes.size();
    m_copyResult->setEnabled(valid);
    if (!valid) {
        m_decodedText->clear();
        m_openUrl->setEnabled(false);
        return;
    }
    const DecodedCode& code = m_codes[row];
    QString shown = code.text;
    if (!code.validUtf8) {
        shown += QStringLiteral("\n\n");
        shown += qtTrId("原始字节（十六进制）：%1%2")
                     .arg(QStringLiteral("\n"),
                          QString::fromLatin1(code.payload.toHex(' ')));
    }
    m_decodedText->setPlainText(shown);
    updateUrlAction();
}

void QrCodeDialog::updateUrlAction() {
    const int row = m_results->currentRow();
    m_openUrl->setEnabled(row >= 0 && row < m_codes.size()
                          && !actionableUrl(m_codes[row].text).isEmpty());
}

void QrCodeDialog::generateCode() {
    QString error;
    m_generated = QrCodeEngine::generate(
        m_input->toPlainText(),
        ErrorCorrection(m_correction->currentData().toInt()),
        m_size->value(), &error);
    if (m_generated.isNull()) {
        m_preview->clear();
        m_copyImage->setEnabled(false);
        m_saveImage->setEnabled(false);
        m_generateStatus->setText(error);
        return;
    }
    const int previewSide = std::max(64, std::min(m_preview->width(),
                                                  m_preview->height()));
    m_preview->setPixmap(QPixmap::fromImage(m_generated).scaled(
        previewSide, previewSide, Qt::KeepAspectRatio,
        Qt::FastTransformation));
    m_copyImage->setEnabled(true);
    m_saveImage->setEnabled(true);
    m_generateStatus->setText(qtTrId("二维码已生成：%1 × %1 像素。")
                                  .arg(m_generated.width()));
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

}  // namespace janus::qrcode
