#include "FileInfoPanel.h"

#include "janus/core/ImageMetadata.h"

#include <QFileInfo>
#include <QHBoxLayout>
#include <QImageReader>
#include <QLabel>
#include <QLocale>
#include <QPixmap>
#include <QPushButton>
#include <QVBoxLayout>

namespace janus::ui {

namespace {
QString humanSize(qint64 bytes) {
    return QLocale().formattedDataSize(bytes, 2, QLocale::DataSizeTraditionalFormat);
}
QLabel* sectionTitle(const QString& t, QWidget* p) {
    auto* l = new QLabel(t, p);
    l->setProperty("role", "section");
    return l;
}
}  // namespace

FileInfoPanel::FileInfoPanel(QWidget* parent) : QWidget(parent) {
    m_body = new QVBoxLayout(this);
    m_body->setContentsMargins(12, 12, 12, 12);
    m_body->setSpacing(6);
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
    prev->setProperty("role", "preview");
    if (!e.isFolder) {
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

    auto* name = new QLabel(e.name, this);
    name->setWordWrap(true);
    name->setProperty("role", "title");
    m_body->addWidget(name);

    const QString dims = e.pixelSize.isValid()
        ? QStringLiteral("%1 × %2").arg(e.pixelSize.width()).arg(e.pixelSize.height())
        : QStringLiteral("—");
    auto* sub = new QLabel(QStringLiteral("%1 · %2 · %3")
                               .arg(e.ext, dims, humanSize(e.bytes)), this);
    sub->setProperty("role", "subtle");
    m_body->addWidget(sub);

    m_body->addWidget(sectionTitle(QStringLiteral("文件"), this));
    auto addRow = [this](const QString& k, const QString& v) {
        auto* row = new QWidget(this);
        auto* h = new QHBoxLayout(row);
        h->setContentsMargins(0, 0, 0, 0);
        auto* kl = new QLabel(k, row); kl->setProperty("role", "key");
        auto* vl = new QLabel(v, row); vl->setWordWrap(true);
        h->addWidget(kl); h->addWidget(vl, 1);
        m_body->addWidget(row);
    };
    addRow(QStringLiteral("类型"), e.ext);
    addRow(QStringLiteral("尺寸"),
           e.pixelSize.isValid() ? QStringLiteral("%1 × %2").arg(e.pixelSize.width()).arg(e.pixelSize.height())
                                 : QStringLiteral("—"));
    addRow(QStringLiteral("大小"), humanSize(e.bytes));
    addRow(QStringLiteral("修改"), e.mtime.toString(QStringLiteral("yyyy-MM-dd HH:mm")));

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
        none->setProperty("role", "subtle");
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

}  // namespace janus::ui
