#include "CollageDialog.h"

#include "janus/base/ThreadPoolTuning.h"
#include "janus/core/IImageSource.h"
#include "janus/core/QuickSaver.h"

#include <QColorDialog>
#include <QCloseEvent>
#include <QComboBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontMetrics>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPainter>
#include <QPaintEvent>
#include <QPushButton>
#include <QSpinBox>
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
    const QRect area = rect().adjusted(1, 1, -1, -1);
    p.fillRect(rect(), palette().color(QPalette::Base));
    const QRect target = fittedTarget(m_img.size(), area);
    if (m_img.isNull() || target.isEmpty()) {
        p.setPen(palette().color(QPalette::PlaceholderText));
        p.drawText(rect(), Qt::AlignCenter, QStringLiteral("无预览"));
        return;
    }
    p.drawImage(target, m_img);
    p.setPen(palette().color(QPalette::Mid));
    p.drawRect(target);
}

// ── 对话框 ────────────────────────────────────────────────────────────
namespace {
void paintSwatch(QPushButton* btn, const QColor& c) {
    // 底色按钮:文字旁不好放色块,用背景色 + 自适应前景色标注 HEX。
    const bool dark = c.lightness() < 128;
    btn->setStyleSheet(QStringLiteral("background-color:%1; color:%2;")
                           .arg(c.name(), dark ? QStringLiteral("#fff") : QStringLiteral("#000")));
    btn->setText(QStringLiteral("底色 %1").arg(c.name().toUpper()));
}
}  // namespace

