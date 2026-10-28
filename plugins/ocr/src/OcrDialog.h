#pragma once

#include "OcrEngine.h"

#include <QDialog>
#include <QFutureWatcher>
#include <QImage>
#include <QThreadPool>

#include <functional>

class QComboBox;
class QCloseEvent;
class QFrame;
class QLabel;
class QPlainTextEdit;
class QPushButton;

class QTimer;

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
        int responseTimeoutMs = 30000;   // B4-05:引擎多久没回就报失败(测试可调短)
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
    // B4-05 状态条语气:决定底色与图标。
    enum class Tone { Info, Lock, Success, Warning, Danger, Busy };
    void setMessage(Tone tone, const QString& text);
    void startRecognition();
    void applyResult(const OcrResult& result);
    bool refuseCloseWhileBusy();   // 还在识别(或超时后引擎还没退出)时拒绝关窗并说明
    void refreshLanguages();
    bool reloadLanguages();
    void updateControls();
    void saveText();

    QImage                    m_image;
    Backend                   m_backend;
    State                     m_state = State::NeedsLanguage;
    bool                      m_hasLanguages = false;
    QComboBox*                m_language = nullptr;
    QFrame*                   m_msgBar = nullptr;
    QLabel*                   m_msgIcon = nullptr;
    QWidget*                  m_spinner = nullptr;
    QLabel*                   m_status = nullptr;
    QWidget*                  m_skeleton = nullptr;   // 识别中盖在结果区上的骨架条
    bool                      m_ranOnce = false;      // 识别过一次:主按钮改「重新识别」
    QPlainTextEdit*           m_text = nullptr;
    QPushButton*              m_recognize = nullptr;
    QPushButton*              m_refresh = nullptr;
    QPushButton*              m_install = nullptr;
    QPushButton*              m_copy = nullptr;
    QPushButton*              m_save = nullptr;
    QPushButton*              m_selectOnImage = nullptr;   // B4-T1 在图上选择文字
    QVector<OcrLine>          m_lines;                     // 最近一次识别的行(带原图坐标)
    QThreadPool               m_pool;
    QFutureWatcher<OcrResult> m_watcher;
    QTimer*                   m_watchdog = nullptr;   // B4-05:识别引擎 30 秒没回就报失败、允许重试
};

}  // namespace janus::ocr
