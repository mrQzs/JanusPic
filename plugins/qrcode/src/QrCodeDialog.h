#pragma once

#include "QrCodeEngine.h"

#include <QDialog>
#include <QFutureWatcher>
#include <QImage>
#include <QThreadPool>

class QCloseEvent;
class QComboBox;
class QLabel;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;
class QTabWidget;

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

private:
    QWidget* buildRecognizePage();
    QWidget* buildGeneratePage();
    void startRecognition();
    void applyDecoded(const DecodeResult& result);
    void selectDecoded(int row);
    void updateUrlAction();
    void generateCode();
    void saveGenerated();

    QImage                       m_source;
    QImage                       m_generated;
    QVector<DecodedCode>         m_codes;
    QTabWidget*                  m_tabs = nullptr;
    QLabel*                      m_scanStatus = nullptr;
    QListWidget*                 m_results = nullptr;
    QPlainTextEdit*              m_decodedText = nullptr;
    QPushButton*                 m_scan = nullptr;
    QPushButton*                 m_copyResult = nullptr;
    QPushButton*                 m_openUrl = nullptr;
    QPlainTextEdit*              m_input = nullptr;
    QComboBox*                   m_correction = nullptr;
    QSpinBox*                    m_size = nullptr;
    QLabel*                      m_preview = nullptr;
    QLabel*                      m_generateStatus = nullptr;
    QPushButton*                 m_copyImage = nullptr;
    QPushButton*                 m_saveImage = nullptr;
    QThreadPool                  m_pool;
    QFutureWatcher<DecodeResult> m_watcher;
    bool                         m_rescanPending = false;
};

}  // namespace janus::qrcode