CollageDialog::CollageDialog(janus::core::IImageSourceRegistry* sources, const QStringList& paths,
                             const QString& baseName, QWidget* parent)
    : QDialog(parent), m_baseName(baseName) {
    setObjectName(QStringLiteral("collageDialog"));
    setWindowTitle(QStringLiteral("图片拼接"));
    m_workerPool.setMaxThreadCount(2);
    m_workerPool.setExpiryTimeout(-1);
    m_cancelFlag = std::make_shared<std::atomic_bool>(false);

    const QFontMetrics fm(font());
    resize(fm.averageCharWidth() * 76, fm.height() * 34);

    m_preview = new CollagePreview(this);

    m_list = new QListWidget(this);
    m_list->setObjectName(QStringLiteral("clImages"));
    m_upBtn   = new QPushButton(QStringLiteral("上移"), this);
    m_downBtn = new QPushButton(QStringLiteral("下移"), this);
    m_removeBtn = new QPushButton(QStringLiteral("移除"), this);
    m_upBtn->setObjectName(QStringLiteral("clUp"));
    m_downBtn->setObjectName(QStringLiteral("clDown"));
    m_removeBtn->setObjectName(QStringLiteral("clRemove"));

    m_layout = new QComboBox(this);
    m_layout->setObjectName(QStringLiteral("clLayout"));
    m_layout->addItem(QStringLiteral("横向"));
    m_layout->addItem(QStringLiteral("纵向"));
    m_layout->addItem(QStringLiteral("网格"));

    m_spacing = new QSpinBox(this);
    m_spacing->setObjectName(QStringLiteral("clSpacing"));
    m_spacing->setRange(0, 200);
    m_spacing->setValue(8);
    m_spacing->setSuffix(QStringLiteral(" px"));

    m_columns = new QSpinBox(this);
    m_columns->setObjectName(QStringLiteral("clColumns"));
    m_columns->setRange(1, kMaxImages);
    m_columns->setValue(2);

    m_bgBtn = new QPushButton(this);
    m_bgBtn->setObjectName(QStringLiteral("clBg"));
    paintSwatch(m_bgBtn, m_background);

    m_format = new QComboBox(this);
    m_format->setObjectName(QStringLiteral("clFormat"));
    m_format->addItem(QStringLiteral("PNG(无损)"), QStringLiteral("png"));
    m_format->addItem(QStringLiteral("JPG"), QStringLiteral("jpg"));

    m_info = new QLabel(this);
    m_info->setObjectName(QStringLiteral("clInfo"));

    m_export = new QPushButton(QStringLiteral("导出拼接图…"), this);
    m_export->setObjectName(QStringLiteral("clExport"));
    m_export->setDefault(true);
    auto* closeBtn = new QPushButton(QStringLiteral("关闭"), this);

    // 清单 + 重排按钮
    auto* listBtns = new QHBoxLayout;
    listBtns->addWidget(m_upBtn);
    listBtns->addWidget(m_downBtn);
    listBtns->addWidget(m_removeBtn);
    listBtns->addStretch(1);

    auto* form = new QFormLayout;
    form->addRow(QStringLiteral("布局"), m_layout);
    form->addRow(QStringLiteral("间距"), m_spacing);
    m_columnsLabel = new QLabel(QStringLiteral("网格列数"), this);
    form->addRow(m_columnsLabel, m_columns);
    form->addRow(QStringLiteral("底色"), m_bgBtn);
    form->addRow(QStringLiteral("格式"), m_format);

    auto* btnRow = new QHBoxLayout;
    btnRow->addWidget(closeBtn);
    btnRow->addStretch(1);
    btnRow->addWidget(m_export);

    auto* right = new QVBoxLayout;
    right->addWidget(new QLabel(QStringLiteral("参与拼接（可重排/移除）"), this));
    right->addWidget(m_list, /*stretch*/ 1);
    right->addLayout(listBtns);
    right->addLayout(form);
    right->addWidget(m_info);
    right->addLayout(btnRow);

    auto* root = new QHBoxLayout(this);
    root->addWidget(m_preview, /*stretch*/ 3);
    root->addLayout(right, /*stretch*/ 2);

    connect(m_layout, qOverload<int>(&QComboBox::currentIndexChanged), this,
            [this] { rebuild(); });
    connect(m_spacing, qOverload<int>(&QSpinBox::valueChanged), this, [this] { rebuild(); });
    connect(m_columns, qOverload<int>(&QSpinBox::valueChanged), this, [this] { rebuild(); });
    connect(m_bgBtn, &QPushButton::clicked, this, &CollageDialog::onPickBackground);
    connect(m_export, &QPushButton::clicked, this, &CollageDialog::onExport);
    connect(closeBtn, &QPushButton::clicked, this, &QWidget::close);
    connect(m_upBtn, &QPushButton::clicked, this, [this] { moveCurrent(-1); });
    connect(m_downBtn, &QPushButton::clicked, this, [this] { moveCurrent(1); });
    connect(m_removeBtn, &QPushButton::clicked, this, &CollageDialog::removeCurrent);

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
        m_images = result.images;
        m_names = result.names;
        m_truncated = result.truncated;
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

    refreshList();
    m_info->setText(QStringLiteral("正在加载图片…"));
    m_export->setEnabled(false);
    m_upBtn->setEnabled(false);
    m_downBtn->setEnabled(false);
    m_removeBtn->setEnabled(false);
    beginDecode(sources, paths);
}

CollageDialog::~CollageDialog() {
    if (m_cancelFlag) m_cancelFlag->store(true, std::memory_order_release);
    if (m_decodeWatcher) disconnect(m_decodeWatcher, nullptr, this, nullptr);
    if (m_composeWatcher) disconnect(m_composeWatcher, nullptr, this, nullptr);
    m_workerPool.clear();
    // 对话框来自可卸载插件，不能遗留执行插件代码的后台 lambda。
    m_workerPool.waitForDone();
}

void CollageDialog::beginDecode(janus::core::IImageSourceRegistry* sources,
                                const QStringList& paths) {
    const QStringList requested = paths.mid(0, kMaxImages);
    const bool truncated = paths.size() > kMaxImages;
    const auto cancelled = m_cancelFlag;
    m_decodeWatcher->setFuture(QtConcurrent::run(
        &m_workerPool, [sources, requested, truncated, cancelled] {
            DecodeResult result;
            result.truncated = truncated;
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
                        result.names.push_back(QFileInfo(path).fileName());
                    }
                } catch (...) {
                    // 单张插件源异常按解码失败跳过，其余图片仍可拼接。
                }
            }
            return result;
        }));
}

void CollageDialog::refreshList() {
    const int sel = m_list->currentRow();
    m_list->clear();
    for (const QString& n : m_names) m_list->addItem(n);
    if (!m_names.isEmpty())
        m_list->setCurrentRow(qBound(0, sel, int(m_names.size()) - 1));
}

