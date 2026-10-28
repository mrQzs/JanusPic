#include "OcrSelectDialog.h"

#include "janus/core/ThemeTokens.h"
#include "janus/ui/IconRepository.h"

#include <QApplication>
#include <QClipboard>
#include <QFileDialog>
#include <QGraphicsPixmapItem>
#include <QGraphicsRectItem>
#include <QGraphicsScene>
#include <QGraphicsView>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMessageBox>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSaveFile>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <functional>

namespace janus::ocr {

namespace {

plugin::ThemeMode themeMode(const QWidget* w) {
    return w->palette().color(QPalette::Window).lightness() < 128 ? plugin::ThemeMode::Dark
                                                                  : plugin::ThemeMode::Light;
}

// 一行文字的框:没选中时描一圈强调色细框,选中后铺强调色淡底(设计 B4-T1)。
class LineBox final : public QGraphicsRectItem {
public:
    LineBox(const QRectF& rect, int index, const QColor& accent)
        : QGraphicsRectItem(rect), m_index(index), m_accent(accent) {
        setFlag(ItemIsSelectable);
    }
    int index() const { return m_index; }

    void paint(QPainter* p, const QStyleOptionGraphicsItem*, QWidget*) override {
        p->setRenderHint(QPainter::Antialiasing);
        QColor c = m_accent;
        if (isSelected()) {
            c.setAlpha(97);
            p->setPen(Qt::NoPen);
            p->setBrush(c);
        } else {
            c.setAlpha(140);
            QPen pen(c, 1.5);
            pen.setCosmetic(true);   // 缩放时框线粗细不变
            p->setPen(pen);
            p->setBrush(Qt::NoBrush);
        }
        p->drawRect(rect());
    }

private:
    int m_index;
    QColor m_accent;
};

// 画布:左键拖动框选,滚轮以指针为锚缩放,按住空格拖动平移;没手动缩放前随窗口适应。
class OcrCanvas final : public QGraphicsView {
public:
    OcrCanvas(QGraphicsScene* scene, QWidget* parent) : QGraphicsView(scene, parent) {
        setDragMode(RubberBandDrag);
        setRubberBandSelectionMode(Qt::IntersectsItemShape);
        setTransformationAnchor(AnchorUnderMouse);
        setRenderHint(QPainter::SmoothPixmapTransform);
        setFrameShape(QFrame::NoFrame);
    }

    std::function<void()> selectAll;
    std::function<void()> copy;

