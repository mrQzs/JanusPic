#pragma once

#include "OcrEngine.h"

#include <QDialog>
#include <QFutureWatcher>
#include <QImage>
#include <QThreadPool>

#include <functional>

class QComboBox;
class QCloseEvent;
class QLabel;
class QPlainTextEdit;
class QPushButton;

namespace janus::ocr {

class OcrDialog final : public QDialog {
    Q_OBJECT
public:
    enum class State { NeedsLanguage, Ready, Recognizing, Error };
    Q_ENUM(State)

    // Production uses Windows OCR. Overrides keep readiness and retry tests
    // deterministic without installing language packs or opening Settings.
    struct Backend {
        std::function<QVector<OcrLanguage>()> availableLanguages;
        std::function<OcrResult(const QImage&, const QString&)> recognize;
        std::function<bool()> openLanguageSettings;
    };

    explicit OcrDialog(const QImage& image, QWidget* parent = nullptr);
    OcrDialog(const QImage& image, Backend backend, QWidget* parent = nullptr);
    ~OcrDialog() override;

    State state() const noexcept { return m_state; }

public slots:
    void reject() override;

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    void startRecognition();
    void applyResult(const OcrResult& result);
    void refreshLanguages();
    bool reloadLanguages();
    void updateControls();
    void saveText();

    QImage                    m_image;
    Backend                   m_backend;
    State                     m_state = State::NeedsLanguage;
    bool                      m_hasLanguages = false;
    QComboBox*                m_language = nullptr;
    QLabel*                   m_status = nullptr;
    QLabel*                   m_guidance = nullptr;
    QPlainTextEdit*           m_text = nullptr;
    QPushButton*              m_recognize = nullptr;
    QPushButton*              m_refresh = nullptr;
    QPushButton*              m_install = nullptr;
    QPushButton*              m_copy = nullptr;
    QPushButton*              m_save = nullptr;
    QThreadPool               m_pool;
    QFutureWatcher<OcrResult> m_watcher;
};

}  // namespace janus::ocr
