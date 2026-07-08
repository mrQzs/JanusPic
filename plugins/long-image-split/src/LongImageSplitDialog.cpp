#include "LongImageSplitDialog.h"

#include "janus/core/QuickSaver.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFontMetrics>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPainter>
#include <QPaintEvent>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QVBoxLayout>

#include <algorithm>

namespace janus::longsplit {

// ── 预览控件 ──────────────────────────────────────────────────────────
SplitPreview::SplitPreview(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("lsPreview"));
    // 长图预览天然窄高:允许纵向拉伸,宽度按内容;不写死 px。
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void SplitPreview::setContent(const QImage& img, const QVector<SliceRange>& ranges) {
    m_img = img;
    m_ranges = ranges;
    update();
}

QSize SplitPreview::sizeHint() const {
    const QFontMetrics fm(font());
    return QSize(fm.averageCharWidth() * 20, fm.height() * 20);   // 随字号/DPI 缩放
}

QRect SplitPreview::fittedTarget(const QSize& img, const QRect& area) {
    if (img.width() <= 0 || img.height() <= 0 || area.width() <= 0 || area.height() <= 0)
        return QRect();
    // 浮点保比缩放,取限制维度;两维各钳到 ≥1(避免极端瘦高图整数缩放算成 0 宽 → 不显示)。
    const double s = std::min(double(area.width()) / img.width(),
                              double(area.height()) / img.height());
    const int w = std::max(1, int(img.width() * s + 0.5));
    const int h = std::max(1, int(img.height() * s + 0.5));
    QRect target(0, 0, w, h);
    target.moveCenter(area.center());
    return target;
}

void SplitPreview::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    const QRect area = rect().adjusted(1, 1, -1, -1);
    p.fillRect(rect(), palette().color(QPalette::Base));

    const QRect target = fittedTarget(m_img.size(), area);
    if (m_img.isNull() || m_img.height() <= 0 || target.isEmpty()) {
        p.setPen(palette().color(QPalette::PlaceholderText));
        p.drawText(rect(), Qt::AlignCenter, QStringLiteral("无预览"));
        return;
    }

    // 整幅贴合(保比,居中)。
    p.drawImage(target, m_img);
    p.setPen(palette().color(QPalette::Mid));
    p.drawRect(target);

    // 分割线:每个内部切点(除首片顶边)画一条横线,按缩放比映射到预览坐标。
    const double sy = double(target.height()) / m_img.height();
    QPen line(QColor(0xE0, 0x4A, 0x3A), 2);   // 高对比橙红,任意底图可见
    p.setPen(line);
    for (int i = 1; i < m_ranges.size(); ++i) {
        const int yImg = m_ranges[i].y;
        const int yv = target.top() + int(yImg * sy + 0.5);
        p.drawLine(target.left(), yv, target.right(), yv);
    }
}

// ── 对话框 ────────────────────────────────────────────────────────────
LongImageSplitDialog::LongImageSplitDialog(const QImage& source, const QString& baseName,
                                           QWidget* parent)
    : QDialog(parent), m_source(source), m_baseName(baseName) {
    setObjectName(QStringLiteral("longImageSplitDialog"));
    setWindowTitle(QStringLiteral("长图分割"));

    const QFontMetrics fm(font());
    resize(fm.averageCharWidth() * 68, fm.height() * 32);   // 参考尺寸,内部布局可拉伸自适应

    m_preview = new SplitPreview(this);

    m_strategy = new QComboBox(this);
    m_strategy->setObjectName(QStringLiteral("lsStrategy"));
    m_strategy->addItem(QStringLiteral("等分份数"), Equal);
    m_strategy->addItem(QStringLiteral("按高度上限"), MaxHeight);

    m_paramLabel = new QLabel(this);
    m_param = new QSpinBox(this);
    m_param->setObjectName(QStringLiteral("lsParam"));

    m_format = new QComboBox(this);
    m_format->setObjectName(QStringLiteral("lsFormat"));
    m_format->addItem(QStringLiteral("PNG(无损)"), QStringLiteral("png"));
    m_format->addItem(QStringLiteral("JPG"), QStringLiteral("jpg"));

    m_info = new QLabel(this);
    m_info->setObjectName(QStringLiteral("lsInfo"));

    m_export = new QPushButton(QStringLiteral("导出切片…"), this);
    m_export->setObjectName(QStringLiteral("lsExport"));
    m_export->setDefault(true);
    auto* closeBtn = new QPushButton(QStringLiteral("关闭"), this);

    // 右侧控制列(表单 + 提示 + 按钮),左侧预览占主拉伸。
    auto* form = new QFormLayout;
    form->addRow(QStringLiteral("切分方式"), m_strategy);
    form->addRow(m_paramLabel, m_param);
    form->addRow(QStringLiteral("导出格式"), m_format);

    auto* btnRow = new QHBoxLayout;
    btnRow->addWidget(closeBtn);
    btnRow->addStretch(1);
    btnRow->addWidget(m_export);

    auto* right = new QVBoxLayout;
    right->addLayout(form);
    right->addWidget(m_info);
    right->addStretch(1);
    right->addLayout(btnRow);

    auto* root = new QHBoxLayout(this);
    root->addWidget(m_preview, /*stretch*/ 3);
    root->addLayout(right, /*stretch*/ 2);

    connect(m_strategy, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] {
        reconfigureParamForStrategy();
        recompute();
    });
    connect(m_param, qOverload<int>(&QSpinBox::valueChanged), this, [this] { recompute(); });
    connect(m_export, &QPushButton::clicked, this, &LongImageSplitDialog::onExport);
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::reject);

    reconfigureParamForStrategy();
    recompute();
}

