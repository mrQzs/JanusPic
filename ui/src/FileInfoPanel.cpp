#include "FileInfoPanel.h"

#include "CullStore.h"
#include "janus/core/ImageMetadata.h"
#include "janus/ui/IconRepository.h"

#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QImageReader>
#include <QLabel>
#include <QLocale>
#include <QPixmap>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

namespace janus::ui {

namespace {
QString humanSize(qint64 bytes) {
    return QLocale().formattedDataSize(bytes, 2, QLocale::DataSizeTraditionalFormat);
}
QLabel* sectionTitle(const QString& t, QWidget* p) {
    auto* l = new QLabel(t, p);
    l->setProperty("janusRole", "groupTitle");   // S-BROWSE 片1:role= 死属性→全局段(设计 .info-sec-t=accent 小字)
    return l;
}
}  // namespace

FileInfoPanel::FileInfoPanel(QWidget* parent) : QWidget(parent) {
    // 内容按需增长(预览 + 名称 + 多行属性 + 评分 + 相机 + 动作按钮),侧栏变矮或
    // 大字号缩放时用滚动壳竖向滚动,避免底部「打开/编辑」按钮被裁切。this 只放一个
    // 填满的透明 QScrollArea,面板底色/边框(QSS janus--ui--FileInfoPanel)照旧透出。
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    auto* scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("infoPanelScroll"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->viewport()->setAutoFillBackground(false);
    scroll->setStyleSheet(QStringLiteral(
        "#infoPanelScroll,#infoPanelScroll>QWidget{background:transparent;}"));
    auto* content = new QWidget(scroll);
    m_body = new QVBoxLayout(content);
    m_body->setContentsMargins(12, 12, 12, 12);
    m_body->setSpacing(6);
    scroll->setWidget(content);
    outer->addWidget(scroll);
    clear();
}

void FileInfoPanel::clear() {
    m_currentPath.clear();
    while (QLayoutItem* it = m_body->takeAt(0)) {
        if (QWidget* w = it->widget()) { w->hide(); w->setParent(nullptr); w->deleteLater(); }
        delete it;
    }
    auto* empty = new QLabel(QStringLiteral("未选择项目"), this);
    empty->setAlignment(Qt::AlignCenter);
    m_body->addWidget(empty);
    m_body->addStretch(1);
}

void FileInfoPanel::showEntry(const BrowseModel::Entry& e) {
    m_currentPath = e.path;
    while (QLayoutItem* it = m_body->takeAt(0)) {
        if (QWidget* w = it->widget()) { w->hide(); w->setParent(nullptr); w->deleteLater(); }
        delete it;
    }

    // 预览：图片用有界缩放解码(单张,非热路径);文件夹/失败用占位文字。
    auto* prev = new QLabel(this);
    prev->setObjectName(QStringLiteral("infoPreview"));
    prev->setAlignment(Qt::AlignCenter);
    prev->setMinimumHeight(140);
    prev->setProperty("janusRole", "infoPreview");   // S-BROWSE 片1
    if (e.kind == BrowseModel::Kind::Video) {
        // F27 片4:视频不喂 QImageReader(解不了还烧探测);预览占位文字,
        // 缩略经窗口喂帧留片5 接通考虑。
        prev->setText(QStringLiteral("视频"));
    } else if (!e.isFolder) {
        QImageReader reader(e.path);
        reader.setAutoTransform(true);
        const QSize sz = reader.size();
        if (sz.isValid()) reader.setScaledSize(sz.scaled(254, 200, Qt::KeepAspectRatio));
        const QImage img = reader.read();
        if (!img.isNull()) prev->setPixmap(QPixmap::fromImage(img));
        else prev->setText(QStringLiteral("无预览"));
    } else {
        prev->setText(QStringLiteral("文件夹"));
    }
    m_body->addWidget(prev);

    // 名称行:名称 + 收藏星(片4,设计 .info-name .star;resolver 现查,
    // 色沿用琥珀与网格/详情一致)。
    auto* nameRow = new QWidget(this);
    auto* nameLay = new QHBoxLayout(nameRow);
    nameLay->setContentsMargins(0, 0, 0, 0);
    nameLay->setSpacing(4);
    auto* name = new QLabel(e.name, nameRow);
    name->setWordWrap(true);
    name->setProperty("janusRole", "rowTitle");   // S-BROWSE 片1(设计 .info-name 15px w500)
    nameLay->addWidget(name, 1);
    if (!e.isFolder && m_isStarred && m_isStarred(e.path)) {
        auto* star = new QLabel(nameRow);
        star->setObjectName(QStringLiteral("infoNameStar"));
        const int px = star->fontMetrics().height() + 2;
        star->setPixmap(IconRepository::pixmap(
            QStringLiteral("favorite-on"), QColor(0xf6, 0xb7, 0x3c), px));
        nameLay->addWidget(star, 0, Qt::AlignTop);
    }
    m_body->addWidget(nameRow);

    // F27 片4:视频条目尺寸/时长走旁表(pixelSize 扫描期不读,设计 T4)。
    const bool isVideo = e.kind == BrowseModel::Kind::Video;
    janus::core::VideoMeta vmeta;
    if (isVideo && m_videoMeta) vmeta = m_videoMeta(e.path);
    QSize dimSize = e.pixelSize;
    if (isVideo && vmeta.dimensions.isValid()) dimSize = vmeta.dimensions;
    const QString dims = dimSize.isValid()
        ? QStringLiteral("%1 × %2").arg(dimSize.width()).arg(dimSize.height())
        : QStringLiteral("—");
    auto* sub = new QLabel(QStringLiteral("%1 · %2 · %3")
                               .arg(e.ext, dims, humanSize(e.bytes)), this);
    // 片2复核(低):.info-sub=xs+mono 专段,rowDesc(sm+UI 字体)语义漂移。
    sub->setProperty("janusRole", "infoSub");
    {
        QFont mono = sub->font();
        mono.setFamilies({QStringLiteral("JetBrains Mono"),
                          QStringLiteral("Consolas")});
        sub->setFont(mono);
    }
    m_body->addWidget(sub);

    m_body->addWidget(sectionTitle(QStringLiteral("文件"), this));
    auto addRow = [this](const QString& k, const QString& v) {
        auto* row = new QWidget(this);
        auto* h = new QHBoxLayout(row);
        h->setContentsMargins(0, 0, 0, 0);
        auto* kl = new QLabel(k, row); kl->setProperty("janusRole", "infoKey");   // S-BROWSE 片1
        auto* vl = new QLabel(v, row); vl->setWordWrap(true);
        h->addWidget(kl); h->addWidget(vl, 1);
        m_body->addWidget(row);
    };
    // F21 片4 复核低1:归档条目补「归档」行 + 类型语义(设计信息面板字段;
    // 压缩后/压缩率/CRC32 引擎无数据,列后续——设计 §2 非目标)。
    if (!m_archiveName.isEmpty())
        addRow(QStringLiteral("归档"), m_archiveName);
    addRow(QStringLiteral("类型"),
           isVideo ? QStringLiteral("%1 视频").arg(e.ext)
                   : (m_archiveName.isEmpty()
                          ? e.ext
                          : QStringLiteral("归档条目 · %1").arg(e.ext)));
    // F27 片4:视频字段组(设计 §2-T2 清单;旁表未回补的字段不显)。
    if (isVideo && vmeta.valid) {
        if (vmeta.durationMs >= 0)
            addRow(QStringLiteral("时长"),
                   janus::core::VideoThumbnailer::formatDuration(vmeta.durationMs));
        if (vmeta.dimensions.isValid()) {
            const QString label =
                janus::core::VideoThumbnailer::resolutionLabel(vmeta.dimensions);
            addRow(QStringLiteral("分辨率"),
                   label.isEmpty() ? dims
                                   : QStringLiteral("%1 · %2").arg(dims, label));
        }
        if (vmeta.frameRateMilli > 0)
            addRow(QStringLiteral("帧率"),
                   QStringLiteral("%1 fps")
                       .arg(vmeta.frameRateMilli / 1000.0, 0, 'f', 2));
        if (vmeta.bitrateBps > 0)
            addRow(QStringLiteral("码率"),
                   QStringLiteral("%1 Mbps")
                       .arg(vmeta.bitrateBps / 1e6, 0, 'f', 1));
    } else if (!isVideo) {
        addRow(QStringLiteral("尺寸"), dims);
    }
    addRow(m_archiveName.isEmpty() ? QStringLiteral("大小")
                                   : QStringLiteral("原始大小"),
           humanSize(e.bytes));
    addRow(QStringLiteral("修改"), e.mtime.toString(QStringLiteral("yyyy-MM-dd HH:mm")));

    // B1b 评分星:写 CullStore(与对比选片同存储互通);点同星归零。
    // F27:视频条目隐藏评分(语义留 F28 标签系统统一,设计 §7)。
    if (m_cull && !e.isFolder && !isVideo) {
        m_cull->reload();   // 换条目时拉别窗口新写,显示保持新鲜
        m_body->addWidget(sectionTitle(QStringLiteral("评分"), this));
        auto* stars = new QWidget(this);
        stars->setObjectName(QStringLiteral("infoStarsRow"));
        auto* sh = new QHBoxLayout(stars);
        sh->setContentsMargins(0, 0, 0, 0);
        sh->setSpacing(2);
        rebuildStarsRow(stars, e.path);
        m_body->addWidget(stars);
    }

    // F27:视频无 EXIF 语义,相机段整体跳过(不烧 libexif 读 mp4)。
    if (isVideo) {
        auto* actionsV = new QWidget(this);
        auto* ahv = new QHBoxLayout(actionsV);
        ahv->setContentsMargins(0, 8, 0, 0);
        auto* openBtnV = new QPushButton(QStringLiteral("打开"), actionsV);
        connect(openBtnV, &QPushButton::clicked, this,
                [this] { emit openRequested(m_currentPath); });
        ahv->addWidget(openBtnV);
        ahv->addStretch(1);
        m_body->addWidget(actionsV);
        m_body->addStretch(1);
        return;
    }

    m_body->addWidget(sectionTitle(QStringLiteral("相机"), this));
    const janus::core::ImageMetadata meta = janus::core::readImageMetadata(e.path);
    if (meta.hasExif) {
        if (!meta.cameraModel.isEmpty()) addRow(QStringLiteral("机型"), meta.cameraModel);
        if (!meta.exposureTime.isEmpty() || !meta.fNumber.isEmpty() || !meta.isoSpeed.isEmpty())
            addRow(QStringLiteral("曝光"), QStringLiteral("%1 %2 %3")
                       .arg(meta.exposureTime, meta.fNumber, meta.isoSpeed).trimmed());
        if (!meta.focalLength.isEmpty()) addRow(QStringLiteral("焦距"), meta.focalLength);
    } else {
        auto* none = new QLabel(QStringLiteral("无 EXIF 信息"), this);
        none->setProperty("janusRole", "rowDesc");   // S-BROWSE 片1
        m_body->addWidget(none);
    }

    auto* actions = new QWidget(this);
    auto* ah = new QHBoxLayout(actions);
    ah->setContentsMargins(0, 8, 0, 0);
    auto* openBtn = new QPushButton(QStringLiteral("打开"), actions);
    auto* editBtn = new QPushButton(QStringLiteral("编辑"), actions);
    connect(openBtn, &QPushButton::clicked, this, [this] { emit openRequested(m_currentPath); });
    connect(editBtn, &QPushButton::clicked, this, [this] { emit editRequested(m_currentPath); });
    ah->addWidget(openBtn); ah->addWidget(editBtn);
    m_body->addWidget(actions);

    m_body->addStretch(1);
}

// 5 星行:实心 ★(琥珀)= 已达评分,空心 ☆(弱色)= 未达;点第 n 星
// 设评分 n,再点同星归零。按钮只建一次(点击回调栈上不得销毁 sender),
// 之后仅刷新文字与配色。字符星随字体缩放,无需图标位图。
void FileInfoPanel::rebuildStarsRow(QWidget* row, const QString& path) {
    auto* lay = qobject_cast<QHBoxLayout*>(row->layout());
    if (!lay || !m_cull) return;
    if (lay->count() == 0) {
        for (int i = 1; i <= 5; ++i) {
            auto* star = new QPushButton(row);
            star->setObjectName(QStringLiteral("infoStar%1").arg(i));
            star->setFlat(true);
            star->setCursor(Qt::PointingHandCursor);
            star->setFixedWidth(star->fontMetrics().height() + 6);
            connect(star, &QPushButton::clicked, this, [this, row, path, i] {
                if (!m_cull || m_readOnly) return;   // F21 片4:归档只读护栏
                const int cur = m_cull->record(path).rating;
                const int next = (cur == i) ? 0 : i;         // 点同星归零
                m_cull->setRating(path, next);
                rebuildStarsRow(row, path);
                emit ratingChanged(path, next);   // 片4:网格评分点即时联动
            });
            lay->addWidget(star);
        }
        lay->addStretch(1);
    }
    const int rating = m_cull->record(path).rating;
    for (int i = 1; i <= 5; ++i) {
        auto* star = row->findChild<QPushButton*>(
            QStringLiteral("infoStar%1").arg(i));
        if (!star) continue;
        star->setEnabled(!m_readOnly);   // F21 片4:归档态评分星置灰
        star->setText(i <= rating ? QStringLiteral("★") : QStringLiteral("☆"));
        star->setStyleSheet(i <= rating
            ? QStringLiteral("color:#f6b73c;border:none;padding:0;")
            : QStringLiteral("color:#8a8f98;border:none;padding:0;"));
    }
}

}  // namespace janus::ui
