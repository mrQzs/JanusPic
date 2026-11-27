#include <QCoreApplication>
#include "FileInfoPanel.h"
#include "CullStore.h"
#include "janus/core/ImageMetadata.h"
#include "janus/ui/IconRepository.h"
#include <QEvent>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QImageReader>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QStyle>
#include <QVBoxLayout>

namespace janus::ui {

namespace {
class InputFrameFocusRelay final : public QObject {
public:
    explicit InputFrameFocusRelay(QFrame* frame) : QObject(frame), m_frame(frame) {}

protected:
    bool eventFilter(QObject* watched, QEvent* e) override {
        if (m_frame && (e->type() == QEvent::FocusIn || e->type() == QEvent::FocusOut)) {
            m_frame->setProperty("janusFocused", e->type() == QEvent::FocusIn);
            if (QStyle* st = m_frame->style()) {
                st->unpolish(m_frame);
                st->polish(m_frame);
            }
            m_frame->update();
        }
        return QObject::eventFilter(watched, e);
    }

private:
    QFrame* m_frame = nullptr;
};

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
    auto* empty = new QLabel(qtTrId("未选择项目"), this);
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
    prev->setMinimumHeight(168);   // B5-01
    prev->setProperty("janusRole", "infoPreview");   // S-BROWSE 片1
    if (e.kind == BrowseModel::Kind::Video) {
        // F27 片4:视频不喂 QImageReader(解不了还烧探测);预览占位文字,
        // 缩略经窗口喂帧留片5 接通考虑。
        prev->setText(qtTrId("视频"));
    } else if (!e.isFolder) {
        QImageReader reader(e.path);
        reader.setAutoTransform(true);
        const QSize sz = reader.size();
        if (sz.isValid()) reader.setScaledSize(sz.scaled(254, 200, Qt::KeepAspectRatio));
        const QImage img = reader.read();
        if (!img.isNull()) prev->setPixmap(QPixmap::fromImage(img));
        else prev->setText(qtTrId("无预览"));
    } else {
        prev->setText(qtTrId("文件夹"));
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

    m_body->addWidget(sectionTitle(qtTrId("文件"), this));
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
        addRow(qtTrId("归档"), m_archiveName);
    addRow(qtTrId("类型"),
           isVideo ? qtTrId("%1 视频").arg(e.ext)
                   : (m_archiveName.isEmpty()
                          ? e.ext
                          : qtTrId("归档条目 · %1").arg(e.ext)));
    // F27 片4:视频字段组(设计 §2-T2 清单;旁表未回补的字段不显)。
    if (isVideo && vmeta.valid) {
        if (vmeta.durationMs >= 0)
            addRow(qtTrId("时长"),
                   janus::core::VideoThumbnailer::formatDuration(vmeta.durationMs));
        if (vmeta.dimensions.isValid()) {
            const QString label =
                janus::core::VideoThumbnailer::resolutionLabel(vmeta.dimensions);
            addRow(qtTrId("分辨率"),
                   label.isEmpty() ? dims
                                   : QStringLiteral("%1 · %2").arg(dims, label));
        }
        if (vmeta.frameRateMilli > 0)
            addRow(qtTrId("帧率"),
                   QStringLiteral("%1 fps")
                       .arg(vmeta.frameRateMilli / 1000.0, 0, 'f', 2));
        if (vmeta.bitrateBps > 0)
            addRow(qtTrId("码率"),
                   QStringLiteral("%1 Mbps")
                       .arg(vmeta.bitrateBps / 1e6, 0, 'f', 1));
    } else if (!isVideo) {
        addRow(qtTrId("尺寸"), dims);
    }
    addRow(m_archiveName.isEmpty() ? qtTrId("大小")
                                   : qtTrId("原始大小"),
           humanSize(e.bytes));
    addRow(qtTrId("修改"), e.mtime.toString(QStringLiteral("yyyy-MM-dd HH:mm")));

    // B1b 评分星:写 CullStore(与对比选片同存储互通);点同星归零。
    // F27:视频条目隐藏评分(语义留 F28 标签系统统一,设计 §7)。
    if (m_cull && !e.isFolder && !isVideo) {
        m_cull->reload();   // 换条目时拉别窗口新写,显示保持新鲜
        m_body->addWidget(sectionTitle(qtTrId("评分"), this));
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
        auto* openBtnV = new QPushButton(qtTrId("打开"), actionsV);
        connect(openBtnV, &QPushButton::clicked, this,
                [this] { emit openRequested(m_currentPath); });
        ahv->addWidget(openBtnV);
        ahv->addStretch(1);
        m_body->addWidget(actionsV);
        m_body->addStretch(1);
        return;
    }

    m_body->addWidget(sectionTitle(qtTrId("相机"), this));
    const janus::core::ImageMetadata meta = janus::core::readImageMetadata(e.path);
    if (meta.hasExif) {
        if (!meta.cameraModel.isEmpty()) addRow(qtTrId("机型"), meta.cameraModel);
        if (!meta.exposureTime.isEmpty() || !meta.fNumber.isEmpty() || !meta.isoSpeed.isEmpty())
            addRow(qtTrId("曝光"), QStringLiteral("%1 %2 %3")
                       .arg(meta.exposureTime, meta.fNumber, meta.isoSpeed).trimmed());
        if (!meta.focalLength.isEmpty()) addRow(qtTrId("焦距"), meta.focalLength);
    } else {
        auto* none = new QLabel(qtTrId("无 EXIF 信息"), this);
        none->setProperty("janusRole", "rowDesc");   // S-BROWSE 片1
        m_body->addWidget(none);
    }

    // B5-T3: 可编辑元数据与 XMP 旁车写回(仅磁盘图片可写;归档条目只读禁写)。
    if (!e.isFolder) {
        m_body->addWidget(sectionTitle(qtTrId("元数据（XMP）"), this));

        auto* titleEdit = new QLineEdit(this);
        titleEdit->setObjectName(QStringLiteral("infoMetaTitle"));
        titleEdit->setPlaceholderText(qtTrId("标题"));
        titleEdit->setAccessibleName(qtTrId("标题"));
        titleEdit->setEnabled(!m_readOnly);
        m_body->addWidget(titleEdit);

        auto* descFrame = new QFrame(this);
        descFrame->setObjectName(QStringLiteral("infoMetaDescFrame"));
        descFrame->setProperty("janusInputFrame", true);
        descFrame->setEnabled(!m_readOnly);
        auto* dfl = new QVBoxLayout(descFrame);
        dfl->setContentsMargins(0, 0, 0, 0);
        dfl->setSpacing(0);

        auto* descEdit = new QPlainTextEdit(descFrame);
        descEdit->setObjectName(QStringLiteral("infoMetaDesc"));
        descEdit->setFrameShape(QFrame::NoFrame);
        descEdit->viewport()->setAutoFillBackground(false);
        descEdit->setPlaceholderText(qtTrId("描述"));
        descEdit->setAccessibleName(qtTrId("描述"));
        descEdit->setFixedHeight(qMax(54, fontMetrics().lineSpacing() * 3 + 12));
        descEdit->setEnabled(!m_readOnly);
        descEdit->installEventFilter(new InputFrameFocusRelay(descFrame));
        dfl->addWidget(descEdit);
        m_body->addWidget(descFrame);

        auto* kwEdit = new QLineEdit(this);
        kwEdit->setObjectName(QStringLiteral("infoMetaKeywords"));
        kwEdit->setPlaceholderText(qtTrId("层级关键词（逗号分隔，如 地点|日本|京都）"));
        kwEdit->setAccessibleName(qtTrId("层级关键词"));
        kwEdit->setEnabled(!m_readOnly);
        m_body->addWidget(kwEdit);

        auto* metaBtnRow = new QWidget(this);
        auto* mbl = new QHBoxLayout(metaBtnRow);
        mbl->setContentsMargins(0, 2, 0, 0);
        mbl->setSpacing(6);
        auto* saveMetaBtn = new QPushButton(qtTrId("写入 XMP"), metaBtnRow);
        saveMetaBtn->setObjectName(QStringLiteral("infoMetaSave"));
        saveMetaBtn->setAutoDefault(false);
        saveMetaBtn->setEnabled(!m_readOnly);
        auto* reloadMetaBtn = new QPushButton(qtTrId("重新加载"), metaBtnRow);
        reloadMetaBtn->setObjectName(QStringLiteral("infoMetaReload"));
        reloadMetaBtn->setAutoDefault(false);
        reloadMetaBtn->setEnabled(!m_readOnly);
        mbl->addWidget(saveMetaBtn);
        mbl->addWidget(reloadMetaBtn);
        mbl->addStretch(1);
        m_body->addWidget(metaBtnRow);

        auto* statusLbl = new QLabel(this);
        statusLbl->setObjectName(QStringLiteral("infoMetaStatus"));
        statusLbl->setProperty("janusRole", "rowDesc");
        statusLbl->setWordWrap(true);
        statusLbl->hide();
        m_body->addWidget(statusLbl);

        if (m_readOnly) {
            statusLbl->setText(qtTrId("归档内条目为只读，不支持写入 XMP 旁车文件。"));
            statusLbl->show();
        } else {
            loadXmpIntoEditors(e.path, titleEdit, descEdit, kwEdit, statusLbl);
            const QString entryPath = e.path;
            connect(saveMetaBtn, &QPushButton::clicked, this,
                    [this, entryPath, titleEdit, descEdit, kwEdit, statusLbl] {
                        saveXmpFromEditors(entryPath, titleEdit, descEdit, kwEdit, statusLbl);
                    });
            connect(reloadMetaBtn, &QPushButton::clicked, this,
                    [this, entryPath, titleEdit, descEdit, kwEdit, statusLbl] {
                        loadXmpIntoEditors(entryPath, titleEdit, descEdit, kwEdit, statusLbl);
                    });
        }
    }

    auto* actions = new QWidget(this);
    auto* ah = new QHBoxLayout(actions);
    ah->setContentsMargins(0, 8, 0, 0);
    auto* openBtn = new QPushButton(qtTrId("打开"), actions);
    auto* editBtn = new QPushButton(qtTrId("编辑"), actions);
    openBtn->setProperty("janusPrimary", true);   // B5-01:编辑 | 打开(主,靠右)
    connect(openBtn, &QPushButton::clicked, this, [this] { emit openRequested(m_currentPath); });
    connect(editBtn, &QPushButton::clicked, this, [this] { emit editRequested(m_currentPath); });
    ah->addWidget(editBtn); ah->addStretch(1); ah->addWidget(openBtn);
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
                const int cullCur = m_cull->record(path).rating;
                const int cur = (m_ratingEdited || cullCur > 0) ? cullCur : m_loadedXmpRating;
                const int next = (cur == i) ? 0 : i;         // 点同星归零
                m_ratingEdited = true;
                m_loadedXmpRating = next;
                m_cull->setRating(path, next);
                rebuildStarsRow(row, path);
                emit ratingChanged(path, next);   // 片4:网格评分点即时联动
            });
            lay->addWidget(star);
        }
        lay->addStretch(1);
    }
    const int cullRating = m_cull->record(path).rating;
    const int rating = (m_ratingEdited || cullRating > 0) ? cullRating : m_loadedXmpRating;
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

