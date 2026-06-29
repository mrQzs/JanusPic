#include "AnnotationDialog.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QSlider>
#include <QVBoxLayout>

namespace annotation {

namespace {
QString typeName(Type t) {
    switch (t) {
        case Type::Rect:     return QStringLiteral("矩形");
        case Type::Ellipse:  return QStringLiteral("椭圆");
        case Type::Arrow:    return QStringLiteral("箭头");
        case Type::Line:     return QStringLiteral("直线");
        case Type::Freehand: return QStringLiteral("画笔");
        case Type::Text:     return QStringLiteral("文字");
    }
    return QStringLiteral("对象");
}
}  // namespace

AnnotationDialog::AnnotationDialog(const QImage& source, QWidget* parent)
    : QDialog(parent), m_source(source) {
    setObjectName(QStringLiteral("annotationDialog"));
    setWindowTitle(QStringLiteral("标注"));
    resize(1080, 700);

    auto* root = new QVBoxLayout(this);
    auto* body = new QHBoxLayout;
    root->addLayout(body, 1);

    m_canvas = new AnnotationCanvas(&m_doc, this);
    m_canvas->setBase(source);
    body->addWidget(m_canvas, 1);

    auto* panel = new QVBoxLayout;
    body->addLayout(panel);

    // —— 工具盘 ——
    panel->addWidget(new QLabel(QStringLiteral("工具"), this));
    m_toolGrp = new QButtonGroup(this);
    m_toolGrp->setExclusive(true);
    struct Tb { QString text, name; AnnotationCanvas::Tool tool; };
    const Tb tbs[] = {
        {QStringLiteral("选择"), QStringLiteral("anToolSelect"),  AnnotationCanvas::Tool::Select},
        {QStringLiteral("矩形"), QStringLiteral("anToolRect"),    AnnotationCanvas::Tool::Rect},
        {QStringLiteral("椭圆"), QStringLiteral("anToolEllipse"), AnnotationCanvas::Tool::Ellipse},
        {QStringLiteral("箭头"), QStringLiteral("anToolArrow"),   AnnotationCanvas::Tool::Arrow},
        {QStringLiteral("直线"), QStringLiteral("anToolLine"),    AnnotationCanvas::Tool::Line},
        {QStringLiteral("画笔"), QStringLiteral("anToolFree"),    AnnotationCanvas::Tool::Freehand},
        {QStringLiteral("文字"), QStringLiteral("anToolText"),    AnnotationCanvas::Tool::Text},
    };
    auto* toolGrid = new QGridLayout;
    int ti = 0;
    for (const Tb& t : tbs) {
        auto* b = new QPushButton(t.text, this);
        b->setObjectName(t.name);
        b->setCheckable(true);
        b->setCursor(Qt::PointingHandCursor);
        m_toolGrp->addButton(b);
        toolGrid->addWidget(b, ti / 4, ti % 4);
        ++ti;
        connect(b, &QPushButton::clicked, this, [this, tool = t.tool] {
            m_canvas->setTool(tool);
        });
    }
    panel->addLayout(toolGrid);

    // —— 颜色 ——
    panel->addSpacing(8);
    panel->addWidget(new QLabel(QStringLiteral("颜色"), this));
    m_colorGrp = new QButtonGroup(this);
    m_colorGrp->setExclusive(true);
    struct Cw { QColor c; QString name; };
    const Cw cws[] = {
        {QColor(220, 30, 30),  QStringLiteral("anColorRed")},
        {QColor(240, 140, 20), QStringLiteral("anColorOrange")},
        {QColor(245, 210, 30), QStringLiteral("anColorYellow")},
        {QColor(40, 180, 90),  QStringLiteral("anColorGreen")},
        {QColor(40, 120, 230), QStringLiteral("anColorBlue")},
        {QColor(245, 245, 245),QStringLiteral("anColorWhite")},
        {QColor(20, 20, 20),   QStringLiteral("anColorBlack")},
    };
    auto* colorRow = new QHBoxLayout;
    for (const Cw& c : cws) {
        auto* b = new QPushButton(this);
        b->setObjectName(c.name);
        b->setCheckable(true);
        b->setFixedSize(26, 26);
        b->setCursor(Qt::PointingHandCursor);
        b->setStyleSheet(QStringLiteral("background:%1;border-radius:5px;border:2px solid #2b3138;")
                             .arg(c.c.name()));
        m_colorGrp->addButton(b);
        colorRow->addWidget(b);
        connect(b, &QPushButton::clicked, this, [this, col = c.c] { m_canvas->setColor(col); });
    }
    colorRow->addStretch(1);
    panel->addLayout(colorRow);

    // —— 线宽 / 填充 ——
    panel->addSpacing(8);
    panel->addWidget(new QLabel(QStringLiteral("线宽"), this));
    m_width = new QSlider(Qt::Horizontal, this);
    m_width->setObjectName(QStringLiteral("anWidth"));
    m_width->setRange(1, 24);
    m_width->setValue(m_canvas->lineWidth());
    panel->addWidget(m_width);
    connect(m_width, &QSlider::valueChanged, this, [this](int v) { m_canvas->setLineWidth(v); });
    m_fill = new QCheckBox(QStringLiteral("填充（矩形/椭圆）"), this);
    m_fill->setObjectName(QStringLiteral("anFill"));
    panel->addWidget(m_fill);
    connect(m_fill, &QCheckBox::toggled, this, [this](bool on) { m_canvas->setFilled(on); });

    // —— 图层表 ——
    panel->addSpacing(8);
    auto* layerHead = new QHBoxLayout;
    layerHead->addWidget(new QLabel(QStringLiteral("标注图层"), this));
    layerHead->addStretch(1);
    m_count = new QLabel(this);
    m_count->setObjectName(QStringLiteral("anLayerCount"));
    layerHead->addWidget(m_count);
    panel->addLayout(layerHead);
    m_layerList = new QListWidget(this);
    m_layerList->setObjectName(QStringLiteral("anLayerList"));
    m_layerList->setMaximumHeight(180);
    panel->addWidget(m_layerList);
    auto* delBtn = new QPushButton(QStringLiteral("删除选中"), this);
    delBtn->setObjectName(QStringLiteral("anDeleteSel"));
    panel->addWidget(delBtn);
    panel->addStretch(1);

    connect(m_layerList, &QListWidget::currentItemChanged, this,
            [this](QListWidgetItem* cur, QListWidgetItem*) {
                if (cur) m_canvas->selectId(cur->data(Qt::UserRole).toInt());
            });
    connect(delBtn, &QPushButton::clicked, this, [this] { m_canvas->deleteSelected(); });

    // —— 页脚 ——
    auto* footer = new QHBoxLayout;
    auto* clear  = new QPushButton(QStringLiteral("清除全部"), this);
    clear->setObjectName(QStringLiteral("anClearAll"));
    auto* cancel = new QPushButton(QStringLiteral("取消"), this);
    cancel->setObjectName(QStringLiteral("anCancel"));
    auto* apply  = new QPushButton(QStringLiteral("应用"), this);
    apply->setObjectName(QStringLiteral("anApply"));
    apply->setDefault(true);
    footer->addWidget(clear);
    footer->addStretch(1);
    footer->addWidget(cancel);
    footer->addWidget(apply);
    root->addLayout(footer);
    connect(clear,  &QPushButton::clicked, this, [this] { clearAll(); });
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(apply,  &QPushButton::clicked, this, [this] { applyAndAccept(); });

    connect(m_canvas, &AnnotationCanvas::documentChanged, this, [this] { refreshLayers(); });
    connect(m_canvas, &AnnotationCanvas::textRequested, this, &AnnotationDialog::onTextRequested);

    if (auto* rectBtn = findChild<QPushButton*>(QStringLiteral("anToolRect")))
        rectBtn->setChecked(true);
    if (auto* redBtn = findChild<QPushButton*>(QStringLiteral("anColorRed")))
        redBtn->setChecked(true);
    refreshLayers();
}

void AnnotationDialog::onTextRequested(QPoint imagePoint) {
    bool ok = false;
    const QString text = QInputDialog::getText(this, QStringLiteral("文字标注"),
                                               QStringLiteral("内容:"), QLineEdit::Normal,
                                               QString(), &ok);
    if (!ok || text.isEmpty()) return;
    const int font = qMax(12, m_width->value() * 6);
    m_canvas->addText(imagePoint, text, font);
}

void AnnotationDialog::refreshLayers() {
    const int keep = m_canvas->selectedId();
    m_layerList->blockSignals(true);
    m_layerList->clear();
    const QList<int> ids = m_doc.idsByZ();          // 自底向上
    for (int i = ids.size() - 1; i >= 0; --i) {     // 顶层在前
        const int id = ids[i];
        const Item* it = m_doc.item(id);
        if (!it) continue;
        const int z = i + 1;
        auto* row = new QListWidgetItem(QStringLiteral("%1 · %2").arg(z).arg(typeName(it->type)));
        row->setData(Qt::UserRole, id);
        m_layerList->addItem(row);
        if (id == keep) m_layerList->setCurrentItem(row);
    }
    m_layerList->blockSignals(false);
    m_count->setText(QStringLiteral("%1").arg(m_doc.count()));
}

void AnnotationDialog::clearAll() {
    m_doc = Document{};
    m_canvas->clearSelection();
    m_canvas->update();
    refreshLayers();
}

void AnnotationDialog::applyAndAccept() {
    m_result = m_doc.flatten(m_source);
    accept();
}

}  // namespace annotation
