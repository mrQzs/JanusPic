#include "ImageToPdfDialog.h"

#include <QComboBox>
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
#include <QPixmap>
#include <QPushButton>
#include <QSet>
#include <QSpinBox>
#include <QThread>
#include <QVBoxLayout>
#include <QtConcurrent>

namespace janus::imagetopdf {

namespace {

constexpr int kThumbW = 96;
constexpr int kThumbH = 72;

// 解码结果自带 path，使回填不依赖可变的批次快照（Codex 复核）。
struct ThumbResult {
    QString path;
    QImage  image;
};

QLabel* sectionLabel(const QString& text, QWidget* parent) {
    auto* l = new QLabel(text, parent);
    QFont f = l->font();
    f.setBold(true);
    l->setFont(f);
    return l;
}

// 后台线程解码限宽缩略图（失败 image 为空，回填时跳过）。
ThumbResult decodeThumb(const QString& path) {
    QImageReader reader(path);
    reader.setAutoTransform(true);
    QSize sz = reader.size();
    if (sz.isValid()) {
        sz.scale(kThumbW, kThumbH, Qt::KeepAspectRatio);
        reader.setScaledSize(sz);
    }
    return {path, reader.read()};
}

// 路径去重键：规范化到 canonicalFilePath（不存在时回退 cleanPath），
// 消解 Windows 大小写/分隔符/相对路径差异（Codex 复核）。
QString dedupKey(const QString& path) {
    const QString c = QFileInfo(path).canonicalFilePath();
    return c.isEmpty() ? QDir::cleanPath(path) : c;
}

}  // namespace

ImageToPdfDialog::ImageToPdfDialog(const QStringList& paths, QWidget* parent)
    : QDialog(parent) {
    setObjectName(QStringLiteral("imageToPdfDialog"));
    setWindowTitle(QStringLiteral("图片转 PDF"));
    const int fh = fontMetrics().height();
    resize(fh * 56, fh * 38);

    m_thumbPool.setMaxThreadCount(qMax(1, qMin(4, QThread::idealThreadCount())));

    auto* root = new QVBoxLayout(this);
    auto* body = new QHBoxLayout;
    body->addWidget(buildListPane(), /*stretch=*/5);
    body->addWidget(buildParamsPane(), /*stretch=*/3);
    root->addLayout(body, /*stretch=*/1);
    root->addWidget(buildFooter());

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

QWidget* ImageToPdfDialog::buildListPane() {
    auto* pane = new QWidget(this);
    auto* lay = new QVBoxLayout(pane);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->addWidget(new QLabel(
        QStringLiteral("待合并图片（拖拽或按钮调整页序）"), pane));

    m_list = new QListWidget(pane);
    m_list->setObjectName(QStringLiteral("pdfImageList"));
    m_list->setViewMode(QListView::ListMode);   // 序列语义天然正确
    m_list->setIconSize(QSize(kThumbW, kThumbH));
    m_list->setUniformItemSizes(true);
    m_list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_list->setDragDropMode(QAbstractItemView::InternalMove);   // 拖拽重排
    m_list->setDefaultDropAction(Qt::MoveAction);
    connect(m_list->model(), &QAbstractItemModel::rowsMoved, this,
            [this]() { updateSummary(); });
    lay->addWidget(m_list, /*stretch=*/1);

    auto* ops = new QHBoxLayout;
    auto* addBtn   = new QPushButton(QStringLiteral("添加…"), pane);
    auto* upBtn    = new QPushButton(QStringLiteral("上移"), pane);
    auto* downBtn  = new QPushButton(QStringLiteral("下移"), pane);
    auto* rmBtn    = new QPushButton(QStringLiteral("删除"), pane);
    auto* clearBtn = new QPushButton(QStringLiteral("清空"), pane);
    addBtn->setObjectName(QStringLiteral("pdfAdd"));
    upBtn->setObjectName(QStringLiteral("pdfMoveUp"));
    downBtn->setObjectName(QStringLiteral("pdfMoveDown"));
    rmBtn->setObjectName(QStringLiteral("pdfRemove"));
    clearBtn->setObjectName(QStringLiteral("pdfClear"));
    for (QPushButton* b : {addBtn, upBtn, downBtn, rmBtn, clearBtn}) {
        b->setAutoDefault(false);
        ops->addWidget(b);
    }
    ops->addStretch(1);
    connect(addBtn, &QPushButton::clicked, this, [this]() { onAddClicked(); });
    connect(upBtn, &QPushButton::clicked, this, [this]() { moveCurrent(-1); });
    connect(downBtn, &QPushButton::clicked, this, [this]() { moveCurrent(1); });
    connect(rmBtn, &QPushButton::clicked, this, [this]() { removeCurrent(); });
    connect(clearBtn, &QPushButton::clicked, this, [this]() {
        m_list->clear();
        updateSummary();
    });
    lay->addLayout(ops);
    return pane;
}

QWidget* ImageToPdfDialog::buildParamsPane() {
    auto* pane = new QWidget(this);
    auto* lay = new QVBoxLayout(pane);

    lay->addWidget(sectionLabel(QStringLiteral("纸张"), pane));
    m_paperSel = new QComboBox(pane);
    m_paperSel->setObjectName(QStringLiteral("pdfPaper"));
    // 枚举值写入 itemData，读取用 currentData 而非索引，避免"顺序即枚举"的
    // 隐式契约（后续插入选项不会静默错映射；Codex 复核）。
    m_paperSel->addItem(QStringLiteral("A4"), int(PageSpec::Paper::A4));
    m_paperSel->addItem(QStringLiteral("A3"), int(PageSpec::Paper::A3));
    m_paperSel->addItem(QStringLiteral("A5"), int(PageSpec::Paper::A5));
    m_paperSel->addItem(QStringLiteral("Letter"), int(PageSpec::Paper::Letter));
    m_paperSel->addItem(QStringLiteral("Legal"), int(PageSpec::Paper::Legal));
    m_paperSel->addItem(QStringLiteral("贴合图片（无留白）"),
                        int(PageSpec::Paper::FitImage));
    connect(m_paperSel, &QComboBox::currentIndexChanged, this,
            [this]() { updateSummary(); });
    lay->addWidget(m_paperSel);

    lay->addWidget(sectionLabel(QStringLiteral("方向"), pane));
    auto* oriRow = new QHBoxLayout;
    const QStringList kOri{QStringLiteral("纵向"), QStringLiteral("横向"),
                           QStringLiteral("自动")};
    for (int i = 0; i < 3; ++i) {
        auto* seg = new QPushButton(kOri[i], pane);
        seg->setObjectName(QStringLiteral("pdfOri%1").arg(i));
        seg->setCheckable(true);
        seg->setChecked(i == m_oriIndex);
        seg->setAutoDefault(false);
        connect(seg, &QPushButton::clicked, this, [this, i]() {
            m_oriIndex = i;
            for (int k = 0; k < m_oriSeg.size(); ++k)
                m_oriSeg[k]->setChecked(k == i);
        });
        m_oriSeg.push_back(seg);
        oriRow->addWidget(seg);
    }
    oriRow->addStretch(1);
    lay->addLayout(oriRow);

    lay->addWidget(sectionLabel(QStringLiteral("缩放"), pane));
    auto* fitRow = new QHBoxLayout;
    const QStringList kFit{QStringLiteral("适应"), QStringLiteral("铺满"),
                           QStringLiteral("拉伸")};
    for (int i = 0; i < 3; ++i) {
        auto* seg = new QPushButton(kFit[i], pane);
        seg->setObjectName(QStringLiteral("pdfFit%1").arg(i));
        seg->setCheckable(true);
        seg->setChecked(i == m_fitIndex);
        seg->setAutoDefault(false);
        connect(seg, &QPushButton::clicked, this, [this, i]() {
            m_fitIndex = i;
            for (int k = 0; k < m_fitSeg.size(); ++k)
                m_fitSeg[k]->setChecked(k == i);
        });
        m_fitSeg.push_back(seg);
        fitRow->addWidget(seg);
    }
    fitRow->addStretch(1);
    lay->addLayout(fitRow);

    lay->addWidget(sectionLabel(QStringLiteral("页边距"), pane));
    m_margin = new QSpinBox(pane);
    m_margin->setObjectName(QStringLiteral("pdfMargin"));
    m_margin->setRange(0, 60);
    m_margin->setValue(10);
    m_margin->setSuffix(QStringLiteral(" mm"));
    lay->addWidget(m_margin);

    lay->addWidget(new QLabel(
        QStringLiteral("“贴合图片”每页等于图片尺寸，适合扫描件。"), pane));
    lay->addStretch(1);
    return pane;
}

QWidget* ImageToPdfDialog::buildFooter() {
    auto* bar = new QWidget(this);
    auto* lay = new QHBoxLayout(bar);
    lay->setContentsMargins(0, 0, 0, 0);

    m_summary = new QLabel(bar);
    m_summary->setObjectName(QStringLiteral("pdfSummary"));

    auto* cancelBtn = new QPushButton(QStringLiteral("取消"), bar);
    cancelBtn->setObjectName(QStringLiteral("pdfCancel"));
    cancelBtn->setAutoDefault(false);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);

    m_exportBtn = new QPushButton(QStringLiteral("导出 PDF…"), bar);
    m_exportBtn->setObjectName(QStringLiteral("pdfExport"));
    m_exportBtn->setDefault(true);
    connect(m_exportBtn, &QPushButton::clicked, this,
            [this]() { onExportClicked(); });

    lay->addWidget(m_summary, /*stretch=*/1);
    lay->addWidget(cancelBtn);
    lay->addWidget(m_exportBtn);
    return bar;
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
        this, QStringLiteral("添加图片"), QString(),
        QStringLiteral("图片 (*.png *.jpg *.jpeg *.bmp *.webp *.tif *.tiff *.gif)"));
    if (!files.isEmpty()) addPaths(files);
}

