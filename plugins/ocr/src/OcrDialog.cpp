#include "OcrDialog.h"

#include "janus/base/ThreadPoolTuning.h"

#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSaveFile>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

namespace janus::ocr {

OcrDialog::OcrDialog(const QImage& image, QWidget* parent)
    : QDialog(parent), m_image(image) {
    setObjectName(QStringLiteral("ocrDialog"));
    setWindowTitle(qtTrId("提取文字（OCR）"));
    resize(fontMetrics().height() * 42, fontMetrics().height() * 30);
    m_pool.setMaxThreadCount(1);

    auto* root = new QVBoxLayout(this);
    auto* controls = new QHBoxLayout;
    controls->addWidget(new QLabel(qtTrId("识别语言"), this));
    m_language = new QComboBox(this);
    m_language->setObjectName(QStringLiteral("ocrLanguage"));
    m_language->addItem(qtTrId("自动（Windows 用户语言）"), QString{});
    for (const OcrLanguage& language : OcrEngine::availableLanguages()) {
        m_language->addItem(
            QStringLiteral("%1 (%2)").arg(language.displayName, language.tag),
            language.tag);
    }
    controls->addWidget(m_language, 1);
    m_recognize = new QPushButton(qtTrId("开始识别"), this);
    m_recognize->setObjectName(QStringLiteral("ocrRecognize"));
    controls->addWidget(m_recognize);
    root->addLayout(controls);

    m_status = new QLabel(qtTrId("所有识别均在本机离线完成。"), this);
    m_status->setObjectName(QStringLiteral("ocrStatus"));
    m_status->setWordWrap(true);
    root->addWidget(m_status);

    m_text = new QPlainTextEdit(this);
    m_text->setObjectName(QStringLiteral("ocrText"));
    m_text->setPlaceholderText(qtTrId("识别出的文字将显示在这里。"));
    root->addWidget(m_text, 1);

    auto* buttons = new QDialogButtonBox(this);
    m_copy = buttons->addButton(qtTrId("复制文字"),
                                QDialogButtonBox::ActionRole);
    m_copy->setObjectName(QStringLiteral("ocrCopy"));
    m_save = buttons->addButton(qtTrId("保存 TXT…"),
                                QDialogButtonBox::ActionRole);
    m_save->setObjectName(QStringLiteral("ocrSave"));
    auto* close = buttons->addButton(QDialogButtonBox::Close);
    close->setObjectName(QStringLiteral("ocrClose"));
    m_copy->setEnabled(false);
    m_save->setEnabled(false);
    root->addWidget(buttons);

    connect(m_recognize, &QPushButton::clicked, this,
            &OcrDialog::startRecognition);
    connect(m_copy, &QPushButton::clicked, this, [this]() {
        QApplication::clipboard()->setText(m_text->toPlainText());
    });
    connect(m_save, &QPushButton::clicked, this, &OcrDialog::saveText);
    connect(close, &QPushButton::clicked, this, &QDialog::close);
    connect(&m_watcher, &QFutureWatcher<OcrResult>::finished, this, [this]() {
        applyResult(m_watcher.result());
    });

    startRecognition();
}

OcrDialog::~OcrDialog() {
    m_watcher.disconnect();
    m_watcher.cancel();
    m_pool.clear();
    m_pool.waitForDone();
}

void OcrDialog::closeEvent(QCloseEvent* event) {
    if (m_watcher.isRunning()) {
        m_status->setText(qtTrId("正在识别，请稍候…"));
        event->ignore();
        return;
    }
    QDialog::closeEvent(event);
}

void OcrDialog::startRecognition() {
    if (m_watcher.isRunning()) return;
    if (m_image.isNull()) {
        applyResult({{}, {}, qtTrId("没有可识别的图片。")});
        return;
    }

    const QImage image = m_image;
    const QString language = m_language->currentData().toString();
    m_language->setEnabled(false);
    m_recognize->setEnabled(false);
    m_copy->setEnabled(false);
    m_save->setEnabled(false);
    m_status->setText(qtTrId("正在离线识别…"));
    m_watcher.setFuture(QtConcurrent::run(&m_pool, [image, language]() {
        janus::base::HeavyWorkPermit permit;
        return OcrEngine::recognize(image, language);
    }));
}

void OcrDialog::applyResult(const OcrResult& result) {
    m_language->setEnabled(true);
    m_recognize->setEnabled(true);
    if (!result.ok()) {
        m_status->setText(result.error);
        return;
    }

    m_text->setPlainText(result.text);
    const bool hasText = !result.text.trimmed().isEmpty();
    m_copy->setEnabled(hasText);
    m_save->setEnabled(hasText);
    m_status->setText(hasText
        ? qtTrId("识别完成：%1 行。数据未离开本机。")
              .arg(result.lines.size())
        : qtTrId("识别完成，但没有发现文字。"));
}

void OcrDialog::saveText() {
    const QString path = QFileDialog::getSaveFileName(
        this, qtTrId("保存 OCR 文字"), QStringLiteral("ocr.txt"),
        qtTrId("文本文件 (*.txt)"));
    if (path.isEmpty()) return;

    const QByteArray text = m_text->toPlainText().toUtf8();
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)
        || file.write(text) != text.size()
        || !file.commit()) {
        QMessageBox::warning(this, qtTrId("保存 OCR 文字"),
                             qtTrId("无法保存文件：%1").arg(path));
    }
}

}  // namespace janus::ocr