namespace {

QStringList parseKeywordsField(const QString& text) {
    QStringList out;
    const QStringList parts = text.split(QRegularExpression(QStringLiteral("[,，;\n]")),
                                         Qt::SkipEmptyParts);
    for (const QString& p : parts) {
        const QString s = p.trimmed();
        if (!s.isEmpty() && !out.contains(s)) out.push_back(s);
    }
    return out;
}

}  // namespace

void FileInfoPanel::loadXmpIntoEditors(const QString& path, QLineEdit* titleEdit,
                                       QPlainTextEdit* descEdit, QLineEdit* kwEdit,
                                       QLabel* statusLabel) {
    m_xmpSnapshot = {};
    m_ratingEdited = false;
    m_loadedXmpRating = m_cull ? m_cull->record(path).rating : 0;

    const auto readRes = janus::core::readXmpSidecar(path);
    m_xmpSnapshot = readRes.snapshot;

    janus::core::XmpMetadata meta;
    if (readRes.status == janus::core::XmpReadStatus::Ok) {
        meta = readRes.metadata;
        m_loadedXmpRating = meta.rating;
        statusLabel->hide();
    } else if (readRes.status == janus::core::XmpReadStatus::NotFound) {
        if (m_metaFallback) meta = m_metaFallback(path);
        if (m_loadedXmpRating == 0) m_loadedXmpRating = meta.rating;
        statusLabel->hide();
    } else {
        if (m_metaFallback) meta = m_metaFallback(path);
        if (m_loadedXmpRating == 0) m_loadedXmpRating = meta.rating;
        statusLabel->setText(readRes.error);
        statusLabel->show();
    }

    if (auto* stars = findChild<QWidget*>(QStringLiteral("infoStarsRow")))
        rebuildStarsRow(stars, path);

    titleEdit->setText(meta.title);
    descEdit->setPlainText(meta.description);
    QStringList kwDisplay = meta.hierarchicalKeywords;
    for (const QString& flat : meta.keywords) {
        bool covered = false;
        for (const QString& h : kwDisplay) {
            if (h == flat || h.endsWith(QLatin1Char('|') + flat)) { covered = true; break; }
        }
        if (!covered) kwDisplay.push_back(flat);
    }
    kwEdit->setText(kwDisplay.join(QStringLiteral(", ")));
}