void ImageToPdfDialog::onExportClicked() {
    if (pageCount() == 0) return;
    const QStringList paths = orderedPaths();
    const QString suggested = QFileInfo(paths.first()).dir()
        .absoluteFilePath(QStringLiteral("output.pdf"));
    const QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("导出 PDF"), suggested,
        QStringLiteral("PDF (*.pdf)"));
    if (path.isEmpty()) return;
    if (exportTo(path))
        accept();
    else
        QMessageBox::warning(this, QStringLiteral("导出失败"),
            QStringLiteral("无法写入 PDF，或没有可导出的图片。"));
}

void ImageToPdfDialog::reloadThumbnails() {
    QStringList todo;
    for (int i = 0; i < m_list->count(); ++i) {
        const QString p = m_list->item(i)->data(Qt::UserRole).toString();
        auto it = m_thumbCache.constFind(p);
        if (it != m_thumbCache.constEnd()) {
            if (!it->isNull())
                m_list->item(i)->setIcon(QIcon(QPixmap::fromImage(*it)));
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
        if (r.image.isNull()) return;
        m_thumbCache.insert(r.path, r.image);
        for (int row = 0; row < m_list->count(); ++row) {
            if (m_list->item(row)->data(Qt::UserRole).toString() == r.path) {
                m_list->item(row)->setIcon(QIcon(QPixmap::fromImage(r.image)));
                break;
            }
        }
    });
    connect(watcher, &QFutureWatcher<ThumbResult>::finished, this,
            [this, watcher]() {
        m_thumbWatchers.removeAll(watcher);
        watcher->deleteLater();
    });
    m_thumbWatchers.append(watcher);
    watcher->setFuture(QtConcurrent::mapped(&m_thumbPool, todo, decodeThumb));
}

void ImageToPdfDialog::updateSummary() {
    const int n = m_list ? m_list->count() : 0;
    if (m_summary)
        m_summary->setText(QStringLiteral("共 %1 张图片 · %2 页").arg(n).arg(n));
    if (m_exportBtn) m_exportBtn->setEnabled(n > 0);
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
    bool ok = false;
    const int paperVal = m_paperSel->currentData().toInt(&ok);
    s.paper = ok ? static_cast<PageSpec::Paper>(paperVal) : PageSpec::Paper::A4;
    s.orientation =
        static_cast<PageSpec::Orientation>(std::clamp(m_oriIndex, 0, 2));
    s.fit = static_cast<PageSpec::Fit>(std::clamp(m_fitIndex, 0, 2));
    s.marginMm = m_margin->value();
    s.dpi = 300;
    return s;
}

bool ImageToPdfDialog::exportTo(const QString& pdfPath) {
    const QStringList paths = orderedPaths();
    if (paths.isEmpty()) return false;
    return buildPdf(paths, currentSpec(), pdfPath) > 0;
}

}  // namespace janus::imagetopdf