void CollageDialog::moveCurrent(int delta) {
    const int i = m_list->currentRow();
    const int j = i + delta;
    if (i < 0 || j < 0 || j >= int(m_images.size())) return;
    m_images.swapItemsAt(i, j);
    m_names.swapItemsAt(i, j);
    refreshList();
    m_list->setCurrentRow(j);
    rebuild();
}

void CollageDialog::removeCurrent() {
    const int i = m_list->currentRow();
    if (i < 0 || i >= int(m_images.size())) return;
    m_images.removeAt(i);
    m_names.removeAt(i);
    refreshList();
    rebuild();
}

CollageOptions CollageDialog::optionsFromControls() const {
    CollageOptions opt;
    switch (m_layout->currentIndex()) {
        case 1:  opt.layout = Layout::Vertical;   break;
        case 2:  opt.layout = Layout::Grid;       break;
        default: opt.layout = Layout::Horizontal; break;
    }
    opt.spacing    = m_spacing->value();
    opt.columns    = m_columns->value();
    opt.background = m_background;
    return opt;
}

void CollageDialog::rebuild() {
    const bool grid = (m_layout->currentIndex() == 2);
    m_columns->setEnabled(grid);
    m_columnsLabel->setEnabled(grid);
    ++m_composeGeneration;
    if (m_loading) return;
    if (m_images.isEmpty()) {
        m_composite = QImage();
        m_preview->setImage(m_composite);
        m_info->setText(QStringLiteral("无可拼接的图片"));
        m_export->setEnabled(false);
        m_upBtn->setEnabled(false);
        m_downBtn->setEnabled(false);
        m_removeBtn->setEnabled(false);
        return;
    }
    m_upBtn->setEnabled(true);
    m_downBtn->setEnabled(true);
    m_removeBtn->setEnabled(true);
    m_export->setEnabled(false);
    m_info->setText(QStringLiteral("正在生成预览…"));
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
        m_info->setText(m_images.isEmpty()
                            ? QStringLiteral("无可拼接的图片")
                            : QStringLiteral("无法生成预览（尺寸或内存超出限制）"));
        m_export->setEnabled(false);
        return;
    }
    QString t = QStringLiteral("%1 张 · 输出 %2×%3")
                    .arg(m_images.size()).arg(m_composite.width()).arg(m_composite.height());
    if (m_truncated) t += QStringLiteral("（已取前 %1 张）").arg(int(kMaxImages));
    m_info->setText(t);
    m_export->setEnabled(true);
}

void CollageDialog::onPickBackground() {
    const QColor c = QColorDialog::getColor(m_background, this, QStringLiteral("选择底色"));
    if (!c.isValid()) return;
    m_background = c;
    paintSwatch(m_bgBtn, m_background);
    rebuild();
}

QString CollageDialog::currentSuffix() const {
    return m_format->currentData().toString();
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
    const QString base = m_baseName.isEmpty() ? QStringLiteral("拼接") : m_baseName;
    const QString defName = QStringLiteral("%1_拼接.%2").arg(base, suffix);
    const QString filter = (suffix == QStringLiteral("png"))
                               ? QStringLiteral("PNG (*.png)") : QStringLiteral("JPG (*.jpg)");
    QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("导出拼接图"), defName, filter);
    if (path.isEmpty()) return;
    path = withSuffix(path, suffix);   // 无后缀补上所选格式,避免 saveTo 无从判格式而失败
    const QString written = exportTo(path);
    if (written.isEmpty())
        QMessageBox::warning(this, QStringLiteral("图片拼接"),
                             QStringLiteral("导出失败。"));
    else
        QMessageBox::information(this, QStringLiteral("图片拼接"),
                                 QStringLiteral("已导出：\n%1").arg(written));
}

void CollageDialog::closeEvent(QCloseEvent* event) {
    if (m_loading || m_composeRunning) {
        m_closeWhenIdle = true;
        m_cancelFlag->store(true, std::memory_order_release);
        m_rebuildTimer->stop();
        m_info->setText(QStringLiteral("正在停止…"));
        hide();
        event->ignore();
        return;
    }
    QDialog::closeEvent(event);
}

}  // namespace janus::collage
