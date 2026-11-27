#pragma once

#include "OcrEngine.h"
#include "janus/ai/OcrModel.h"

#include <QDialog>
#include <QFutureWatcher>
#include <QImage>
#include <QThreadPool>

#include <atomic>
#include <functional>
#include <memory>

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
    enum class EngineMode { WindowsOcr = 0, LocalOnnx = 1 };
    Q_ENUM(EngineMode)
    enum class State { NeedsLanguage, Ready, Recognizing, Error };
    Q_ENUM(State)

    // Production uses Windows OCR by default and optionally Local PP-OCRv4 ONNX.
    // Overrides keep readiness, download, and retry tests deterministic.
    struct Backend {
        std::function<QVector<OcrLanguage>()> availableLanguages;
        std::function<OcrResult(const QImage&, const QString&)> recognize;
        std::function<bool()> openLanguageSettings;
        std::function<QVector<janus::ai::OcrModelPackage>()> onnxPackages;
        std::function<janus::ai::Status(const QString&)> onnxStatus;
        std::function<qint64(const QString&)> onnxPendingBytes;
        std::function<janus::ai::Result(const QString&, const std::atomic_bool*,
                                        janus::ai::InstallProgress*)> onnxInstall;
        std::function<OcrResult(const QImage&, const QString&,
                                const std::atomic_bool*)> onnxRecognize;
        int responseTimeoutMs = 30000;   // B4-05:引擎多久没回就报失败(测试可调短)
    };

    explicit OcrDialog(const QImage& image, QWidget* parent = nullptr);
    OcrDialog(const QImage& image, Backend backend, QWidget* parent = nullptr);
    ~OcrDialog() override;

    State state() const noexcept { return m_state; }
    EngineMode engineMode() const noexcept { return m_engineMode; }

public slots:
    void reject() override;

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    // B4-05 状态条语气:决定底色与图标。
    enum class Tone { Info, Lock, Success, Warning, Danger, Busy };
    void setMessage(Tone tone, const QString& text);
    void startRecognition();
    void startModelDownload();
    void cancelActiveOperation();
    void onEngineChanged(int index);
    void applyResult(const OcrResult& result);
    bool refuseCloseWhileBusy();   // 还在识别(或超时后引擎还没退出)时拒绝关窗并说明
    void refreshLanguages();
    bool reloadLanguages();
    void updateControls();
    void saveText();

    QImage                    m_image;
    Backend                   m_backend;
    EngineMode                m_engineMode = EngineMode::WindowsOcr;
    State                     m_state = State::NeedsLanguage;
    bool                      m_hasLanguages = false;
    bool                      m_downloadingModel = false;
    QComboBox*                m_engine = nullptr;
    QComboBox*                m_language = nullptr;
    QFrame*                   m_msgBar = nullptr;
    QLabel*                   m_msgIcon = nullptr;
    QWidget*                  m_spinner = nullptr;
    QLabel*                   m_status = nullptr;
    QWidget*                  m_skeleton = nullptr;   // 识别中盖在结果区上的骨架条
    bool                      m_ranOnce = false;      // 识别过一次:主按钮改「重新识别」
    QPlainTextEdit*           m_text = nullptr;
    QPushButton*              m_recognize = nullptr;
    QPushButton*              m_downloadModel = nullptr;
    QPushButton*              m_cancelBtn = nullptr;
    QPushButton*              m_refresh = nullptr;
    QPushButton*              m_install = nullptr;
    QPushButton*              m_copy = nullptr;
    QPushButton*              m_save = nullptr;
    QPushButton*              m_selectOnImage = nullptr;   // B4-T1 在图上选择文字
    QVector<OcrLine>          m_lines;                     // 最近一次识别的行(带原图坐标)
    QThreadPool               m_pool;
    QFutureWatcher<OcrResult> m_watcher;
    QFutureWatcher<janus::ai::Result> m_downloadWatcher;
    quint64                   m_runGeneration = 0;
    quint64                   m_activeRunGen = 0;
    std::shared_ptr<std::atomic_bool> m_activeCancel;
    std::shared_ptr<janus::ai::InstallProgress> m_downloadProgress;
    QTimer*                   m_downloadPoll = nullptr;
    QTimer*                   m_watchdog = nullptr;   // B4-05:识别引擎 30 秒没回就报失败、允许重试
};

}  // namespace janus::ocr
