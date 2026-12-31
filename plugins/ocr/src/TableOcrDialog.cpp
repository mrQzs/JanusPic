#include "TableOcrDialog.h"

#include "janus/base/ConfigStore.h"

#include <QApplication>
#include <QBuffer>
#include <QClipboard>
#include <QCloseEvent>
#include <QCoreApplication>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

#include <utility>

namespace janus::ocr {

namespace {
constexpr auto   kEndpointConfigKey = "ocr/table/endpointUrl";
constexpr int    kMaxUploadSide = 8192;
constexpr qint64 kMaxUploadPixels = 16LL * 1024 * 1024;
constexpr qint64 kMaxUploadPngBytes = 12LL * 1024 * 1024;
}  // namespace

TableOcrDialog::TableOcrDialog(const QImage& image,
                               janus::base::IConfigStore* config,
                               QWidget* parent)
    : TableOcrDialog(image, Options{config, {}, 30000}, parent) {}

TableOcrDialog::TableOcrDialog(const QImage& image, Options options, QWidget* parent)
    : QDialog(parent),
      m_image(image),
      m_options(std::move(options)),
      m_request(new TableOcrRequest(this)) {
    setObjectName(QStringLiteral("tableOcrDialog"));
    setWindowTitle(qtTrId("表格识别（联网）"));
    setWindowFlag(Qt::WindowMaximizeButtonHint, true);
    setSizeGripEnabled(true);
    const int fh = fontMetrics().height();
    resize(fh * 56, fh * 34);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(qRound(fh * 1.0), qRound(fh * 0.9), qRound(fh * 1.0), qRound(fh * 0.9));
    root->setSpacing(qRound(fh * 0.6));

    // ---- Endpoint & auth config row ----
    auto* cfgRow = new QHBoxLayout;
    cfgRow->setSpacing(6);

    auto* urlLbl = new QLabel(qtTrId("服务地址"), this);
    cfgRow->addWidget(urlLbl);
    m_endpointEdit = new QLineEdit(this);
    m_endpointEdit->setObjectName(QStringLiteral("tableOcrEndpoint"));
    m_endpointEdit->setPlaceholderText(QStringLiteral("https://example.com/api/table-ocr"));
    m_endpointEdit->setAccessibleName(qtTrId("表格识别服务地址"));
    cfgRow->addWidget(m_endpointEdit, 2);

    auto* tokLbl = new QLabel(qtTrId("令牌"), this);
    cfgRow->addWidget(tokLbl);
    m_tokenEdit = new QLineEdit(this);
    m_tokenEdit->setObjectName(QStringLiteral("tableOcrToken"));
    m_tokenEdit->setEchoMode(QLineEdit::PasswordEchoOnEdit);
    m_tokenEdit->setPlaceholderText(qtTrId("可选 Bearer 令牌"));
    m_tokenEdit->setAccessibleName(qtTrId("访问令牌"));
    cfgRow->addWidget(m_tokenEdit, 1);

    m_recognizeBtn = new QPushButton(qtTrId("上传并识别…"), this);
    m_recognizeBtn->setObjectName(QStringLiteral("tableOcrRecognize"));
    m_recognizeBtn->setProperty("janusPrimary", true);
    m_recognizeBtn->setAutoDefault(false);
    cfgRow->addWidget(m_recognizeBtn);

    m_cancelBtn = new QPushButton(qtTrId("取消请求"), this);
    m_cancelBtn->setObjectName(QStringLiteral("tableOcrCancel"));
    m_cancelBtn->setAutoDefault(false);
    m_cancelBtn->hide();
    cfgRow->addWidget(m_cancelBtn);
    root->addLayout(cfgRow);

    if (m_options.config) {
        m_endpointEdit->setText(
            m_options.config->get(QString::fromLatin1(kEndpointConfigKey), QString()).toString());
    }

    // ---- Privacy & status notice ----
    m_statusLabel = new QLabel(
        qtTrId("默认不联网；点击「上传并识别」并逐次确认后，才会将当前图片发送至您配置的服务地址。"),
        this);
    m_statusLabel->setObjectName(QStringLiteral("tableOcrStatus"));
    m_statusLabel->setWordWrap(true);
    root->addWidget(m_statusLabel);

    // ---- Editable table grid ----
    m_table = new QTableWidget(0, 0, this);
    m_table->setObjectName(QStringLiteral("tableOcrGrid"));
    m_table->setAccessibleName(qtTrId("可编辑识别表格"));
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    m_table->horizontalHeader()->setStretchLastSection(true);
    root->addWidget(m_table, 1);

    // ---- Edit & Export footer ----
    auto* footer = new QHBoxLayout;
    footer->setSpacing(6);

    m_addRowBtn = new QPushButton(qtTrId("添加行"), this);
    m_addRowBtn->setObjectName(QStringLiteral("tableOcrAddRow"));
    m_addRowBtn->setAutoDefault(false);
    footer->addWidget(m_addRowBtn);

    m_addColBtn = new QPushButton(qtTrId("添加列"), this);
    m_addColBtn->setObjectName(QStringLiteral("tableOcrAddCol"));
    m_addColBtn->setAutoDefault(false);
    footer->addWidget(m_addColBtn);

    footer->addStretch(1);

    m_copyMdBtn = new QPushButton(qtTrId("复制 Markdown"), this);
    m_copyMdBtn->setObjectName(QStringLiteral("tableOcrCopyMd"));
    m_copyMdBtn->setAutoDefault(false);
    footer->addWidget(m_copyMdBtn);

    m_exportCsvBtn = new QPushButton(qtTrId("导出 CSV…"), this);
    m_exportCsvBtn->setObjectName(QStringLiteral("tableOcrExportCsv"));
    m_exportCsvBtn->setAutoDefault(false);
    footer->addWidget(m_exportCsvBtn);

    m_exportTsvBtn = new QPushButton(qtTrId("导出 TSV…"), this);
    m_exportTsvBtn->setObjectName(QStringLiteral("tableOcrExportTsv"));
    m_exportTsvBtn->setAutoDefault(false);
    footer->addWidget(m_exportTsvBtn);

    m_exportMdBtn = new QPushButton(qtTrId("导出 Markdown…"), this);
    m_exportMdBtn->setObjectName(QStringLiteral("tableOcrExportMd"));
    m_exportMdBtn->setProperty("janusPrimary", true);
    m_exportMdBtn->setAutoDefault(false);
    footer->addWidget(m_exportMdBtn);
    root->addLayout(footer);

    connect(m_recognizeBtn, &QPushButton::clicked, this, &TableOcrDialog::startRecognition);
    connect(m_cancelBtn, &QPushButton::clicked, this, [this] {
        if (m_request) m_request->cancel();
    });
    connect(m_addRowBtn, &QPushButton::clicked, this, [this] {
        if (m_table->columnCount() == 0) m_table->setColumnCount(1);
        m_table->insertRow(m_table->rowCount());
        updateControls();
    });
    connect(m_addColBtn, &QPushButton::clicked, this, [this] {
        if (m_table->rowCount() == 0) m_table->setRowCount(1);
        m_table->insertColumn(m_table->columnCount());
        updateControls();
    });
    connect(m_copyMdBtn, &QPushButton::clicked, this, [this] {
        const TableOcrData tableData = currentTable();
        if (!tableData.isEmpty()) {
            QApplication::clipboard()->setText(tableData.toMarkdown());
            m_statusLabel->setText(qtTrId("已复制 Markdown 表格到剪贴板。"));
        }
    });
    connect(m_exportCsvBtn, &QPushButton::clicked, this, [this] {
        exportWithDialog(TableExportFormat::Csv);
    });
    connect(m_exportTsvBtn, &QPushButton::clicked, this, [this] {
        exportWithDialog(TableExportFormat::Tsv);
    });
    connect(m_exportMdBtn, &QPushButton::clicked, this, [this] {
        exportWithDialog(TableExportFormat::Markdown);
    });

    connect(m_request, &TableOcrRequest::finished, this, [this](const TableOcrResult& res) {
        if (res.cancelled) {
            m_statusLabel->setText(qtTrId("已取消联网表格识别请求。"));
        } else if (!res.ok()) {
            m_statusLabel->setText(res.error);
        } else {
            applyTable(res.table);
            m_statusLabel->setText(
                qtTrId("识别完成：%1 行 × %2 列。可直接双击单元格修改后导出。")
                    .arg(res.table.rowCount())
                    .arg(res.table.columnCount()));
        }
        updateControls();
    });

    updateControls();
}

TableOcrDialog::~TableOcrDialog() {
    if (m_request) {
        m_request->disconnect(this);
        m_request->cancel();
    }
}

void TableOcrDialog::closeEvent(QCloseEvent* event) {
    if (m_request && m_request->isRunning()) m_request->cancel();
    QDialog::closeEvent(event);
}

void TableOcrDialog::reject() {
    if (m_request && m_request->isRunning()) m_request->cancel();
    QDialog::reject();
}

TableOcrData TableOcrDialog::currentTable() const {
    TableOcrData tableData;
    const int rows = m_table->rowCount();
    const int cols = m_table->columnCount();
    if (rows <= 0 || cols <= 0) return tableData;
    tableData.rows.reserve(rows);
    for (int r = 0; r < rows; ++r) {
        QStringList line;
        line.reserve(cols);
        for (int c = 0; c < cols; ++c) {
            const QTableWidgetItem* it = m_table->item(r, c);
            line.push_back(it ? it->text() : QString());
        }
        tableData.rows.push_back(std::move(line));
    }
    return tableData;
}

void TableOcrDialog::startRecognition() {
    if (m_request->isRunning()) return;
    if (m_image.isNull()) {
        m_statusLabel->setText(qtTrId("没有可识别的图片。"));
        return;
    }
    if (m_image.width() > kMaxUploadSide || m_image.height() > kMaxUploadSide
        || qint64(m_image.width()) * m_image.height() > kMaxUploadPixels) {
        m_statusLabel->setText(qtTrId("图片尺寸超出在线表格识别限制（最大 8192 px / 1600 万像素）。"));
        return;
    }

    QUrl endpoint;
    QString err;
    if (!validateTableOcrEndpoint(m_endpointEdit->text(), &endpoint, &err)) {
        m_statusLabel->setText(err);
        return;
    }
    const QString token = m_tokenEdit->text();
    if (!validateTableOcrToken(token, &err)) {
        m_statusLabel->setText(err);
        return;
    }

    QByteArray pngBytes;
    {
        QBuffer buf(&pngBytes);
        buf.open(QIODevice::WriteOnly);
        if (!m_image.save(&buf, "PNG") || pngBytes.isEmpty()) {
            m_statusLabel->setText(qtTrId("无法编码待上传的图片。"));
            return;
        }
    }
    if (pngBytes.size() > kMaxUploadPngBytes) {
        m_statusLabel->setText(qtTrId("编码后的图片体积超过上传上限（12 MB）。"));
        return;
    }

    // Mandatory per-upload confirmation: never send image bytes without explicit user consent.
    QPointer<TableOcrDialog> self(this);
    bool confirmed = false;
    const QString targetHost = endpoint.host() + (endpoint.port() > 0
                                                      ? QStringLiteral(":%1").arg(endpoint.port())
                                                      : QString());
    if (m_options.confirmUpload) {
        // Copy callable onto the stack so destroying this dialog inside the callback stays defined.
        const auto confirmFn = m_options.confirmUpload;
        confirmed = confirmFn(targetHost, m_image.size(), pngBytes.size());
    } else {
        const QString prompt = qtTrId(
            "即将把当前图片（%1 × %2，%3）上传至外部服务：%4。")
            .arg(m_image.width())
            .arg(m_image.height())
            .arg(QLocale().formattedDataSize(pngBytes.size()))
            .arg(targetHost)
            + QStringLiteral("\n\n")
            + qtTrId("图片内容将离开本机。确认上传并开始表格识别？");
        const auto ans = QMessageBox::question(
            this, qtTrId("确认上传图片进行表格识别"), prompt,
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        confirmed = (ans == QMessageBox::Yes);
    }

    if (!self || m_request->isRunning()) return;

    if (!confirmed) {
        m_statusLabel->setText(qtTrId("已取消上传，未发送任何图片数据。"));
        return;
    }

    // Persist endpoint URL only after explicit confirmation; never write Bearer token to plaintext INI.
    if (m_options.config) {
        m_options.config->set(QString::fromLatin1(kEndpointConfigKey), m_endpointEdit->text().trimmed());
    }

    m_statusLabel->setText(qtTrId("正在上传并识别表格（%1）…").arg(targetHost));
    m_request->start(endpoint, token, pngBytes, m_image.size(), m_options.timeoutMs);
    updateControls();
}

void TableOcrDialog::applyTable(const TableOcrData& table) {
    m_table->clear();
    const int rows = table.rowCount();
    const int cols = table.columnCount();
    m_table->setRowCount(rows);
    m_table->setColumnCount(cols);
    for (int r = 0; r < rows; ++r) {
        for (int c = 0; c < cols; ++c) {
            const QString val = c < table.rows.at(r).size() ? table.rows.at(r).at(c) : QString();
            m_table->setItem(r, c, new QTableWidgetItem(val));
        }
    }
    m_table->resizeColumnsToContents();
}

void TableOcrDialog::exportWithDialog(TableExportFormat format) {
    const TableOcrData tableData = currentTable();
    if (tableData.isEmpty()) return;

    QString defaultName;
    QString filter;
    switch (format) {
    case TableExportFormat::Csv:
        defaultName = QStringLiteral("table.csv");
        filter = qtTrId("CSV 表格 (*.csv)");
        break;
    case TableExportFormat::Tsv:
        defaultName = QStringLiteral("table.tsv");
        filter = qtTrId("TSV 表格 (*.tsv)");
        break;
    case TableExportFormat::Markdown:
        defaultName = QStringLiteral("table.md");
        filter = qtTrId("Markdown 文件 (*.md)");
        break;
    }

    const QString path = QFileDialog::getSaveFileName(this, qtTrId("导出识别表格"), defaultName, filter);
    if (path.isEmpty()) return;

    QString err;
    if (!exportTableToFile(path, format, tableData, &err)) {
        QMessageBox::warning(this, qtTrId("导出识别表格"), err);
        return;
    }
    m_statusLabel->setText(qtTrId("已导出表格：%1").arg(path));
}

void TableOcrDialog::updateControls() {
    const bool busy = m_request && m_request->isRunning();
    const bool hasRows = m_table && m_table->rowCount() > 0 && m_table->columnCount() > 0;
    m_endpointEdit->setEnabled(!busy);
    m_tokenEdit->setEnabled(!busy);
    m_recognizeBtn->setEnabled(!busy && !m_image.isNull());
    m_cancelBtn->setVisible(busy);
    m_cancelBtn->setEnabled(busy);
    m_addRowBtn->setEnabled(!busy);
    m_addColBtn->setEnabled(!busy);
    m_copyMdBtn->setEnabled(!busy && hasRows);
    m_exportCsvBtn->setEnabled(!busy && hasRows);
    m_exportTsvBtn->setEnabled(!busy && hasRows);
    m_exportMdBtn->setEnabled(!busy && hasRows);
}

}  // namespace janus::ocr