void LongImageSplitDialog::reconfigureParamForStrategy() {
    const int h = m_source.height();
    const QSignalBlocker block(m_param);   // 重设量程/默认值期间不触发 recompute
    if (m_strategy->currentData().toInt() == Equal) {
        m_paramLabel->setText(QStringLiteral("份数"));
        m_param->setSuffix(QString());
        m_param->setRange(2, std::max(2, h));          // 至少 2 份,至多每行 1 片
        m_param->setValue(std::min(3, std::max(2, h)));
    } else {
        m_paramLabel->setText(QStringLiteral("每片高度"));
        m_param->setSuffix(QStringLiteral(" px"));
        const int lo = std::max(1, std::min(10, h));    // 极短图也能设
        m_param->setRange(lo, std::max(lo, h));
        m_param->setValue(std::min(std::max(lo, 1000), std::max(lo, h)));
    }
}

void LongImageSplitDialog::recompute() {
    const int h = m_source.height();
    if (m_source.isNull() || h <= 0) {
        m_ranges.clear();
        m_info->setText(QStringLiteral("未打开图片"));
        m_export->setEnabled(false);
        m_preview->setContent(m_source, m_ranges);
        return;
    }
    m_ranges = (m_strategy->currentData().toInt() == Equal)
                   ? equalSlices(h, m_param->value())
                   : maxHeightSlices(h, m_param->value());
    m_preview->setContent(m_source, m_ranges);
    m_info->setText(QStringLiteral("将切为 %1 片（原高 %2 px）").arg(m_ranges.size()).arg(h));
    m_export->setEnabled(!m_ranges.isEmpty());
}

QString LongImageSplitDialog::currentSuffix() const {
    return m_format->currentData().toString();
}

QStringList LongImageSplitDialog::exportTo(const QString& dir) {
    QStringList out;
    if (m_source.isNull() || m_ranges.isEmpty() || dir.isEmpty()) return out;
    const QString suffix = currentSuffix();
    const QString base = m_baseName.isEmpty() ? QStringLiteral("长图") : m_baseName;
    const int n = int(m_ranges.size());
    const int pad = QString::number(n).size();   // 补零宽度随片数
    const bool flattenAlpha = (suffix == QStringLiteral("jpg"));
    for (int i = 0; i < n; ++i) {
        QImage part = sliceImage(m_source, m_ranges[i]);
        if (part.isNull()) continue;             // 单片失败跳过,不中断其余
        // JPG 不支持 alpha:带透明的切片先合成白底,否则透明区被编码器隐式当黑(Codex 复核 中)。
        if (flattenAlpha && part.hasAlphaChannel()) {
            QImage flat(part.size(), QImage::Format_RGB32);
            flat.fill(Qt::white);
            QPainter pr(&flat);
            pr.drawImage(0, 0, part);
            pr.end();
            part = flat;
        }
        const QString name =
            QStringLiteral("%1_%2").arg(base).arg(i + 1, pad, 10, QLatin1Char('0'));
        const QString path = janus::core::QuickSaver::save(part, dir, name, suffix);
        if (!path.isEmpty()) out << path;
    }
    return out;
}

void LongImageSplitDialog::onExport() {
    if (m_ranges.isEmpty()) return;
    const QString dir = QFileDialog::getExistingDirectory(
        this, QStringLiteral("选择导出目录"));
    if (dir.isEmpty()) return;
    const QStringList written = exportTo(dir);
    if (written.isEmpty())
        QMessageBox::warning(this, QStringLiteral("长图分割"),
                             QStringLiteral("未能导出任何切片。"));
    else
        QMessageBox::information(
            this, QStringLiteral("长图分割"),
            QStringLiteral("已导出 %1 片到：\n%2").arg(written.size()).arg(dir));
}

}  // namespace janus::longsplit