void FileInfoPanel::saveXmpFromEditors(const QString& path, QLineEdit* titleEdit,
                                       QPlainTextEdit* descEdit, QLineEdit* kwEdit,
                                       QLabel* statusLabel) {
    if (m_readOnly || !titleEdit || !descEdit || !kwEdit || !statusLabel) return;

    QPointer<FileInfoPanel> self(this);
    QPointer<QLineEdit> pTitle(titleEdit);
    QPointer<QPlainTextEdit> pDesc(descEdit);
    QPointer<QLineEdit> pKw(kwEdit);
    QPointer<QLabel> pStatus(statusLabel);

    janus::core::XmpMetadata meta;
    const int cullRating = m_cull ? m_cull->record(path).rating : 0;
    meta.rating = (m_cull && (m_ratingEdited || cullRating > 0)) ? cullRating : m_loadedXmpRating;
    meta.title = pTitle->text().trimmed();
    meta.description = pDesc->toPlainText().trimmed();
    const QStringList parsedKws = parseKeywordsField(pKw->text());
    for (const QString& kw : parsedKws) {
        if (kw.contains(QLatin1Char('|'))) {
            meta.hierarchicalKeywords.push_back(kw);
        } else {
            meta.hierarchicalKeywords.push_back(kw);
            meta.keywords.push_back(kw);
        }
    }

    auto writeRes = janus::core::writeXmpSidecar(
        path, meta, m_xmpSnapshot, janus::core::XmpWritePolicy::CheckConflict);

    if (writeRes.status == janus::core::XmpWriteStatus::Conflict) {
        ConflictDecision decision = ConflictDecision::Cancel;
        if (m_conflictResolver) {
            const auto resolver = m_conflictResolver;
            decision = resolver(writeRes.sidecarPath);
        } else {
            QMessageBox box(this);
            box.setIcon(QMessageBox::Warning);
            box.setWindowTitle(qtTrId("XMP 外部修改冲突"));
            box.setText(qtTrId("该图片的 XMP 旁车文件已被外部程序修改。"));
            auto* overwriteBtn = box.addButton(qtTrId("覆盖外部修改"), QMessageBox::AcceptRole);
            auto* reloadBtn = box.addButton(qtTrId("重新加载外部版本"), QMessageBox::ActionRole);
            box.addButton(qtTrId("取消"), QMessageBox::RejectRole);
            box.exec();
            if (box.clickedButton() == overwriteBtn) decision = ConflictDecision::Overwrite;
            else if (box.clickedButton() == reloadBtn) decision = ConflictDecision::Reload;
        }

        // Modal dialog runs a nested event loop; abort safely if panel or entry changed.
        if (!self || m_currentPath != path || !pTitle || !pDesc || !pKw || !pStatus) return;

        if (decision == ConflictDecision::Reload) {
            loadXmpIntoEditors(path, pTitle, pDesc, pKw, pStatus);
            pStatus->setText(qtTrId("已重新加载外部 XMP 版本。"));
            pStatus->show();
            return;
        }
        if (decision == ConflictDecision::Cancel) {
            pStatus->setText(qtTrId("已取消写入（检测到外部修改冲突）。"));
            pStatus->show();
            return;
        }
        writeRes = janus::core::writeXmpSidecar(
            path, meta, m_xmpSnapshot, janus::core::XmpWritePolicy::ForceOverwrite);
    }

    if (!self || m_currentPath != path || !pStatus) return;

    if (!writeRes.ok()) {
        pStatus->setText(writeRes.error);
        pStatus->show();
        return;
    }

    m_xmpSnapshot = writeRes.newSnapshot;
    m_loadedXmpRating = meta.rating;
    pStatus->setText(qtTrId("已写入 XMP：%1").arg(QFileInfo(writeRes.sidecarPath).fileName()));
    pStatus->show();
    emit metadataSaved(path, meta);
}

}  // namespace janus::ui
