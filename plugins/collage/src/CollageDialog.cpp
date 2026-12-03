#include <QCoreApplication>
#include "CollageDialog.h"
#include "janus/base/ThreadPoolTuning.h"
#include "janus/core/IImageSource.h"
#include "janus/core/QuickSaver.h"
#include "janus/uikit/EditToolKit.h"
#include "janus/uikit/JanusSlider.h"
#include <QColorDialog>
#include <QCloseEvent>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPainter>
#include <QPaintEvent>
#include <QPushButton>
#include <QSlider>
#include <QTimer>
#include <QVBoxLayout>
#include <QtConcurrentRun>
#include <algorithm>

namespace janus::collage {

// ── 预览控件 ──────────────────────────────────────────────────────────
CollagePreview::CollagePreview(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("clPreview"));
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void CollagePreview::setImage(const QImage& composite) {
    m_img = composite;
    m_scaled = {};
    update();
}

QSize CollagePreview::sizeHint() const {
    const QFontMetrics fm(font());
    return QSize(fm.averageCharWidth() * 24, fm.height() * 20);
}

QRect CollagePreview::fittedTarget(const QSize& img, const QRect& area) {
    if (img.width() <= 0 || img.height() <= 0 || area.width() <= 0 || area.height() <= 0)
        return QRect();
    const double s = std::min(double(area.width()) / img.width(),
                              double(area.height()) / img.height());
    const int w = std::max(1, int(img.width() * s + 0.5));
    const int h = std::max(1, int(img.height() * s + 0.5));
    QRect target(0, 0, w, h);
    target.moveCenter(area.center());
    return target;
}

void CollagePreview::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    // 留出底部读数胶囊的位置。
    const QRect area = rect().adjusted(32, 32, -32, -64);
    const QRect target = fittedTarget(m_img.size(), area);
    if (m_img.isNull() || target.isEmpty()) {
        QColor muted = palette().color(QPalette::WindowText);
        muted.setAlpha(170);
        p.setPen(muted);
        p.drawText(rect(), Qt::AlignCenter, qtTrId("无预览"));
        return;
    }
    const qreal dpr = devicePixelRatioF();
    const QSize px = (QSizeF(target.size()) * dpr).toSize();
    if (m_scaled.isNull() || m_scaledFor != px) {
        m_scaled = QPixmap::fromImage(m_img.scaled(px, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
        m_scaled.setDevicePixelRatio(dpr);
        m_scaledFor = px;
    }
    for (int i = 3; i >= 1; --i)   // 柔和投影(设计 0 6px 24px)
        p.fillRect(target.translated(0, 2 + i * 2).adjusted(-i * 2, -i, i * 2, i * 2), QColor(0, 0, 0, 14));
    p.drawPixmap(target.topLeft(), m_scaled);
}

// ── 对话框 ────────────────────────────────────────────────────────────
CollageDialog::CollageDialog(janus::core::IImageSourceRegistry* sources, const QStringList& paths,
                             const QString& baseName, QWidget* parent)
    : QDialog(parent), m_sources(sources), m_baseName(baseName) {
    setObjectName(QStringLiteral("collageDialog"));
    setWindowTitle(qtTrId("图片拼接"));
    m_workerPool.setMaxThreadCount(2);
    m_workerPool.setExpiryTimeout(-1);
    m_cancelFlag = std::make_shared<std::atomic_bool>(false);
    janus::uikit::fitDialogToScreen(this, QSize(1280, 780), QSize(1000, 620));

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    auto* body = new QHBoxLayout;
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(0);
    root->addLayout(body, 1);

    // ---- 左:参与清单 ----
    m_list = new QListWidget(this);
    m_list->setObjectName(QStringLiteral("clImages"));
    m_pane = new janus::uikit::ToolListPane(qtTrId("参与清单"), m_list, this);
    m_pane->addButton()->setObjectName(QStringLiteral("clAdd"));
    m_pane->upButton()->setObjectName(QStringLiteral("clUp"));
    m_pane->downButton()->setObjectName(QStringLiteral("clDown"));
    m_pane->removeButton()->setObjectName(QStringLiteral("clRemove"));
    m_pane->clearButton()->setObjectName(QStringLiteral("clClear"));
    body->addWidget(m_pane);

    // ---- 中:预览 ----
    auto* stage = new QFrame(this);
    stage->setObjectName(QStringLiteral("editStage"));
    auto* stageLay = new QVBoxLayout(stage);
    stageLay->setContentsMargins(0, 0, 0, 0);
    m_preview = new CollagePreview(stage);
    stageLay->addWidget(m_preview, 1);
    m_caption = new janus::uikit::StagePill(stage);
    m_caption->setObjectName(QStringLiteral("clCaption"));
    body->addWidget(stage, 1);

    // ---- 右:参数 ----
    auto* panel = new janus::uikit::EditPanel(this);
    panel->setFixedWidth(340);
    body->addWidget(panel);

    auto* layoutSec = new janus::uikit::EditSection(qtTrId("布局"), panel);
    m_layout = new janus::uikit::EditSegment({qtTrId("横向"), qtTrId("纵向"), qtTrId("网格")},
                                          {QStringLiteral("clLayoutH"), QStringLiteral("clLayoutV"),
                                           QStringLiteral("clLayoutGrid")},
                                          layoutSec);
    m_layout->setObjectName(QStringLiteral("clLayout"));
    layoutSec->addRow(qtTrId("方式"), m_layout);
    const auto sliderRow = [&](const QString& label, const QString& name, int lo, int hi, int value,
                               QSlider** slider, QLabel** readout) {
        auto* lay = new QHBoxLayout;
        lay->setContentsMargins(0, 0, 0, 0);
        auto* s = new janus::uikit::JanusSlider(Qt::Horizontal, layoutSec);
        s->setObjectName(name);
        s->setRange(lo, hi);
        s->setValue(value);
        auto* v = new QLabel(layoutSec);
        v->setMinimumWidth(52);
        v->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        lay->addWidget(s, 1);
        lay->addWidget(v);
        layoutSec->addRow(label, lay);
        *slider = s;
        *readout = v;
    };
    sliderRow(qtTrId("列数"), QStringLiteral("clColumns"), 1, kMaxImages, 2, &m_columns, &m_columnsValue);
    sliderRow(qtTrId("间距"), QStringLiteral("clSpacing"), 0, 200, 8, &m_spacing, &m_spacingValue);
    panel->addSection(layoutSec);

    auto* lookSec = new janus::uikit::EditSection(qtTrId("外观"), panel);
    auto* swatchRow = new QHBoxLayout;
    swatchRow->setContentsMargins(0, 0, 0, 0);
    swatchRow->setSpacing(6);
    const struct { QColor color; QString name; QString id; } kBeds[] = {
        {QColor(0xFF, 0xFF, 0xFF), qtTrId("白"), QStringLiteral("clBgWhite")},
        {QColor(0x00, 0x00, 0x00), qtTrId("黑"), QStringLiteral("clBgBlack")},
        {QColor(0xF2, 0xEA, 0xDC), qtTrId("米"), QStringLiteral("clBgCream")},
        {QColor(0x1D, 0x23, 0x30), qtTrId("墨"), QStringLiteral("clBgInk")},
    };
    for (const auto& bed : kBeds) {
        auto* sw = new janus::uikit::EditSwatch(bed.color, bed.name, lookSec);
        sw->setObjectName(bed.id);
        const QColor c = bed.color;
        connect(sw, &QPushButton::clicked, this, [this, c] { setBackground(c); });
        m_swatches.push_back(sw);
        swatchRow->addWidget(sw);
    }
    m_bgBtn = new QPushButton(qtTrId("自定义…"), lookSec);
    m_bgBtn->setObjectName(QStringLiteral("clBg"));
    m_bgBtn->setProperty("janusToolFlat", QStringLiteral("accent"));
    m_bgBtn->setAutoDefault(false);
    swatchRow->addWidget(m_bgBtn);
    swatchRow->addStretch(1);
    lookSec->addRow(qtTrId("底色"), swatchRow);
    m_format = new janus::uikit::EditSegment({QStringLiteral("PNG"), QStringLiteral("JPG")},
                                          {QStringLiteral("clFormatPng"), QStringLiteral("clFormatJpg")},
                                          lookSec);
    m_format->setObjectName(QStringLiteral("clFormat"));
    lookSec->addRow(qtTrId("格式"), m_format);
    panel->addSection(lookSec);

    // ---- 底栏:读数 + 取消 / 导出 ----
    m_footer = new janus::uikit::EditFooter(this);
    m_footer->setHistoryVisible(false);
    m_footer->resetButton()->hide();
    m_footer->applySaveAsButton()->hide();
    m_info = m_footer->statusLabel();
    m_info->setObjectName(QStringLiteral("clInfo"));
    m_info->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_info->show();   // 底栏状态行默认藏着(空串不占位);这里恒有读数
    m_export = m_footer->applyButton();
    m_export->setObjectName(QStringLiteral("clExport"));
    m_export->setText(qtTrId("导出拼接图…"));
    root->addWidget(m_footer);

    connect(m_layout, &janus::uikit::EditSegment::currentChanged, this, [this] { rebuild(); });
    connect(m_spacing, &QSlider::valueChanged, this, [this] { rebuild(); });
    connect(m_columns, &QSlider::valueChanged, this, [this] { rebuild(); });
    connect(m_bgBtn, &QPushButton::clicked, this, &CollageDialog::onPickBackground);
    connect(m_export, &QPushButton::clicked, this, &CollageDialog::onExport);
    connect(m_footer->cancelButton(), &QPushButton::clicked, this, &QWidget::close);
    connect(m_pane->addButton(), &QPushButton::clicked, this, &CollageDialog::onAdd);
    connect(m_pane->upButton(), &QPushButton::clicked, this, [this] { moveCurrent(-1); });
    connect(m_pane->downButton(), &QPushButton::clicked, this, [this] { moveCurrent(1); });
    connect(m_pane->removeButton(), &QPushButton::clicked, this, &CollageDialog::removeCurrent);
    connect(m_pane->clearButton(), &QPushButton::clicked, this, &CollageDialog::clearAll);

    m_rebuildTimer = new QTimer(this);
    m_rebuildTimer->setSingleShot(true);
    m_rebuildTimer->setInterval(35);
    connect(m_rebuildTimer, &QTimer::timeout, this, &CollageDialog::startCompose);

    m_decodeWatcher = new QFutureWatcher<DecodeResult>(this);
    connect(m_decodeWatcher, &QFutureWatcher<DecodeResult>::finished, this, [this] {
        const DecodeResult result = m_decodeWatcher->result();
        if (m_cancelFlag->load(std::memory_order_acquire)) {
            m_loading = false;
            if (m_closeWhenIdle) QTimer::singleShot(0, this, &QWidget::close);
            return;
        }
        if (!result.append) {
            m_images.clear();
            m_thumbs.clear();
            m_names.clear();
        }
        m_images += result.images;
        m_thumbs += result.thumbs;
        m_names += result.names;
        m_skipped = result.skipped;
        m_loading = false;
        refreshList();
        rebuild();
    });

    m_composeWatcher = new QFutureWatcher<ComposeResult>(this);
    connect(m_composeWatcher, &QFutureWatcher<ComposeResult>::finished, this, [this] {
        const ComposeResult result = m_composeWatcher->result();
        m_composeRunning = false;
        if (m_cancelFlag->load(std::memory_order_acquire)) {
            if (m_closeWhenIdle) QTimer::singleShot(0, this, &QWidget::close);
            return;
        }
        if (result.generation == m_composeGeneration)
            applyComposite(result.image);
        if (m_composePending || result.generation != m_composeGeneration) {
            m_composePending = false;
            m_rebuildTimer->start();
        }
    });

    setBackground(m_background);
    refreshList();
    m_info->setText(qtTrId("正在加载图片…"));
    m_export->setEnabled(false);
    beginDecode(paths, false);
}

CollageDialog::~CollageDialog() {
    if (m_cancelFlag) m_cancelFlag->store(true, std::memory_order_release);
    if (m_decodeWatcher) disconnect(m_decodeWatcher, nullptr, this, nullptr);
    if (m_composeWatcher) disconnect(m_composeWatcher, nullptr, this, nullptr);
    m_workerPool.clear();
    // 对话框来自可卸载插件，不能遗留执行插件代码的后台 lambda。
    m_workerPool.waitForDone();
}

void CollageDialog::beginDecode(const QStringList& paths, bool append) {
    const int room = std::max(0, kMaxImages - (append ? int(m_images.size()) : 0));
    const QStringList requested = paths.mid(0, room);
    const int skipped = std::max(0, int(paths.size()) - room) + (append ? m_skipped : 0);
    const auto cancelled = m_cancelFlag;
    auto* sources = m_sources;
    m_loading = true;
    refreshCount();
    m_decodeWatcher->setFuture(QtConcurrent::run(
        &m_workerPool, [sources, requested, skipped, append, cancelled] {
            DecodeResult result;
            result.skipped = skipped;
            result.append = append;
            result.images.reserve(requested.size());
            result.names.reserve(requested.size());
            for (const QString& path : requested) {
                if (cancelled->load(std::memory_order_acquire)) break;
                try {
                    janus::base::HeavyWorkPermit permit;
                    if (cancelled->load(std::memory_order_acquire)) break;
                    QImage image;
                    if (sources) {
                        if (auto stream = sources->open(path))
                            image = stream->readFrame(0);
                    }
                    if (!image.isNull()) {
                        result.images.push_back(image);
                        result.thumbs.push_back(image.scaled(96, 72, Qt::KeepAspectRatio,
                                                             Qt::SmoothTransformation));
                        result.names.push_back(QFileInfo(path).fileName());
                    }
                } catch (...) {
                    // 单张插件源异常按解码失败跳过，其余图片仍可拼接。
                }
            }
            return result;
        }));
}

void CollageDialog::refreshCount() {
    const int n = int(m_images.size());
    m_pane->setCount(QStringLiteral("%1 / %2").arg(n).arg(int(kMaxImages)), n >= kMaxImages);
    m_pane->setWarning(m_skipped > 0
        ? qtTrId("最多 %1 张：其余 %2 张没有放进来。可以先移除一张再加。").arg(int(kMaxImages)).arg(m_skipped)
        : QString());
    m_pane->addButton()->setEnabled(!m_loading && n < kMaxImages);
    const bool any = n > 0 && !m_loading;
    m_pane->upButton()->setEnabled(any);
    m_pane->downButton()->setEnabled(any);
    m_pane->removeButton()->setEnabled(any);
    m_pane->clearButton()->setEnabled(any);
}

void CollageDialog::refreshList() {
    const int sel = m_list->currentRow();
    m_list->clear();
    for (int i = 0; i < m_names.size(); ++i) {
        auto* item = new QListWidgetItem(m_names[i]);
        if (i < m_thumbs.size() && !m_thumbs[i].isNull())
            item->setIcon(QIcon(QPixmap::fromImage(m_thumbs[i])));
        if (i < m_images.size())
            item->setData(janus::uikit::ToolListPane::MetaRole,
                          QStringLiteral("%1×%2").arg(m_images[i].width()).arg(m_images[i].height()));
        m_list->addItem(item);
    }
    if (!m_names.isEmpty())
        m_list->setCurrentRow(qBound(0, sel, int(m_names.size()) - 1));
    refreshCount();
}

void CollageDialog::moveCurrent(int delta) {
    const int i = m_list->currentRow();
    const int j = i + delta;
    if (i < 0 || j < 0 || j >= int(m_images.size())) return;
    m_images.swapItemsAt(i, j);
    m_thumbs.swapItemsAt(i, j);
    m_names.swapItemsAt(i, j);
    refreshList();
    m_list->setCurrentRow(j);
    rebuild();
}

void CollageDialog::removeCurrent() {
    const int i = m_list->currentRow();
    if (i < 0 || i >= int(m_images.size())) return;
    m_images.removeAt(i);
    m_thumbs.removeAt(i);
    m_names.removeAt(i);
    refreshList();
    rebuild();
}

void CollageDialog::clearAll() {
    if (m_loading) return;
    m_images.clear();
    m_thumbs.clear();
    m_names.clear();
    m_skipped = 0;
    refreshList();
    rebuild();
}

void CollageDialog::onAdd() {
    if (m_loading || m_images.size() >= kMaxImages) return;
    const QStringList files = QFileDialog::getOpenFileNames(
        this, qtTrId("添加图片"), QString(),
        qtTrId("图片 (*.png *.jpg *.jpeg *.bmp *.webp *.tif *.tiff *.gif *.heic *.avif)"));
    if (files.isEmpty()) return;
    m_info->setText(qtTrId("正在加载图片…"));
    m_export->setEnabled(false);
    beginDecode(files, true);
}

CollageOptions CollageDialog::optionsFromControls() const {
    CollageOptions opt;
    switch (m_layout->current()) {
        case 1:  opt.layout = Layout::Vertical;   break;
        case 2:  opt.layout = Layout::Grid;       break;
        default: opt.layout = Layout::Horizontal; break;
    }
    opt.spacing    = m_spacing->value();
    opt.columns    = m_columns->value();
    opt.background = m_background;
    return opt;
}

QString CollageDialog::caption() const {
    const int n = int(m_images.size());
    QString mode;
    switch (m_layout->current()) {
        case 1:  mode = qtTrId("纵向"); break;
        case 2:  mode = qtTrId("网格 %1 列").arg(m_columns->value()); break;
        default: mode = qtTrId("横向"); break;
    }
    QString text = qtTrId("%1 张 · %2").arg(n).arg(mode);
    if (!m_composite.isNull())
        text += QStringLiteral(" · ") + qtTrId("输出 %1 × %2").arg(m_composite.width()).arg(m_composite.height());
    return text;
}

void CollageDialog::rebuild() {
    const bool grid = (m_layout->current() == 2);
    m_columns->setEnabled(grid);
    m_columnsValue->setText(QString::number(m_columns->value()));
    m_spacingValue->setText(QStringLiteral("%1 px").arg(m_spacing->value()));
    ++m_composeGeneration;
    if (m_loading) return;
    if (m_images.isEmpty()) {
        m_composite = QImage();
        m_preview->setImage(m_composite);
        m_caption->setText(QString());
        m_info->setText(qtTrId("无可拼接的图片"));
        m_export->setEnabled(false);
        return;
    }
    m_export->setEnabled(false);
    m_info->setText(qtTrId("正在生成预览…"));
    if (m_composeRunning) m_composePending = true;
    else m_rebuildTimer->start();
}

void CollageDialog::startCompose() {
    if (m_loading || m_images.isEmpty()) return;
    if (m_composeRunning) {
        m_composePending = true;
        return;
    }
    m_composeRunning = true;
    m_composePending = false;
    const quint64 generation = m_composeGeneration;
    const QVector<QImage> images = m_images;
    const CollageOptions options = optionsFromControls();
    m_composeWatcher->setFuture(QtConcurrent::run(
        &m_workerPool, [images, options, generation] {
            try {
                janus::base::HeavyWorkPermit permit;
                return ComposeResult{generation, compose(images, options)};
            } catch (...) {
                return ComposeResult{generation, QImage()};
            }
        }));
}

void CollageDialog::applyComposite(const QImage& image) {
    m_composite = image;
    m_preview->setImage(m_composite);
    if (m_composite.isNull()) {
        m_caption->setText(QString());
        m_info->setText(m_images.isEmpty()
                            ? qtTrId("无可拼接的图片")
                            : qtTrId("无法生成预览（尺寸或内存超出限制）"));
        m_export->setEnabled(false);
        return;
    }
    const QString text = caption();
    m_caption->setText(text);
    m_info->setText(text);
    m_export->setEnabled(true);
}

void CollageDialog::setBackground(const QColor& color) {
    m_background = color;
    for (auto* sw : std::as_const(m_swatches)) {
        sw->setCheckable(true);
        sw->setChecked(sw->color() == color);
    }
    rebuild();
}

void CollageDialog::onPickBackground() {
    const QColor c = QColorDialog::getColor(m_background, this, qtTrId("选择底色"));
    if (!c.isValid()) return;
    setBackground(c);
}

QString CollageDialog::currentSuffix() const {
    return m_format->current() == 1 ? QStringLiteral("jpg") : QStringLiteral("png");
}

QString CollageDialog::withSuffix(const QString& path, const QString& suffix) {
    if (path.isEmpty() || !QFileInfo(path).suffix().isEmpty()) return path;
    return path + QLatin1Char('.') + suffix;
}

QString CollageDialog::exportTo(const QString& filePath) {
    if (m_loading || m_composeRunning || m_composePending
        || m_composite.isNull() || filePath.isEmpty())
        return QString();
    QImage out = m_composite;
    const QString suffix = QFileInfo(filePath).suffix().toLower();
    // JPG 不支持 alpha:合成到白底再存(ARGB32 恒报有 alpha,透明区否则被编码器当黑)。
    if (suffix == QStringLiteral("jpg") || suffix == QStringLiteral("jpeg")) {
        QImage flat(out.size(), QImage::Format_RGB32);
        flat.fill(Qt::white);
        QPainter pr(&flat);
        pr.drawImage(0, 0, out);
        pr.end();
        out = flat;
    }
    return janus::core::QuickSaver::saveTo(out, filePath);
}

void CollageDialog::onExport() {
    if (m_composite.isNull()) return;
    const QString suffix = currentSuffix();
    const QString base = m_baseName.isEmpty() ? qtTrId("拼接") : m_baseName;
    const QString defName = qtTrId("%1_拼接.%2").arg(base, suffix);
    const QString filter = (suffix == QStringLiteral("png"))
                               ? QStringLiteral("PNG (*.png)") : QStringLiteral("JPG (*.jpg)");
    QString path = QFileDialog::getSaveFileName(
        this, qtTrId("导出拼接图"), defName, filter);
    if (path.isEmpty()) return;
    path = withSuffix(path, suffix);   // 无后缀补上所选格式,避免 saveTo 无从判格式而失败
    const QString written = exportTo(path);
    if (written.isEmpty()) {
        QMessageBox::warning(this, qtTrId("图片拼接"), qtTrId("导出失败。"));
        return;
    }
    m_info->setText(qtTrId("已导出：%1").arg(QDir::toNativeSeparators(written)));
}

void CollageDialog::closeEvent(QCloseEvent* event) {
    if (m_loading || m_composeRunning) {
        m_closeWhenIdle = true;
        m_cancelFlag->store(true, std::memory_order_release);
        m_rebuildTimer->stop();
        m_info->setText(qtTrId("正在停止…"));
        hide();
        event->ignore();
        return;
    }
    QDialog::closeEvent(event);
}

}  // namespace janus::collage
