#include "ImagePropertiesDialog.h"

#include <QDialogButtonBox>
#include <QFont>
#include <QHeaderView>
#include <QTableWidget>
#include <QVBoxLayout>

namespace janus::ui {

namespace {

using janus::core::ExifEntryInfo;
using janus::core::ExifGroup;

void addRow(QTableWidget* table, const QString& label, const QString& value) {
    if (value.isEmpty()) return;
    const int row = table->rowCount();
    table->insertRow(row);
    table->setItem(row, 0, new QTableWidgetItem(label));
    table->setItem(row, 1, new QTableWidgetItem(value));
}

// 节头行：加粗、横跨两列。
void addSectionHeader(QTableWidget* table, const QString& title) {
    const int row = table->rowCount();
    table->insertRow(row);
    auto* item = new QTableWidgetItem(title);
    QFont font = item->font();
    font.setBold(true);
    item->setFont(font);
    table->setItem(row, 0, item);
    table->setSpan(row, 0, 1, 2);
}

// 跨两列的提示行（无 EXIF 时）。
void addSpanRow(QTableWidget* table, const QString& text) {
    const int row = table->rowCount();
    table->insertRow(row);
    table->setItem(row, 0, new QTableWidgetItem(text));
    table->setSpan(row, 0, 1, 2);
}

// 已知 tag → 中文标签；其余沿用原始键名。GPS IFD 与 IFD0 的 tag 号空间
// 重叠（如 0x0001），故需结合分组判断。
QString friendlyLabel(const ExifEntryInfo& e) {
    if (e.group == ExifGroup::Gps) {
        switch (e.tag) {
        case 0x0002: return QStringLiteral("GPS 纬度");
        case 0x0004: return QStringLiteral("GPS 经度");
        default:     return e.key;
        }
    }
    switch (e.tag) {
    case 0x010F: return QStringLiteral("相机制造商");
    case 0x0110: return QStringLiteral("相机型号");
    case 0x0112: return QStringLiteral("方向");
    case 0x0131: return QStringLiteral("软件");
    case 0x9003: return QStringLiteral("拍摄时间");
    case 0x829A: return QStringLiteral("曝光时间");
    case 0x829D: return QStringLiteral("光圈");
    case 0x8827: return QStringLiteral("ISO");
    case 0x920A: return QStringLiteral("焦距");
    case 0xA432: return QStringLiteral("镜头规格");
    case 0xA433: return QStringLiteral("镜头制造商");
    case 0xA434: return QStringLiteral("镜头型号");
    default:     return e.key;
    }
}

}  // namespace

ImagePropertiesDialog::ImagePropertiesDialog(const QString& fileName,
                                             const janus::core::ImageMetadata& meta,
                                             QWidget* parent)
    : QDialog(parent) {
    setWindowTitle(QStringLiteral("属性 — %1").arg(fileName));
    resize(420, 480);

    auto* layout = new QVBoxLayout(this);

    m_table = new QTableWidget(this);
    m_table->setColumnCount(2);
    m_table->setHorizontalHeaderLabels({QStringLiteral("属性"), QStringLiteral("值")});
    m_table->verticalHeader()->setVisible(false);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->horizontalHeader()->setStretchLastSection(true);
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    layout->addWidget(m_table);

    populate(fileName, meta);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    layout->addWidget(buttons);
}

void ImagePropertiesDialog::populate(const QString& fileName,
                                     const janus::core::ImageMetadata& meta) {
    // P07 分组显示：基本 / 相机 / 镜头 / GPS / 杂项。"基本"组固定存在（含文件名），
    // 其余组无条目则不渲染节头。
    addSectionHeader(m_table, QStringLiteral("基本"));
    addRow(m_table, QStringLiteral("文件名"), fileName);

    if (meta.isEmpty()) {
        addSpanRow(m_table, QStringLiteral("此图片无 EXIF 信息"));
        return;
    }

    static constexpr struct {
        ExifGroup group;
        const char16_t* title;
    } kSections[] = {
        {ExifGroup::Basic,  u"基本"},
        {ExifGroup::Camera, u"相机"},
        {ExifGroup::Lens,   u"镜头"},
        {ExifGroup::Gps,    u"GPS"},
        {ExifGroup::Misc,   u"杂项"},
    };
    for (const auto& section : kSections) {
        bool headerAdded = (section.group == ExifGroup::Basic);   // "基本"节头已在上面
        for (const auto& e : meta.all) {
            if (e.group != section.group) continue;
            if (!headerAdded) {
                addSectionHeader(m_table, QString::fromUtf16(section.title));
                headerAdded = true;
            }
            addRow(m_table, friendlyLabel(e), e.value);
        }
    }
}

}  // namespace janus::ui
