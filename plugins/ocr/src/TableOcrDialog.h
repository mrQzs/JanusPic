#pragma once

#include "TableOcrClient.h"

#include <QDialog>
#include <QImage>

#include <functional>

namespace janus::base { class IConfigStore; }

class QCloseEvent;
class QLabel;
class QLineEdit;
class QPushButton;
class QTableWidget;

namespace janus::ocr {

// B4-T3: Opt-in online table recognition dialog with mandatory per-upload
// confirmation, editable preview grid, cancel/timeout handling, and CSV/TSV/Markdown export.
class TableOcrDialog final : public QDialog {
    Q_OBJECT
public:
    struct Options {
        janus::base::IConfigStore* config = nullptr;
        // Mandatory confirmation gate invoked before every single upload.
        // Receives (host, imageSize, pngBytes). Returning false aborts with 0 bytes sent.
        std::function<bool(const QString& host, const QSize& size, qint64 bytes)> confirmUpload;
        int timeoutMs = 30000;
    };

    explicit TableOcrDialog(const QImage& image,
                            janus::base::IConfigStore* config = nullptr,
                            QWidget* parent = nullptr);
    TableOcrDialog(const QImage& image, Options options, QWidget* parent = nullptr);
    ~TableOcrDialog() override;

    TableOcrData currentTable() const;

public slots:
    void reject() override;

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    void startRecognition();
    void applyTable(const TableOcrData& table);
    void exportWithDialog(TableExportFormat format);
    void updateControls();

    QImage           m_image;
    Options          m_options;
    TableOcrRequest* m_request = nullptr;

    QLineEdit*    m_endpointEdit = nullptr;
    QLineEdit*    m_tokenEdit = nullptr;
    QPushButton*  m_recognizeBtn = nullptr;
    QPushButton*  m_cancelBtn = nullptr;
    QLabel*       m_statusLabel = nullptr;
    QTableWidget* m_table = nullptr;
    QPushButton*  m_addRowBtn = nullptr;
    QPushButton*  m_addColBtn = nullptr;
    QPushButton*  m_copyMdBtn = nullptr;
    QPushButton*  m_exportCsvBtn = nullptr;
    QPushButton*  m_exportTsvBtn = nullptr;
    QPushButton*  m_exportMdBtn = nullptr;
};

}  // namespace janus::ocr
