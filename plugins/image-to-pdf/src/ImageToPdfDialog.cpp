#include <QCoreApplication>
#include "ImageToPdfDialog.h"
#include "janus/ui/EditToolKit.h"
#include "janus/ui/JanusSlider.h"
#include <QButtonGroup>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <algorithm>
#include <QIcon>
#include <QImageReader>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QSet>
#include <QSlider>
#include <QThread>
#include <QToolButton>
#include <QVBoxLayout>
#include <QtConcurrent>

namespace janus::imagetopdf {

namespace {

constexpr int kThumbW = 96;
constexpr int kThumbH = 72;
constexpr int kPreviewEdge = 1400;   // 页面预览图长边
constexpr int kPreviewKeep = 8;      // 预览图缓存张数

// 解码结果自带 path，使回填不依赖可变的批次快照（Codex 复核）。
struct ThumbResult {
    QString path;
    QImage  image;
    QSize   size;          // 按 EXIF 朝向后的原尺寸
    bool    readable = false;
};

QSize orientedSize(QImageReader& reader) {
    QSize sz = reader.size();
    if (sz.isValid() && (reader.transformation() & QImageIOHandler::TransformationRotate90))
        sz.transpose();
    return sz;
}

// 后台线程解码限宽缩略图——与 buildPdf 同一解码器,读不出就是导出时会被跳过的页。
ThumbResult decodeThumb(const QString& path) {
    QImageReader reader(path);
    reader.setAutoTransform(true);
    const QSize full = orientedSize(reader);
    QSize sz = reader.size();
    if (sz.isValid()) {
        sz.scale(kThumbW, kThumbH, Qt::KeepAspectRatio);
        reader.setScaledSize(sz);
    }
    QImage img = reader.read();
    const bool ok = !img.isNull();
    return {path, std::move(img), full.isValid() ? full : QSize(), ok};
}

QImage decodePreview(const QString& path) {
    QImageReader reader(path);
    reader.setAutoTransform(true);
    QSize sz = reader.size();
    if (sz.isValid() && (sz.width() > kPreviewEdge || sz.height() > kPreviewEdge)) {
        sz.scale(kPreviewEdge, kPreviewEdge, Qt::KeepAspectRatio);
        reader.setScaledSize(sz);
    }
    return reader.read();
}

// 路径去重键：规范化到 canonicalFilePath（不存在时回退 cleanPath），
// 消解 Windows 大小写/分隔符/相对路径差异（Codex 复核）。
QString dedupKey(const QString& path) {
    const QString c = QFileInfo(path).canonicalFilePath();
    return c.isEmpty() ? QDir::cleanPath(path) : c;
}

QString paperName(PageSpec::Paper paper) {
    switch (paper) {
    case PageSpec::Paper::A4:     return QStringLiteral("A4");
    case PageSpec::Paper::A3:     return QStringLiteral("A3");
    case PageSpec::Paper::A5:     return QStringLiteral("A5");
    case PageSpec::Paper::Letter: return QStringLiteral("Letter");
    case PageSpec::Paper::Legal:  return QStringLiteral("Legal");
    case PageSpec::Paper::FitImage: return qtTrId("贴合图片");
    }
    return QStringLiteral("A4");
}

QString fitName(PageSpec::Fit fit) {
    switch (fit) {
    case PageSpec::Fit::Contain: return qtTrId("适应");
    case PageSpec::Fit::Cover:   return qtTrId("铺满");
    case PageSpec::Fit::Stretch: return qtTrId("拉伸");
    }
    return qtTrId("适应");
}

}  // namespace

// ── 页面预览 ──────────────────────────────────────────────────────────
PdfPagePreview::PdfPagePreview(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("pdfPagePreview"));
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void PdfPagePreview::setPage(const QImage& image, const QSize& imagePx, const PageSpec& spec,
                             const QString& caption, bool unreadable) {
    if (image.cacheKey() != m_image.cacheKey()) m_scaled = {};
    m_image = image;
    m_imagePx = imagePx;
    m_spec = spec;
    m_caption = caption;
    m_unreadable = unreadable;
    update();
}

void PdfPagePreview::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    QColor muted = palette().color(QPalette::WindowText);
    muted.setAlpha(170);
    m_pageRect = {};
    // 读不出的图仍占一页的位置(按 A4 纵向示意),好看清是哪一页。
    const QSize px = m_imagePx.isEmpty() ? QSize(210, 297) : m_imagePx;
    const PageGeometry g = pageGeometry(px, m_spec);
    const QRect area = rect().adjusted(40, 40, -40, -100);
    if (g.pageMm.isEmpty() || area.width() < 40 || area.height() < 40) {
        p.setPen(muted);
        p.drawText(rect(), Qt::AlignCenter, qtTrId("没有页面"));
        return;
    }
    const double s = std::min(area.width() / g.pageMm.width(), area.height() / g.pageMm.height());
    QRectF page(QPointF(), g.pageMm * s);
    page.moveCenter(QRectF(area).center());
    m_pageRect = page;
    for (int i = 4; i >= 1; --i)   // 柔和投影(设计 0 6px 24px)
        p.fillRect(page.translated(0, 2 + i * 2).adjusted(-i * 2, -i, i * 2, i * 2), QColor(0, 0, 0, 12));
    p.fillRect(page, m_spec.background);
    const auto mapMm = [&](const QRectF& mm) {
        return QRectF(page.left() + mm.left() * s, page.top() + mm.top() * s, mm.width() * s, mm.height() * s);
    };
    const QRectF printable = mapMm(g.printableMm);
    if (m_unreadable || m_image.isNull()) {
        p.setPen(m_unreadable ? QColor(0xC0, 0x39, 0x1B) : QColor(0x62, 0x68, 0x76));
        p.drawText(page, Qt::AlignCenter, m_unreadable ? qtTrId("无法读取") : qtTrId("正在载入…"));
    } else {
        const QRectF target = mapMm(g.imageMm);
        const qreal dpr = devicePixelRatioF();
        const QSize want = (target.size() * dpr).toSize();
        if (m_scaled.isNull() || m_scaledFor != want) {
            m_scaled = QPixmap::fromImage(m_image.scaled(want, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
            m_scaled.setDevicePixelRatio(dpr);
            m_scaledFor = want;
        }
        p.save();
        if (m_spec.fit == PageSpec::Fit::Cover && m_spec.paper != PageSpec::Paper::FitImage)
            p.setClipRect(printable);
        p.drawPixmap(target.topLeft(), m_scaled);
        p.restore();
    }
    if (printable != page) {   // 页边距虚线
        QPen dash(QColor(0, 137, 199, 115), 1, Qt::DashLine);
        p.setPen(dash);
        p.setBrush(Qt::NoBrush);
        p.drawRect(printable.adjusted(0.5, 0.5, -0.5, -0.5));
    }
    if (!m_caption.isEmpty()) {
        QFont mono = font();
        mono.setFamilies({QStringLiteral("JetBrains Mono"), QStringLiteral("Consolas"),
                          QStringLiteral("Microsoft YaHei UI")});
        mono.setPixelSize(11);
        p.setFont(mono);
        p.setPen(muted);
        p.drawText(QRectF(page.left() - 120, page.bottom() + 10, page.width() + 240, 18),
                   Qt::AlignHCenter | Qt::AlignTop, m_caption);
    }
}

// ── 对话框 ────────────────────────────────────────────────────────────
ImageToPdfDialog::ImageToPdfDialog(const QStringList& paths, QWidget* parent)
    : QDialog(parent) {
    setObjectName(QStringLiteral("imageToPdfDialog"));
    setWindowTitle(qtTrId("图片转 PDF"));
    janus::ui::fitDialogToScreen(this, QSize(1280, 800), QSize(1000, 640));
    m_thumbPool.setMaxThreadCount(qMax(1, qMin(4, QThread::idealThreadCount())));

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    auto* body = new QHBoxLayout;
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(0);
    root->addLayout(body, 1);

    // ---- 左:页清单 ----
    m_list = new QListWidget(this);
    m_list->setObjectName(QStringLiteral("pdfImageList"));
    m_list->setViewMode(QListView::ListMode);   // 序列语义天然正确
    m_list->setUniformItemSizes(true);
    m_list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_list->setDragDropMode(QAbstractItemView::InternalMove);   // 拖拽重排
    m_list->setDefaultDropAction(Qt::MoveAction);
    connect(m_list->model(), &QAbstractItemModel::rowsMoved, this, [this]() { updateSummary(); });
    connect(m_list, &QListWidget::currentRowChanged, this, [this]() { requestPreview(); });
    m_pane = new janus::ui::ToolListPane(qtTrId("页清单"), m_list, this);
    m_pane->addButton()->setObjectName(QStringLiteral("pdfAdd"));
    m_pane->upButton()->setObjectName(QStringLiteral("pdfMoveUp"));
    m_pane->downButton()->setObjectName(QStringLiteral("pdfMoveDown"));
    m_pane->removeButton()->setObjectName(QStringLiteral("pdfRemove"));
    m_pane->clearButton()->setObjectName(QStringLiteral("pdfClear"));
    connect(m_pane->addButton(), &QPushButton::clicked, this, [this]() { onAddClicked(); });
    connect(m_pane->upButton(), &QPushButton::clicked, this, [this]() { moveCurrent(-1); });
    connect(m_pane->downButton(), &QPushButton::clicked, this, [this]() { moveCurrent(1); });
    connect(m_pane->removeButton(), &QPushButton::clicked, this, [this]() { removeCurrent(); });
    connect(m_pane->clearButton(), &QPushButton::clicked, this, [this]() {
        m_list->clear();
        updateSummary();
    });
    body->addWidget(m_pane);

    // ---- 中:页面预览 + 翻页 ----
    auto* stage = new QFrame(this);
    stage->setObjectName(QStringLiteral("editStage"));
    auto* stageLay = new QVBoxLayout(stage);
    stageLay->setContentsMargins(0, 0, 0, 0);
    m_preview = new PdfPagePreview(stage);
    stageLay->addWidget(m_preview, 1);
    m_pager = new janus::ui::StagePill(stage, /*navigation=*/true);
    m_pager->setObjectName(QStringLiteral("pdfPager"));
    connect(m_pager, &janus::ui::StagePill::prevRequested, this, [this] {
        if (m_list->currentRow() > 0) m_list->setCurrentRow(m_list->currentRow() - 1);
    });
    connect(m_pager, &janus::ui::StagePill::nextRequested, this, [this] {
        if (m_list->currentRow() + 1 < m_list->count()) m_list->setCurrentRow(m_list->currentRow() + 1);
    });
    body->addWidget(stage, 1);

    body->addWidget(buildParamsPane());

    // ---- 底栏 ----
    m_footer = new janus::ui::EditFooter(this);
    m_footer->setHistoryVisible(false);
    m_footer->resetButton()->hide();
    m_footer->applySaveAsButton()->hide();
    m_summary = m_footer->statusLabel();
    m_summary->setObjectName(QStringLiteral("pdfSummary"));
    m_summary->setTextFormat(Qt::RichText);
    m_summary->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_summary->show();   // 底栏状态行默认藏着(空串不占位);这里恒有页数
    m_footer->cancelButton()->setObjectName(QStringLiteral("pdfCancel"));
    connect(m_footer->cancelButton(), &QPushButton::clicked, this, &QDialog::reject);
    m_exportBtn = m_footer->applyButton();
    m_exportBtn->setObjectName(QStringLiteral("pdfExport"));
    m_exportBtn->setText(qtTrId("导出 PDF…"));
    connect(m_exportBtn, &QPushButton::clicked, this, [this]() { onExportClicked(); });
    root->addWidget(m_footer);

    refreshParams();
    addPaths(paths);
}

ImageToPdfDialog::~ImageToPdfDialog() {
    // 断开信号（避免 finished 回调改动容器），逐批取消并等待后台完成。
    // watcher 是 this 的 child，QObject 析构会自动删除，无需手动 delete。
    const auto watchers = m_thumbWatchers;
    for (QFutureWatcherBase* w : watchers) {
        w->disconnect();
        w->cancel();
        w->waitForFinished();
    }
    m_thumbPool.clear();
    m_thumbPool.waitForDone();
}

QWidget* ImageToPdfDialog::buildParamsPane() {
    auto* panel = new janus::ui::EditPanel(this);
    panel->setFixedWidth(340);

    m_paperSection = new janus::ui::EditSection(qtTrId("纸张"), panel);
    auto* chips = new QWidget(m_paperSection);
    auto* flow = new janus::ui::EditFlowLayout(chips);
    m_paperGroup = new QButtonGroup(this);
    m_paperGroup->setExclusive(true);
    const struct { PageSpec::Paper paper; const char* id; } kPapers[] = {
        {PageSpec::Paper::A4, "pdfPaperA4"},       {PageSpec::Paper::A3, "pdfPaperA3"},
        {PageSpec::Paper::A5, "pdfPaperA5"},       {PageSpec::Paper::Letter, "pdfPaperLetter"},
        {PageSpec::Paper::Legal, "pdfPaperLegal"}, {PageSpec::Paper::FitImage, "pdfPaperFit"},
    };
    for (const auto& entry : kPapers) {
        QPushButton* chip = janus::ui::makeEditChip(paperName(entry.paper), chips);
        chip->setObjectName(QString::fromLatin1(entry.id));
        m_paperGroup->addButton(chip, int(entry.paper));
        flow->addWidget(chip);
    }
    m_paperGroup->button(int(PageSpec::Paper::A4))->setChecked(true);
    connect(m_paperGroup, &QButtonGroup::idClicked, this, [this]() { refreshParams(); });
    m_paperSection->addRow(QString(), chips);
    panel->addSection(m_paperSection);

    auto* layoutSec = new janus::ui::EditSection(qtTrId("版式"), panel);
    m_orientation = new janus::ui::EditSegment({qtTrId("纵向"), qtTrId("横向"), qtTrId("自动")},
                                               {QStringLiteral("pdfOri0"), QStringLiteral("pdfOri1"),
                                                QStringLiteral("pdfOri2")},
                                               layoutSec);
    m_orientation->setObjectName(QStringLiteral("pdfOri"));
    m_orientation->setCurrent(2);   // 默认自动
    m_orientation->button(2)->setToolTip(qtTrId("横图用横向页，竖图用纵向页"));
    m_layoutRows << layoutSec->addRow(qtTrId("方向"), m_orientation);
    m_fit = new janus::ui::EditSegment({qtTrId("适应"), qtTrId("铺满"), qtTrId("拉伸")},
                                       {QStringLiteral("pdfFit0"), QStringLiteral("pdfFit1"),
                                        QStringLiteral("pdfFit2")},
                                       layoutSec);
    m_fit->setObjectName(QStringLiteral("pdfFit"));
    m_layoutRows << layoutSec->addRow(qtTrId("缩放"), m_fit);
    auto* marginLay = new QHBoxLayout;
    marginLay->setContentsMargins(0, 0, 0, 0);
    m_margin = new janus::ui::JanusSlider(Qt::Horizontal, layoutSec);
    m_margin->setObjectName(QStringLiteral("pdfMargin"));
    m_margin->setRange(0, 60);
    m_margin->setValue(10);
    m_marginValue = new QLabel(layoutSec);
    m_marginValue->setMinimumWidth(52);
    m_marginValue->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    marginLay->addWidget(m_margin, 1);
    marginLay->addWidget(m_marginValue);
    m_layoutRows << layoutSec->addRow(qtTrId("页边距"), marginLay);
    connect(m_orientation, &janus::ui::EditSegment::currentChanged, this, [this]() { refreshParams(); });
    connect(m_fit, &janus::ui::EditSegment::currentChanged, this, [this]() { refreshParams(); });
    connect(m_margin, &QSlider::valueChanged, this, [this]() { refreshParams(); });
    panel->addSection(layoutSec);
    return panel;
}

void ImageToPdfDialog::refreshParams() {
    const PageSpec s = currentSpec();
    const bool fitImage = s.paper == PageSpec::Paper::FitImage;
    // 贴合图片:页即图,方向 / 缩放 / 边距都不起作用,整行停用(停用就是说明)。
    for (QWidget* row : std::as_const(m_layoutRows)) row->setEnabled(!fitImage);
    m_marginValue->setText(fitImage ? QStringLiteral("0 mm") : QStringLiteral("%1 mm").arg(m_margin->value()));
    const QSizeF mm = paperSizeMm(s.paper);
    m_paperSection->setNote(fitImage ? qtTrId("每页跟随图片尺寸")
                                     : QStringLiteral("%1 × %2 mm").arg(mm.width()).arg(mm.height()));
    updateSummary();
}

void ImageToPdfDialog::addPaths(const QStringList& paths) {
    QSet<QString> existing;
    for (int i = 0; i < m_list->count(); ++i)
        existing.insert(dedupKey(m_list->item(i)->data(Qt::UserRole).toString()));

    for (const QString& p : paths) {
        if (p.isEmpty()) continue;
        const QString key = dedupKey(p);
        if (existing.contains(key)) continue;   // 规范化去重
        existing.insert(key);
        auto* item = new QListWidgetItem(QFileInfo(p).fileName());
        item->setData(Qt::UserRole, p);
        item->setToolTip(QDir::toNativeSeparators(p));
        // 可拖动重排，但不允许作为放置目标（避免拖成子项/覆盖）。
        item->setFlags((item->flags() | Qt::ItemIsDragEnabled)
                       & ~Qt::ItemIsDropEnabled);
        m_list->addItem(item);
    }
    if (m_list->currentRow() < 0 && m_list->count() > 0) m_list->setCurrentRow(0);
    reloadThumbnails();
    updateSummary();
}

void ImageToPdfDialog::moveCurrent(int delta) {
    const int i = m_list->currentRow();
    const int j = i + delta;
    if (i < 0 || j < 0 || j >= m_list->count()) return;
    QListWidgetItem* item = m_list->takeItem(i);
    m_list->insertItem(j, item);
    m_list->setCurrentRow(j);
    updateSummary();
}

void ImageToPdfDialog::removeCurrent() {
    const QList<QListWidgetItem*> sel = m_list->selectedItems();
    if (sel.isEmpty()) {
        const int i = m_list->currentRow();
        if (i >= 0) delete m_list->takeItem(i);
    } else {
        for (QListWidgetItem* it : sel)
            delete m_list->takeItem(m_list->row(it));
    }
    updateSummary();
}

void ImageToPdfDialog::onAddClicked() {
    const QStringList files = QFileDialog::getOpenFileNames(
        this, qtTrId("添加图片"), QString(),
        qtTrId("图片 (*.png *.jpg *.jpeg *.bmp *.webp *.tif *.tiff *.gif)"));
    if (!files.isEmpty()) addPaths(files);
}

void ImageToPdfDialog::onExportClicked() {
    if (pageCount() == 0) return;
    const QStringList paths = orderedPaths();
    const QString suggested = QFileInfo(paths.first()).dir()
        .absoluteFilePath(QStringLiteral("output.pdf"));
    const QString path = QFileDialog::getSaveFileName(
        this, qtTrId("导出 PDF"), suggested,
        QStringLiteral("PDF (*.pdf)"));
    if (path.isEmpty()) return;
    if (exportTo(path))
        accept();
    else
        QMessageBox::warning(this, qtTrId("导出失败"),
            qtTrId("无法写入 PDF，或没有可导出的图片。"));
}

void ImageToPdfDialog::reloadThumbnails() {
    QStringList todo;
    for (int i = 0; i < m_list->count(); ++i) {
        const QString p = m_list->item(i)->data(Qt::UserRole).toString();
        auto it = m_probes.constFind(p);
        if (it != m_probes.constEnd()) {
            if (!it->thumb.isNull())
                m_list->item(i)->setIcon(QIcon(QPixmap::fromImage(it->thumb)));
        } else if (!todo.contains(p)) {
            todo << p;
        }
    }
    if (todo.isEmpty()) return;

    // 每批独立 watcher：结果自带 path，回填按 path 找 item（不依赖批次索引），
    // 完成后自删。不阻塞 GUI 线程（不 waitForFinished）。
    auto* watcher = new QFutureWatcher<ThumbResult>(this);
    connect(watcher, &QFutureWatcher<ThumbResult>::resultReadyAt, this,
            [this, watcher](int i) {
        const ThumbResult r = watcher->resultAt(i);
        m_probes.insert(r.path, Probe{r.image, r.size, r.readable});
        for (int row = 0; row < m_list->count(); ++row) {
            if (m_list->item(row)->data(Qt::UserRole).toString() == r.path) {
                if (!r.image.isNull())
                    m_list->item(row)->setIcon(QIcon(QPixmap::fromImage(r.image)));
                break;
            }
        }
        updateSummary();
    });
    connect(watcher, &QFutureWatcher<ThumbResult>::finished, this,
            [this, watcher]() {
        m_thumbWatchers.removeAll(watcher);
        watcher->deleteLater();
    });
    m_thumbWatchers.append(watcher);
    watcher->setFuture(QtConcurrent::mapped(&m_thumbPool, todo, decodeThumb));
}

void ImageToPdfDialog::requestPreview() {
    const int row = m_list->currentRow();
    const QString path = row >= 0 ? m_list->item(row)->data(Qt::UserRole).toString() : QString();
    if (path.isEmpty() || m_previewCache.contains(path) || m_previewPending == path) {
        refreshPreview();
        return;
    }
    m_previewPending = path;
    refreshPreview();
    auto* watcher = new QFutureWatcher<QImage>(this);
    connect(watcher, &QFutureWatcher<QImage>::finished, this, [this, watcher, path]() {
        m_thumbWatchers.removeAll(watcher);
        const QImage img = watcher->result();
        watcher->deleteLater();
        if (m_previewPending == path) m_previewPending.clear();
        m_previewCache.insert(path, img);
        m_previewOrder.removeAll(path);
        m_previewOrder.append(path);
        while (m_previewOrder.size() > kPreviewKeep) m_previewCache.remove(m_previewOrder.takeFirst());
        refreshPreview();
    });
    m_thumbWatchers.append(watcher);
    watcher->setFuture(QtConcurrent::run(&m_thumbPool, [path]() { return decodePreview(path); }));
}

void ImageToPdfDialog::refreshPreview() {
    const int row = m_list->currentRow();
    const int total = m_list->count();
    if (row < 0 || total == 0) {
        m_preview->setPage({}, {}, currentSpec(), QString(), false);
        m_pager->setText(QString());
        return;
    }
    const QString path = m_list->item(row)->data(Qt::UserRole).toString();
    const PageSpec spec = currentSpec();
    const Probe probe = m_probes.value(path);
    const QImage img = m_previewCache.value(path);
    const bool known = m_probes.contains(path);
    const bool unreadable = (known && !probe.readable) || (m_previewCache.contains(path) && img.isNull());
    const QSize px = probe.size.isValid() ? probe.size : img.size();
    QString caption;
    if (!px.isEmpty() && !unreadable) {
        if (spec.paper == PageSpec::Paper::FitImage) {
            caption = qtTrId("贴合图片 · %1 × %2 · 无留白").arg(px.width()).arg(px.height());
        } else {
            const PageGeometry g = pageGeometry(px, spec);
            caption = qtTrId("%1 %2 · 页边距 %3 mm · %4")
                          .arg(paperName(spec.paper), g.landscape ? qtTrId("横向") : qtTrId("纵向"))
                          .arg(m_margin->value())
                          .arg(fitName(spec.fit));
        }
    }
    m_preview->setPage(img, px, spec, caption, unreadable);
    m_pager->setText(qtTrId("第 %1 / %2 页").arg(row + 1).arg(total));
    m_pager->prevButton()->setEnabled(row > 0);
    m_pager->nextButton()->setEnabled(row + 1 < total);
}

void ImageToPdfDialog::updateSummary() {
    const int n = m_list ? m_list->count() : 0;
    int unreadable = 0, page = 0;
    for (int i = 0; i < n; ++i) {
        QListWidgetItem* item = m_list->item(i);
        const QString path = item->data(Qt::UserRole).toString();
        const auto it = m_probes.constFind(path);
        const bool bad = it != m_probes.constEnd() && !it->readable;
        item->setData(janus::ui::ToolListPane::ExcludedRole, bad);
        if (bad) {
            ++unreadable;
            item->setData(janus::ui::ToolListPane::MetaRole, qtTrId("无法读取 · 导出时跳过"));
            continue;
        }
        ++page;
        const QSize size = it != m_probes.constEnd() ? it->size : QSize();
        item->setData(janus::ui::ToolListPane::MetaRole,
                      size.isValid() ? qtTrId("%1×%2 · 第 %3 页").arg(size.width()).arg(size.height()).arg(page)
                                     : qtTrId("第 %1 页").arg(page));
    }
    if (m_pane) m_pane->setCount(QString::number(n));
    if (m_summary) {
        const PageSpec spec = currentSpec();
        QString tail = spec.paper == PageSpec::Paper::FitImage ? qtTrId(" · 每页尺寸不同")
                                                               : QStringLiteral(" · ") + paperName(spec.paper);
        if (unreadable > 0) tail += qtTrId(" · %1 张无法读取（会跳过）").arg(unreadable);
        m_summary->setText(QStringLiteral("<b>%1</b>%2")
                               .arg(qtTrId("共 %1 张图片 · %2 页").arg(n).arg(n - unreadable).toHtmlEscaped(),
                                    tail.toHtmlEscaped()));
    }
    if (m_exportBtn) m_exportBtn->setEnabled(n - unreadable > 0);
    requestPreview();
}

int ImageToPdfDialog::pageCount() const {
    return m_list ? m_list->count() : 0;
}

void ImageToPdfDialog::setPages(const QStringList& paths) {
    m_list->clear();
    addPaths(paths);
}

QStringList ImageToPdfDialog::orderedPaths() const {
    QStringList out;
    for (int i = 0; i < m_list->count(); ++i)
        out << m_list->item(i)->data(Qt::UserRole).toString();
    return out;
}

PageSpec ImageToPdfDialog::currentSpec() const {
    PageSpec s;
    const int paperVal = m_paperGroup ? m_paperGroup->checkedId() : -1;
    s.paper = paperVal >= 0 ? static_cast<PageSpec::Paper>(paperVal) : PageSpec::Paper::A4;
    s.orientation = static_cast<PageSpec::Orientation>(
        std::clamp(m_orientation ? m_orientation->current() : 2, 0, 2));
    s.fit = static_cast<PageSpec::Fit>(std::clamp(m_fit ? m_fit->current() : 0, 0, 2));
    s.marginMm = m_margin ? m_margin->value() : 10;
    s.dpi = 300;
    return s;
}

bool ImageToPdfDialog::exportTo(const QString& pdfPath) {
    const QStringList paths = orderedPaths();
    if (paths.isEmpty()) return false;
    return buildPdf(paths, currentSpec(), pdfPath) > 0;
}

}  // namespace janus::imagetopdf
