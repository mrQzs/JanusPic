#pragma once

#include "QrCodeEngine.h"

#include <QDialog>
#include <QFutureWatcher>
#include <QImage>
#include <QThreadPool>

class QCloseEvent;
class QLabel;
class QButtonGroup;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;
class QTabWidget;
class QTimer;
class QVBoxLayout;

namespace janus::qrcode {

class QrCodeDialog final : public QDialog {
    Q_OBJECT
public:
    enum class Page { Recognize, Generate };

    explicit QrCodeDialog(const QImage& source, Page page,
                          QWidget* parent = nullptr);
    ~QrCodeDialog() override;

    void setSourceImage(const QImage& source);
    void setCurrentPage(Page page);

protected:
    void closeEvent(QCloseEvent* event) override;
    void changeEvent(QEvent* event) override;

private:
    void applyTheme();
    QWidget* buildRecognizePage();
    QWidget* buildGeneratePage();
    void startRecognition();
    void applyDecoded(const DecodeResult& result);
    void setScanSummary(const QString& iconId, const QColor& tone, const QString& text);
    QWidget* buildResultCard(const DecodedCode& code, int number);
    void updateByteCounter();
    void generateCode();
    void saveGenerated();

    QImage                       m_source;
    QImage                       m_generated;
    QVector<DecodedCode>         m_codes;
    QTabWidget*                  m_tabs = nullptr;
    QLabel*                      m_scanIcon = nullptr;
    QLabel*                      m_scanStatus = nullptr;
    QWidget*                     m_results = nullptr;      // 结果卡片容器(B4-06)
    QVBoxLayout*                 m_resultsLayout = nullptr;
    QPlainTextEdit*              m_input = nullptr;
    QLabel*                      m_bytes = nullptr;        // 「28 / 2953 字节」
    QButtonGroup*                m_correction = nullptr;   // L / M / Q / H 分段
    QSpinBox*                    m_size = nullptr;
    QTimer*                      m_regen = nullptr;        // 输入停顿 150 ms 后重新生成
    QLabel*                      m_preview = nullptr;
    QLabel*                      m_generateStatus = nullptr;
    QPushButton*                 m_copyImage = nullptr;
    QPushButton*                 m_saveImage = nullptr;
    QThreadPool                  m_pool;
    QFutureWatcher<DecodeResult> m_watcher;
    bool                         m_rescanPending = false;
    bool                         m_applyingTheme = false;
    QString                      m_scanIconId;
    bool                         m_scanToneDefault = true;
};

}  // namespace janus::qrcode
