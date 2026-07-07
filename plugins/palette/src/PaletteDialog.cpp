#include "PaletteDialog.h"

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>

namespace {
constexpr int kDefaultK = 8;
}

PaletteDialog::PaletteDialog(const QImage& source, QWidget* parent)
    : QDialog(parent), m_source(source) {
    setObjectName(QStringLiteral("paletteDialog"));
    setWindowTitle(QStringLiteral("调色板提取"));

    const int u = fontMetrics().height();   // 度量派生间距,适配 DPI
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(u, u, u, u);
    root->setSpacing(u / 2);

    // 顶部:主色数选择。
    auto* top = new QHBoxLayout;
    top->addWidget(new QLabel(QStringLiteral("主色数"), this));
    m_kCombo = new QComboBox(this);
    m_kCombo->setObjectName(QStringLiteral("palK"));
    m_kCombo->addItem(QStringLiteral("5"), 5);
    m_kCombo->addItem(QStringLiteral("8"), 8);
    m_kCombo->addItem(QStringLiteral("12"), 12);
    m_kCombo->setCurrentIndex(1);   // 默认 8
    top->addWidget(m_kCombo);
    top->addStretch(1);
    root->addLayout(top);

    // 中部:色块容器。
    m_swatchHost = new QWidget(this);
    m_swatchHost->setObjectName(QStringLiteral("palSwatches"));
    m_swatchLayout = new QVBoxLayout(m_swatchHost);
    m_swatchLayout->setContentsMargins(0, 0, 0, 0);
    m_swatchLayout->setSpacing(u / 4);
    root->addWidget(m_swatchHost, 1);

    // 底部:复制全部 / 导出色卡 / 关闭。
    auto* buttons = new QDialogButtonBox(this);
    auto* copyAllBtn = buttons->addButton(QStringLiteral("复制全部 HEX"),
                                          QDialogButtonBox::ActionRole);
    copyAllBtn->setObjectName(QStringLiteral("palCopyAll"));
    auto* exportBtn = buttons->addButton(QStringLiteral("导出色卡…"),
                                         QDialogButtonBox::ActionRole);
    exportBtn->setObjectName(QStringLiteral("palExport"));
    auto* closeBtn = buttons->addButton(QDialogButtonBox::Close);
    closeBtn->setObjectName(QStringLiteral("palClose"));
    root->addWidget(buttons);

    connect(copyAllBtn, &QPushButton::clicked, this, &PaletteDialog::copyAll);
    connect(exportBtn,  &QPushButton::clicked, this, &PaletteDialog::exportCard);
    connect(closeBtn,   &QPushButton::clicked, this, &QDialog::close);
    connect(m_kCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, [this](int) { rebuild(); });

    resize(u * 22, u * 24);
    rebuild();
}

QString PaletteDialog::hexOf(const QColor& c) {
    return c.name(QColor::HexRgb).toUpper();
}

void PaletteDialog::rebuild() {
    const int k = m_kCombo ? m_kCombo->currentData().toInt() : kDefaultK;
    m_swatches = palette::extract(m_source, k);

    // 清空旧色块。同步 delete(rebuild 由 k 下拉触发,非色块信号回调期,即删安全):
    // deleteLater 会让旧色块滞留到事件循环,与新色块并存造成瞬时重复。
    QLayoutItem* item = nullptr;
    while ((item = m_swatchLayout->takeAt(0)) != nullptr) {
        delete item->widget();
        delete item;
    }

    const int tileH = fontMetrics().height() * 2;
    for (const palette::Swatch& s : m_swatches) {
        const QString hex = hexOf(s.color);
        // 色块=可点按钮:底色为主色,文字取对比色,点按复制 HEX。
        auto* tile = new QPushButton(m_swatchHost);
        tile->setObjectName(QStringLiteral("palSwatch"));
        tile->setMinimumHeight(tileH);
        tile->setCursor(Qt::PointingHandCursor);
        tile->setToolTip(QStringLiteral("点击复制 %1").arg(hex));
        tile->setText(QStringLiteral("%1    %2%")
                          .arg(hex).arg(qRound(s.proportion * 100.0)));
        const double lum = 0.299 * s.color.red() + 0.587 * s.color.green()
                         + 0.114 * s.color.blue();
        const QString fg = lum > 140.0 ? QStringLiteral("#000") : QStringLiteral("#fff");
        tile->setStyleSheet(QStringLiteral(
            "QPushButton{background:%1;color:%2;border:none;border-radius:4px;"
            "text-align:left;padding-left:10px;font-weight:600;}")
                                .arg(hex, fg));
        connect(tile, &QPushButton::clicked, this, [hex]() {
            QApplication::clipboard()->setText(hex);
        });
        m_swatchLayout->addWidget(tile);
    }
    m_swatchLayout->addStretch(1);
}

void PaletteDialog::copyAll() {
    QStringList lines;
    lines.reserve(m_swatches.size());
    for (const palette::Swatch& s : m_swatches) lines << hexOf(s.color);
    QApplication::clipboard()->setText(lines.join(QLatin1Char('\n')));
}

void PaletteDialog::exportCard() {
    if (m_swatches.isEmpty()) return;
    const QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("导出色卡"),
        QStringLiteral("palette.png"), QStringLiteral("PNG 图片 (*.png)"));
    if (path.isEmpty()) return;
    const QImage card = palette::renderCard(m_swatches, 800);
    // 失败(空图/不可写路径/权限)给反馈,避免用户以为已导出(Codex 复核低 2)。
    if (card.isNull() || !card.save(path, "PNG"))
        QMessageBox::warning(this, QStringLiteral("导出色卡"),
                             QStringLiteral("保存失败:%1").arg(path));
}
