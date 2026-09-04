#pragma once

#include "OcrEngine.h"

#include <QDialog>
#include <QFutureWatcher>
#include <QImage>
#include <QThreadPool>

class QComboBox;
class QCloseEvent;
class QLabel;
class QPlainTextEdit;
class QPushButton;

namespace janus::ocr {

class OcrDialog final : public QDialog {
    Q_OBJECT
public:
    explicit OcrDialog(const QImage& image, QWidget* parent = nullptr);
    ~OcrDialog() override;

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    void startRecognition();
    void applyResult(const OcrResult& result);
    void saveText();

    QImage                    m_image;
    QComboBox*                m_language = nullptr;
    QLabel*                   m_status = nullptr;
    QPlainTextEdit*           m_text = nullptr;
    QPushButton*              m_recognize = nullptr;
    QPushButton*              m_copy = nullptr;
    QPushButton*              m_save = nullptr;
    QThreadPool               m_pool;
    QFutureWatcher<OcrResult> m_watcher;
};

}  // namespace janus::ocr
