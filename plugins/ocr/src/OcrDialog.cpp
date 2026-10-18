#include "OcrDialog.h"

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
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSaveFile>
#include <QSignalBlocker>
#include <QUrl>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <exception>
#include <utility>

namespace janus::ocr {

OcrDialog::OcrDialog(const QImage& image, QWidget* parent)
    : OcrDialog(image, Backend{}, parent) {}

OcrDialog::OcrDialog(const QImage& image, Backend backend, QWidget* parent)
    : QDialog(parent), m_image(image), m_backend(std::move(backend)) {
    if (!m_backend.availableLanguages)
        m_backend.availableLanguages = &OcrEngine::availableLanguages;
    if (!m_backend.recognize)
        m_backend.recognize = &OcrEngine::recognize;
    if (!m_backend.openLanguageSettings) {
        m_backend.openLanguageSettings = [] {
            return QDesktopServices::openUrl(
                QUrl(QStringLiteral("ms-settings:regionlanguage")));
        };
    }
    setObjectName(QStringLiteral("ocrDialog"));
    setWindowTitle(qtTrId("提取文字（OCR）"));
    resize(fontMetrics().height() * 42, fontMetrics().height() * 30);
    m_pool.setMaxThreadCount(1);

    auto* root = new QVBoxLayout(this);
    auto* controls = new QHBoxLayout;
    controls->addWidget(new QLabel(qtTrId("识别语言"), this));
    m_language = new QComboBox(this);
    m_language->setObjectName(QStringLiteral("ocrLanguage"));
    controls->addWidget(m_language, 1);
    m_recognize = new QPushButton(qtTrId("开始识别"), this);
    m_recognize->setObjectName(QStringLiteral("ocrRecognize"));
    controls->addWidget(m_recognize);
    root->addLayout(controls);

    auto* readiness = new QHBoxLayout;
    m_refresh = new QPushButton(qtTrId("重新检测语言包"), this);
    m_refresh->setObjectName(QStringLiteral("ocrRefreshLanguages"));
    readiness->addWidget(m_refresh);
    m_install = new QPushButton(qtTrId("安装语言组件…"), this);
    m_install->setObjectName(QStringLiteral("ocrInstallLanguage"));
    readiness->addWidget(m_install);
    readiness->addStretch();
    root->addLayout(readiness);

    m_guidance = new QLabel(qtTrId("在 Windows 设置中添加所需语言并安装其语言组件，完成后返回此窗口点击“重新检测语言包”。"), this);
    m_guidance->setObjectName(QStringLiteral("ocrLanguageGuidance"));
    m_guidance->setWordWrap(true);
    root->addWidget(m_guidance);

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
    connect(m_refresh, &QPushButton::clicked, this,
            &OcrDialog::refreshLanguages);
    connect(m_install, &QPushButton::clicked, this, [this]() {
        if (m_state == State::Recognizing) return;
        // Opening Windows Settings is always an explicit user action. This
        // plugin does not fetch models or install Windows components itself.
        if (!m_backend.openLanguageSettings()) {
            m_status->setText(qtTrId("无法打开 Windows 设置，请手动打开“设置 → 时间和语言 → 语言和区域”，安装语言组件后重新检测。"));
        }
    });
    connect(m_copy, &QPushButton::clicked, this, [this]() {
        QApplication::clipboard()->setText(m_text->toPlainText());
    });
    connect(m_save, &QPushButton::clicked, this, &OcrDialog::saveText);
    connect(m_text, &QPlainTextEdit::textChanged, this,
            &OcrDialog::updateControls);
    connect(close, &QPushButton::clicked, this, &QDialog::close);
    connect(&m_watcher, &QFutureWatcher<OcrResult>::finished, this, [this]() {
        applyResult(m_watcher.result());
    });

    refreshLanguages();
    if (m_hasLanguages) startRecognition();
}

OcrDialog::~OcrDialog() {
    m_watcher.disconnect();
    m_watcher.cancel();
    m_pool.clear();
    m_pool.waitForDone();
}

void OcrDialog::closeEvent(QCloseEvent* event) {
    if (m_state == State::Recognizing) {
        m_status->setText(qtTrId("正在识别，请稍候…"));
        event->ignore();
        return;
    }
    QDialog::closeEvent(event);
}

void OcrDialog::reject() {
    if (m_state == State::Recognizing) {
        m_status->setText(qtTrId("正在识别，请稍候…"));
        return;
    }
    QDialog::reject();
}

bool OcrDialog::reloadLanguages() {
    const QString selected = m_language->currentData().toString();
    const QSignalBlocker blocker(m_language);
    m_language->clear();
    m_language->addItem(qtTrId("自动（Windows 用户语言）"), QString{});
    for (const OcrLanguage& language : m_backend.availableLanguages()) {
        m_language->addItem(
            QStringLiteral("%1 (%2)").arg(language.displayName, language.tag),
            language.tag);
    }
    const int preserved = m_language->findData(selected);
    m_language->setCurrentIndex(preserved >= 0 ? preserved : 0);
    m_hasLanguages = m_language->count() > 1;
    return preserved >= 0;
}

void OcrDialog::refreshLanguages() {
    if (m_state == State::Recognizing) return;
    const bool preserved = reloadLanguages();
    m_state = m_hasLanguages ? State::Ready : State::NeedsLanguage;
    m_status->setText(!m_hasLanguages
        ? qtTrId("未检测到可用的 Windows OCR 语言包。请安装语言组件后重新检测。")
        : !preserved
            ? qtTrId("所选语言包已不可用，请选择可用语言后重试。")
            : qtTrId("已检测到 %1 个 OCR 语言包，可在本机离线识别。")
                  .arg(m_language->count() - 1));
    updateControls();
}

void OcrDialog::updateControls() {
    const bool busy = m_state == State::Recognizing;
    m_language->setEnabled(!busy && m_hasLanguages);
    m_recognize->setEnabled(!busy && m_hasLanguages && !m_image.isNull());
    m_refresh->setEnabled(!busy);
    m_install->setEnabled(!busy);
    m_guidance->setVisible(!m_hasLanguages);
    m_text->setReadOnly(busy);
    const bool hasText = !m_text->toPlainText().trimmed().isEmpty();
    m_copy->setEnabled(!busy && hasText);
    m_save->setEnabled(!busy && hasText);
}

void OcrDialog::startRecognition() {
    if (m_state == State::Recognizing) return;
    if (m_image.isNull()) {
        applyResult({{}, {}, qtTrId("没有可识别的图片。")});
        return;
    }

    // A language pack can be removed while the dialog stays open. Revalidate
    // before starting work and never silently switch a requested language.
    const QString selected = m_language->currentData().toString();
    refreshLanguages();
    if (!m_hasLanguages
        || selected != m_language->currentData().toString()) return;

    const QImage image = m_image;
    const QString language = m_language->currentData().toString();
    const auto recognize = m_backend.recognize;
    m_state = State::Recognizing;
    updateControls();
    m_status->setText(qtTrId("正在离线识别…"));
    m_watcher.setFuture(QtConcurrent::run(&m_pool, [image, language, recognize]() {
        janus::base::HeavyWorkPermit permit;
        try {
            return recognize(image, language);
        } catch (const std::exception& e) {
            return OcrResult{{}, {}, qtTrId("OCR 识别失败：%1")
                .arg(QString::fromUtf8(e.what()))};
        } catch (...) {
            return OcrResult{{}, {}, qtTrId("OCR 识别失败。")};
        }
    }));
}

void OcrDialog::applyResult(const OcrResult& result) {
    if (!result.ok()) {
        // Keep any edited text on failure. Retesting the language inventory
        // also turns a removed-pack failure into an actionable setup state.
        m_state = State::Error;
        refreshLanguages();
        if (m_hasLanguages) {
            m_state = State::Error;
            m_status->setText(result.error);
        }
        updateControls();
        return;
    }

    m_state = State::Ready;
    m_text->setPlainText(result.text);
    const bool hasText = !result.text.trimmed().isEmpty();
    updateControls();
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