    void fitIfAuto() {
        if (m_auto && scene()) fitInView(scene()->sceneRect(), Qt::KeepAspectRatio);
    }

protected:
    void wheelEvent(QWheelEvent* e) override {
        const double factor = std::pow(1.0015, e->angleDelta().y());
        m_auto = false;
        scale(factor, factor);
    }
    void resizeEvent(QResizeEvent* e) override {
        QGraphicsView::resizeEvent(e);
        fitIfAuto();
    }
    void keyPressEvent(QKeyEvent* e) override {
        if (e->matches(QKeySequence::SelectAll) && selectAll) return selectAll();
        if (e->matches(QKeySequence::Copy) && copy) return copy();
        if (e->key() == Qt::Key_Space && !e->isAutoRepeat()) {
            setDragMode(ScrollHandDrag);
            return;
        }
        QGraphicsView::keyPressEvent(e);
    }
    void keyReleaseEvent(QKeyEvent* e) override {
        if (e->key() == Qt::Key_Space && !e->isAutoRepeat()) {
            setDragMode(RubberBandDrag);
            return;
        }
        QGraphicsView::keyReleaseEvent(e);
    }

private:
    bool m_auto = true;
};

QRectF lineBounds(const OcrLine& line) {
    QRectF r;
    for (const OcrWord& word : line.words) r = r.isNull() ? word.bounds : r.united(word.bounds);
    return r.isNull() ? r : r.adjusted(-2, -2, 2, 2);
}

}  // namespace

OcrSelectDialog::OcrSelectDialog(const QImage& image, const QVector<OcrLine>& lines, QWidget* parent)
    : QDialog(parent) {
    setObjectName(QStringLiteral("ocrSelectDialog"));
    setWindowTitle(qtTrId("在图上选择文字"));
    const int fh = fontMetrics().height();
    resize(fh * 64, fh * 40);
    const auto mode = themeMode(this);

    m_scene = new QGraphicsScene(this);
    auto* pixmap = m_scene->addPixmap(QPixmap::fromImage(image));
    pixmap->setTransformationMode(Qt::SmoothTransformation);
    const QColor accent = core::chromeColor(core::ChromeToken::AccentRing, mode);
    for (int i = 0; i < lines.size(); ++i) {
        const QRectF bounds = lineBounds(lines.at(i));
        if (!bounds.isNull()) m_scene->addItem(new LineBox(bounds, i, accent));
    }
    m_scene->setSceneRect(QRectF(QPointF(0, 0), QSizeF(image.size())));

    auto* canvas = new OcrCanvas(m_scene, this);
    canvas->setObjectName(QStringLiteral("ocrSelectCanvas"));
    canvas->setAccessibleName(qtTrId("在图上选择文字"));
    canvas->setBackgroundBrush(core::tokenColor(plugin::ThemeToken::Stage, mode));
    canvas->selectAll = [this] { selectAllLines(); };
    canvas->copy = [this] { copySelection(); };
    m_view = canvas;
    for (const OcrLine& line : lines) m_lineTexts << line.text;

    // 画布底部的提示条(设计 B4-T1):拖选 · Ctrl+A 全选 · Ctrl+C 复制。
    m_hint = new QLabel(m_view);
    m_hint->setObjectName(QStringLiteral("ocrSelectHint"));
    m_hint->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_hint->setTextFormat(Qt::RichText);
    const QString key = QStringLiteral(
        "<span style=\"font-family:'JetBrains Mono',Consolas;background:rgba(242,242,244,0.16);\">&nbsp;%1&nbsp;</span>");
    m_hint->setText(QStringLiteral("<b>%1</b>&nbsp;&nbsp;%2&nbsp;<span style=\"color:#A9ACB5;\">%3</span>"
                                   "&nbsp;&nbsp;%4&nbsp;<span style=\"color:#A9ACB5;\">%5</span>")
                        .arg(qtTrId("在图上拖动选择文字").toHtmlEscaped(), key.arg(QStringLiteral("Ctrl+A")),
                             qtTrId("全选").toHtmlEscaped(), key.arg(QStringLiteral("Ctrl+C")),
                             qtTrId("复制").toHtmlEscaped()));
    m_hint->setStyleSheet(QStringLiteral("QLabel#ocrSelectHint{background:rgba(18,20,23,0.85);color:#F2F2F4;"
                                         "border-radius:8px;padding:6px 12px;}"));

    auto* root = new QHBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    root->addWidget(m_view, 1);
    root->addWidget(buildPanel());

    connect(m_scene, &QGraphicsScene::selectionChanged, this, &OcrSelectDialog::onSelectionChanged);
    onSelectionChanged();
    m_view->setFocus();
}

OcrSelectDialog::~OcrSelectDialog() {
    // 场景是子对象,要等 QObject 析构才删;删框时它会发 selectionChanged,
    // 那时本类已析构完,槽不能再进来。
    m_scene->disconnect(this);
}

QWidget* OcrSelectDialog::buildPanel() {
    const int fh = fontMetrics().height();
    auto* panel = new QWidget(this);
    panel->setObjectName(QStringLiteral("ocrSelectPanel"));
    panel->setFixedWidth(fh * 17);
    auto* col = new QVBoxLayout(panel);
    col->setContentsMargins(qRound(fh * 0.9), qRound(fh * 0.9), qRound(fh * 0.9), qRound(fh * 0.9));
    col->setSpacing(qRound(fh * 0.55));

    auto* head = new QHBoxLayout;
    auto* title = new QLabel(qtTrId("选中的文字"), panel);
    QFont tf = title->font();
    tf.setWeight(QFont::DemiBold);
    title->setFont(tf);
    m_count = new QLabel(panel);
    m_count->setObjectName(QStringLiteral("ocrSelectCount"));
    m_count->setStyleSheet(QStringLiteral("color:%1;").arg(
        core::tokenColor(plugin::ThemeToken::TextFaint, themeMode(this)).name()));
    head->addWidget(title);
    head->addStretch(1);
    head->addWidget(m_count);
    col->addLayout(head);

    m_text = new QPlainTextEdit(panel);
    m_text->setObjectName(QStringLiteral("ocrSelectText"));
    m_text->setAccessibleName(qtTrId("选中的文字"));
    m_text->setPlaceholderText(qtTrId("在图上拖动选择文字"));
    col->addWidget(m_text, 1);

    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(qRound(fh * 0.4));
    m_copy = new QPushButton(qtTrId("复制"), panel);
    m_copy->setObjectName(QStringLiteral("ocrSelectCopy"));
    m_copy->setProperty("janusPrimary", true);
    m_copy->setAutoDefault(false);
    m_copy->setIcon(janus::ui::IconRepository::icon(QStringLiteral("copy"),
                                                    core::tokenColor(plugin::ThemeToken::TextOnAccent, themeMode(this)), 14));
    auto* all = new QPushButton(qtTrId("全选"), panel);
    all->setObjectName(QStringLiteral("ocrSelectAll"));
    all->setAutoDefault(false);
    m_save = new QPushButton(qtTrId("保存 TXT…"), panel);
    m_save->setObjectName(QStringLiteral("ocrSelectSave"));
    m_save->setAutoDefault(false);
    buttons->addWidget(m_copy);
    buttons->addWidget(all);
    buttons->addWidget(m_save);
    buttons->addStretch(1);
    col->addLayout(buttons);

    connect(m_copy, &QPushButton::clicked, this, &OcrSelectDialog::copySelection);
    connect(all, &QPushButton::clicked, this, &OcrSelectDialog::selectAllLines);
    connect(m_save, &QPushButton::clicked, this, &OcrSelectDialog::saveSelection);
    connect(m_text, &QPlainTextEdit::textChanged, this, [this] {
        const bool hasText = !m_text->toPlainText().trimmed().isEmpty();
        m_copy->setEnabled(hasText);
        m_save->setEnabled(hasText);
    });
    return panel;
}

QStringList OcrSelectDialog::selectedLines() const {
    QList<int> indices;
    for (QGraphicsItem* item : m_scene->selectedItems())
        indices << static_cast<LineBox*>(item)->index();
    std::sort(indices.begin(), indices.end());
    QStringList out;
    for (int i : indices) out << m_lineTexts.value(i);
    return out;
}

void OcrSelectDialog::selectAllLines() {
    const QSignalBlocker block(m_scene);   // 一次刷新右栏,不是每框一次
    for (QGraphicsItem* item : m_scene->items())
        if (item->flags() & QGraphicsItem::ItemIsSelectable) item->setSelected(true);
    onSelectionChanged();
}

void OcrSelectDialog::copySelection() {
    const QString text = m_text->toPlainText();
    if (!text.trimmed().isEmpty()) QApplication::clipboard()->setText(text);
}

void OcrSelectDialog::onSelectionChanged() {
    const QStringList lines = selectedLines();
    m_text->setPlainText(lines.join(QLatin1Char('\n')));
    m_count->setText(lines.isEmpty() ? QString() : qtTrId("%1 行").arg(lines.size()));
}

void OcrSelectDialog::saveSelection() {
    const QString path = QFileDialog::getSaveFileName(this, qtTrId("保存 OCR 文字"), QStringLiteral("ocr.txt"),
                                                      qtTrId("文本文件 (*.txt)"));
    if (path.isEmpty()) return;
    const QByteArray text = m_text->toPlainText().toUtf8();
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(text) != text.size() || !file.commit())
        QMessageBox::warning(this, qtTrId("保存 OCR 文字"), qtTrId("无法保存文件：%1").arg(path));
}

void OcrSelectDialog::resizeEvent(QResizeEvent* event) {
    QDialog::resizeEvent(event);
    placeHint();
}

void OcrSelectDialog::showEvent(QShowEvent* event) {
    QDialog::showEvent(event);
    static_cast<OcrCanvas*>(m_view)->fitIfAuto();
    placeHint();
}

void OcrSelectDialog::placeHint() {
    m_hint->adjustSize();
    m_hint->move(qMax(0, (m_view->width() - m_hint->width()) / 2),
                 qMax(0, m_view->height() - m_hint->height() - 14));
    m_hint->raise();
}

}  // namespace janus::ocr
