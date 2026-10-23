#include <QCoreApplication>
#include "LongImageSplitDialog.h"
#include "janus/core/QuickSaver.h"
#include "janus/core/ThemeTokens.h"
#include "janus/ui/EditToolKit.h"
#include "janus/ui/IconRepository.h"
#include "janus/ui/JanusSlider.h"
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QImageWriter>
#include <QLabel>
#include <QMessageBox>
#include <QPainter>
#include <QPaintEvent>
#include <QPushButton>
#include <QSignalBlocker>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>

namespace janus::longsplit {

namespace {
constexpr int kMaxEqualParts = 50;     // 等分份数滑杆上限(再多就该按高度切了)
constexpr int kMaxShownPieces = 8;     // 预览里最多画几片,其余写「+N」

QFont monoFont(const QFont& base, int px) {
    QFont f = base;
    f.setFamilies({QStringLiteral("JetBrains Mono"), QStringLiteral("Cascadia Mono"),
                   QStringLiteral("Consolas"), QStringLiteral("Microsoft YaHei UI")});
    f.setPixelSize(px);
    return f;
}
}  // namespace

// ── 预览控件 ──────────────────────────────────────────────────────────
SplitPreview::SplitPreview(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("lsPreview"));
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void SplitPreview::setContent(const QImage& img, const QVector<SliceRange>& ranges,
                              const QStringList& names) {
    if (img.cacheKey() != m_img.cacheKey()) { m_scaled = {}; m_pieceScaled = {}; }
    m_img = img;
    m_ranges = ranges;
    m_names = names;
    update();
}

QSize SplitPreview::sizeHint() const {
    const QFontMetrics fm(font());
    return QSize(fm.averageCharWidth() * 60, fm.height() * 30);   // 随字号/DPI 缩放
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
    p.setRenderHint(QPainter::Antialiasing, true);
    const bool dark = palette().color(QPalette::Window).lightness() < 128;
    const QColor text = palette().color(QPalette::WindowText);
    QColor muted = text;
    muted.setAlpha(170);
    const QColor cut = dark ? QColor(0xFF, 0x7A, 0x5C) : QColor(0xC0, 0x39, 0x1B);
    const QRect area = rect().adjusted(24, 24, -24, -24);
    if (m_img.isNull() || m_img.height() <= 0 || area.width() < 40 || area.height() < 60) {
        p.setPen(muted);
        p.drawText(rect(), Qt::AlignCenter, qtTrId("无预览"));
        return;
    }
    const QFont small = monoFont(font(), 10);
    const QFont caption = monoFont(font(), 11);
    const QFontMetrics cfm(caption);

    // 左:原图细条(高度贴满,宽度至多 160)。
    const int stripMaxH = area.height() - cfm.height() - 8;
    QRect strip = fittedTarget(m_img.size(), QRect(area.left(), area.top(), 160, stripMaxH));
    strip.moveTopLeft(QPoint(area.left(), area.top()));
    const qreal dpr = devicePixelRatioF();
    const QSize px = (QSizeF(strip.size()) * dpr).toSize();
    if (m_scaled.isNull() || m_scaledFor != px) {
        m_scaled = QPixmap::fromImage(m_img.scaled(px, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
        m_scaled.setDevicePixelRatio(dpr);
        m_scaledFor = px;
    }
    p.fillRect(strip.translated(0, 2).adjusted(-1, 0, 1, 2), QColor(0, 0, 0, 40));
    p.drawPixmap(strip.topLeft(), m_scaled);
    const double sy = double(strip.height()) / m_img.height();
    p.setFont(small);
    const QFontMetrics sfm(small);
    for (int i = 1; i < m_ranges.size(); ++i) {
        const int yv = strip.top() + int(m_ranges[i].y * sy + 0.5);
        p.fillRect(QRect(strip.left() - 10, yv - 1, strip.width() + 20, 2), cut);
        p.setPen(cut);
        p.drawText(QPoint(strip.right() + 14, yv + sfm.ascent() / 2 - 1),
                   QStringLiteral("%1 px").arg(m_ranges[i].y));
    }
    p.setFont(caption);
    p.setPen(muted);
    const QString origin = qtTrId("原图 %1 px").arg(m_img.height());
    p.drawText(QRect(strip.left() - 40, strip.bottom() + 6, strip.width() + 80, cfm.height()),
               Qt::AlignHCenter | Qt::AlignTop, origin);

    // 右:各片缩略,同一缩放比、底边对齐名称。
    const int n = int(m_ranges.size());
    if (n == 0) return;
    const int shown = n > kMaxShownPieces ? kMaxShownPieces - 1 : n;
    const QRect pieces(strip.right() + 120, area.top(), area.right() - strip.right() - 120, area.height());
    if (pieces.width() < 60) return;
    const int labelH = cfm.height() * 2 + 6;
    int tallest = 1;
    for (int i = 0; i < shown; ++i) tallest = std::max(tallest, m_ranges[i].h);
    const int gap = 22;
    const double byH = double(pieces.height() - labelH) / tallest;
    const double byW = double(pieces.width() - gap * (shown - 1) - (n > shown ? 60 : 0))
                       / (double(m_img.width()) * shown);
    const double s = std::max(0.001, std::min({byH, byW, 1.0}));
    const int pw = std::max(8, int(m_img.width() * s));
    const QSize piecePx = (QSizeF(pw, m_img.height() * s) * dpr).toSize();
    if (m_pieceScaled.isNull() || m_pieceFor != piecePx) {
        m_pieceScaled = QPixmap::fromImage(m_img.scaled(piecePx, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
        m_pieceScaled.setDevicePixelRatio(dpr);
        m_pieceFor = piecePx;
    }
    int x = pieces.left();
    for (int i = 0; i < shown; ++i) {
        const SliceRange& r = m_ranges[i];
        const QRect target(x, pieces.top(), pw, std::max(2, int(r.h * s + 0.5)));
        // 各片从按「片缩放比」缩好的一张图里切(缓存,改参 / 重绘不再缩原图);细条太窄,放大会糊。
        const QRectF from(0, r.y * s * dpr, m_pieceScaled.width(), std::max(1.0, r.h * s * dpr));
        p.fillRect(target.translated(0, 2).adjusted(-1, 0, 1, 2), QColor(0, 0, 0, 40));
        p.drawPixmap(QRectF(target), m_pieceScaled, from);
        // 序号角标
        const QString badge = QString::number(i + 1);
        const QRect badgeRect(target.left() + 6, target.top() + 6, sfm.horizontalAdvance(badge) + 10,
                              sfm.height() + 2);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(18, 20, 23, 204));
        p.drawRoundedRect(badgeRect, 3, 3);
        p.setFont(small);
        p.setPen(QColor(0xF2, 0xF2, 0xF4));
        p.drawText(badgeRect, Qt::AlignCenter, badge);
        // 名称 / 尺寸
        const int labelW = std::max(pw, 120);
        const QRect nameRect(target.center().x() - labelW / 2, target.bottom() + 6, labelW, cfm.height());
        p.setFont(caption);
        p.setPen(text);
        const QString name = i < m_names.size() ? m_names[i] : QString();
        p.drawText(nameRect, Qt::AlignHCenter | Qt::AlignTop, cfm.elidedText(name, Qt::ElideMiddle, labelW));
        p.setFont(small);
        p.setPen(muted);
        p.drawText(nameRect.translated(0, cfm.height() + 2), Qt::AlignHCenter | Qt::AlignTop,
                   QStringLiteral("%1 × %2").arg(m_img.width()).arg(r.h));
        x += std::max(pw, 120) + gap;
    }
    if (n > shown) {
        p.setFont(caption);
        p.setPen(muted);
        p.drawText(QRect(x, pieces.top(), 80, int(tallest * s)), Qt::AlignLeft | Qt::AlignVCenter,
                   qtTrId("+%1 片").arg(n - shown));
    }
}

// ── 对话框 ────────────────────────────────────────────────────────────
LongImageSplitDialog::LongImageSplitDialog(const QImage& source, const QString& baseName,
                                           QWidget* parent)
    : QDialog(parent), m_source(source), m_baseName(baseName) {
    setObjectName(QStringLiteral("longImageSplitDialog"));
    setWindowTitle(qtTrId("长图分割"));
    janus::ui::fitDialogToScreen(this, QSize(1180, 760), QSize(900, 600));

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    auto* body = new QHBoxLayout;
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(0);
    root->addLayout(body, 1);

    // ---- 预览 ----
    auto* stage = new QFrame(this);
    stage->setObjectName(QStringLiteral("editStage"));
    auto* stageLay = new QVBoxLayout(stage);
    stageLay->setContentsMargins(16, 18, 16, 16);
    stageLay->setSpacing(0);
    m_done = new QFrame(stage);
    m_done->setObjectName(QStringLiteral("lsDone"));
    m_done->setProperty("janusStageBanner", true);
    {
        auto* row = new QHBoxLayout(m_done);
        row->setContentsMargins(14, 8, 10, 8);
        row->setSpacing(10);
        auto* icon = new QLabel(m_done);
        const bool dark = palette().color(QPalette::Window).lightness() < 128;
        icon->setPixmap(janus::ui::IconRepository::pixmap(
            QStringLiteral("check"),
            janus::core::tokenColor(janus::plugin::ThemeToken::Success,
                                    dark ? janus::plugin::ThemeMode::Dark : janus::plugin::ThemeMode::Light),
            16));
        m_doneText = new QLabel(m_done);
        m_doneText->setTextFormat(Qt::RichText);
        auto* open = new QPushButton(qtTrId("打开文件夹"), m_done);
        open->setObjectName(QStringLiteral("lsOpenFolder"));
        open->setProperty("janusToolFlat", QStringLiteral("accent"));
        open->setAutoDefault(false);
        connect(open, &QPushButton::clicked, this, [this] {
            if (!m_lastDir.isEmpty()) QDesktopServices::openUrl(QUrl::fromLocalFile(m_lastDir));
        });
        row->addWidget(icon);
        row->addWidget(m_doneText);
        row->addWidget(open);
    }
    m_done->hide();
    stageLay->addWidget(m_done, 0, Qt::AlignHCenter);
    m_preview = new SplitPreview(stage);
    stageLay->addWidget(m_preview, 1);
    body->addWidget(stage, 1);

    // ---- 参数 ----
    auto* panel = new janus::ui::EditPanel(this);
    panel->setFixedWidth(340);
    body->addWidget(panel);

    auto* modeSec = new janus::ui::EditSection(qtTrId("分割方式"), panel);
    m_strategy = new janus::ui::EditSegment({qtTrId("等分份数"), qtTrId("按高度上限")},
                                            {QStringLiteral("lsStrategyEqual"), QStringLiteral("lsStrategyHeight")},
                                            modeSec);
    m_strategy->setObjectName(QStringLiteral("lsStrategy"));
    modeSec->addRow(QString(), m_strategy);
    auto* paramLay = new QHBoxLayout;
    paramLay->setContentsMargins(0, 0, 0, 0);
    m_param = new janus::ui::JanusSlider(Qt::Horizontal, modeSec);
    m_param->setObjectName(QStringLiteral("lsParam"));
    m_paramValue = new QLabel(modeSec);
    m_paramValue->setObjectName(QStringLiteral("lsParamValue"));
    m_paramValue->setMinimumWidth(64);
    m_paramValue->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    paramLay->addWidget(m_param, 1);
    paramLay->addWidget(m_paramValue);
    QWidget* paramRow = modeSec->addRow(qtTrId("份数"), paramLay);
    m_paramLabel = paramRow->findChild<QLabel*>(QStringLiteral("editRowLabel"));
    panel->addSection(modeSec);

    auto* outSec = new janus::ui::EditSection(qtTrId("输出"), panel);
    QStringList labels{QStringLiteral("PNG"), QStringLiteral("JPG")};
    QStringList names{QStringLiteral("lsFormatPng"), QStringLiteral("lsFormatJpg")};
    m_formats = {QStringLiteral("png"), QStringLiteral("jpg")};
    if (QImageWriter::supportedImageFormats().contains("webp")) {   // 本构建有编码器才给
        labels << QStringLiteral("WebP");
        names << QStringLiteral("lsFormatWebp");
        m_formats << QStringLiteral("webp");
    }
    m_format = new janus::ui::EditSegment(labels, names, outSec);
    m_format->setObjectName(QStringLiteral("lsFormat"));
    outSec->addRow(qtTrId("格式"), m_format);
    m_names = new QLabel(outSec);
    m_names->setObjectName(QStringLiteral("lsNames"));
    m_names->setFont(monoFont(font(), 12));
    m_names->setWordWrap(true);
    outSec->addRow(qtTrId("命名"), m_names);
    panel->addSection(outSec);

    // ---- 底栏:说明「将切为 N 片」+ 取消 / 导出 ----
    m_footer = new janus::ui::EditFooter(this);
    m_footer->setHistoryVisible(false);
    m_footer->resetButton()->hide();
    m_footer->applySaveAsButton()->hide();
    m_info = m_footer->statusLabel();
    m_info->setObjectName(QStringLiteral("lsInfo"));
    m_info->setTextFormat(Qt::RichText);
    m_info->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_info->show();   // 底栏状态行默认藏着(空串不占位);这里恒有说明
    m_export = m_footer->applyButton();
    m_export->setObjectName(QStringLiteral("lsExport"));
    root->addWidget(m_footer);

    connect(m_strategy, &janus::ui::EditSegment::currentChanged, this, [this] {
        reconfigureParamForStrategy();
        recompute();
    });
    connect(m_param, &QSlider::valueChanged, this, [this] { recompute(); });
    connect(m_format, &janus::ui::EditSegment::currentChanged, this, [this] { recompute(); });
    connect(m_export, &QPushButton::clicked, this, &LongImageSplitDialog::onExport);
    connect(m_footer->cancelButton(), &QPushButton::clicked, this, &QDialog::reject);

    reconfigureParamForStrategy();
    recompute();
}

void LongImageSplitDialog::reconfigureParamForStrategy() {
    const int h = m_source.height();
    const QSignalBlocker block(m_param);   // 重设量程/默认值期间不触发 recompute
    if (m_strategy->current() == Equal) {
        if (m_paramLabel) m_paramLabel->setText(qtTrId("份数"));
        m_param->setRange(2, std::max(2, std::min(kMaxEqualParts, h)));   // 至少 2 份,至多每行 1 片
        m_param->setSingleStep(1);
        m_param->setPageStep(1);
        m_param->setValue(std::min(3, std::max(2, h)));
    } else {
        if (m_paramLabel) m_paramLabel->setText(qtTrId("高度上限"));
        const int lo = std::max(1, std::min(10, h));    // 极短图也能设
        m_param->setRange(lo, std::max(lo, h));
        m_param->setSingleStep(std::max(1, h / 200));
        m_param->setPageStep(std::max(1, h / 20));
        m_param->setValue(std::min(std::max(lo, 1000), std::max(lo, h)));
    }
}

QString LongImageSplitDialog::baseName() const {
    return m_baseName.isEmpty() ? qtTrId("长图") : m_baseName;
}

QString LongImageSplitDialog::sliceName(int index, int count) const {
    const int pad = QString::number(count).size();   // 补零宽度随片数
    return QStringLiteral("%1_%2").arg(baseName()).arg(index + 1, pad, 10, QLatin1Char('0'));
}

void LongImageSplitDialog::recompute() {
    const int h = m_source.height();
    const bool equal = m_strategy->current() == Equal;
    m_paramValue->setText(equal ? QString::number(m_param->value())
                                : QStringLiteral("%1 px").arg(m_param->value()));
    if (m_source.isNull() || h <= 0) {
        m_ranges.clear();
        m_info->setText(qtTrId("未打开图片"));
        m_export->setText(qtTrId("导出切片"));
        m_export->setEnabled(false);
        m_names->clear();
        m_preview->setContent(m_source, m_ranges, {});
        return;
    }
    m_ranges = equal ? equalSlices(h, m_param->value()) : maxHeightSlices(h, m_param->value());
    const int n = int(m_ranges.size());
    QStringList shownNames;
    for (int i = 0; i < n; ++i) shownNames << sliceName(i, n) + QLatin1Char('.') + currentSuffix();
    m_preview->setContent(m_source, m_ranges, shownNames);
    // 命名规则不可改:直接写出头尾两片的真实文件名。
    m_names->setText(n <= 1 ? shownNames.value(0)
                            : QStringLiteral("%1 … %2").arg(shownNames.first(), shownNames.last()));
    QString detail;
    if (n > 1 && !equal && m_ranges.last().h != m_ranges.first().h)
        detail = qtTrId("：最后一片 %1 px").arg(m_ranges.last().h);
    else if (n > 1)
        detail = qtTrId("：每片约 %1 px").arg(m_ranges.first().h);
    m_info->setText(QStringLiteral("<b>%1</b>%2%3")
                        .arg(qtTrId("将切为 %1 片").arg(n).toHtmlEscaped(),
                             qtTrId("（原高 %1 px）").arg(h).toHtmlEscaped(), detail.toHtmlEscaped()));
    // 只有切法 / 格式和上次导出一样时才是「再导出一次」,改了参数就回到「导出 N 片」。
    QString signature = currentSuffix();
    for (const SliceRange& r : std::as_const(m_ranges)) signature += QStringLiteral("|%1").arg(r.h);
    m_export->setText(!m_lastDir.isEmpty() && signature == m_exportedSignature ? qtTrId("再导出一次")
                                                                              : qtTrId("导出 %1 片").arg(n));
    m_export->setEnabled(n > 0);
}

QString LongImageSplitDialog::currentSuffix() const {
    return m_formats.value(m_format->current(), QStringLiteral("png"));
}

QStringList LongImageSplitDialog::exportTo(const QString& dir) {
    QStringList out;
    if (m_source.isNull() || m_ranges.isEmpty() || dir.isEmpty()) return out;
    const QString suffix = currentSuffix();
    const int n = int(m_ranges.size());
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
        const QString path = janus::core::QuickSaver::save(part, dir, sliceName(i, n), suffix);
        if (!path.isEmpty()) out << path;
    }
    return out;
}

void LongImageSplitDialog::showDone(int count, const QString& dir) {
    m_lastDir = dir;
    m_exportedSignature = currentSuffix();
    for (const SliceRange& r : std::as_const(m_ranges)) m_exportedSignature += QStringLiteral("|%1").arg(r.h);
    m_doneText->setText(QStringLiteral("%1 <span style=\"font-family:'JetBrains Mono','Consolas'\">%2</span>")
                            .arg(qtTrId("已导出 %1 片到").arg(count).toHtmlEscaped(),
                                 QDir::toNativeSeparators(dir).toHtmlEscaped()));
    m_done->show();
    recompute();   // 按钮改成「再导出一次」
}

void LongImageSplitDialog::onExport() {
    if (m_ranges.isEmpty()) return;
    const QString dir = QFileDialog::getExistingDirectory(this, qtTrId("选择导出目录"), m_lastDir);
    if (dir.isEmpty()) return;
    const QStringList written = exportTo(dir);
    if (written.isEmpty()) {
        QMessageBox::warning(this, qtTrId("长图分割"), qtTrId("未能导出任何切片。"));
        return;
    }
    showDone(int(written.size()), dir);
}

}  // namespace janus::longsplit
