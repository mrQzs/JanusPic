// 标注画布交互：拖拽绘制矩形/箭头/画笔落库、零尺寸丢弃、选择/移动/删除已有对象、
// 控件↔图像坐标映射。驱动鼠标断言文档内容。

#include "AnnotationCanvas.h"
#include "AnnotationDoc.h"

#include <QImage>
#include <QtTest>

using annotation::AnnotationCanvas;
using annotation::Document;
using annotation::Item;
using annotation::Type;
using Tool = annotation::AnnotationCanvas::Tool;

namespace {
QImage makeBase() {
    QImage img(64, 48, QImage::Format_ARGB32);
    img.fill(Qt::white);
    return img;
}
QPoint imgToWidget(const AnnotationCanvas& cv, const QImage& base, QPoint img) {
    const QRect dr = cv.displayRect();
    const double s = double(dr.width()) / base.width();
    return dr.topLeft() + QPoint(int(std::lround(img.x() * s)),
                                 int(std::lround(img.y() * s)));
}
void sendMouse(QWidget* w, QEvent::Type type, QPoint pos,
               Qt::MouseButton btn, Qt::MouseButtons btns) {
    QMouseEvent e(type, QPointF(pos), QPointF(pos), QPointF(w->mapToGlobal(pos)),
                  btn, btns, Qt::NoModifier);
    QCoreApplication::sendEvent(w, &e);
}
}  // namespace

class AnnotationCanvasTest : public QObject {
    Q_OBJECT
    QImage m_base = makeBase();
private:
    // 构造一个已曝光、有尺寸的画布（绑定外部文档）。
    void expose(AnnotationCanvas& cv) {
        cv.setBase(m_base);
        cv.resize(420, 360);
        cv.show();
        QVERIFY(QTest::qWaitForWindowExposed(&cv));
    }
private slots:
    void drawRectAddsItem();
    void drawArrowStoresTwoPoints();
    void freehandCollectsPath();
    void freehandShortStrokeKeepsEndpoint();
    void zeroSizeDragDiscarded();
    void selectMovesItem();
    void deleteSelectedRemovesItem();
    void widgetImageMappingClamps();
};

void AnnotationCanvasTest::drawRectAddsItem() {
    Document doc;
    AnnotationCanvas cv(&doc);
    expose(cv);
    cv.setTool(Tool::Rect);
    sendMouse(&cv, QEvent::MouseButtonPress,   imgToWidget(cv, m_base, {10, 10}), Qt::LeftButton, Qt::LeftButton);
    sendMouse(&cv, QEvent::MouseMove,          imgToWidget(cv, m_base, {40, 30}), Qt::NoButton,   Qt::LeftButton);
    sendMouse(&cv, QEvent::MouseButtonRelease, imgToWidget(cv, m_base, {40, 30}), Qt::LeftButton, Qt::NoButton);
    QCOMPARE(doc.count(), 1);
    const Item* it = doc.item(doc.idsByZ().first());
    QVERIFY(it);
    QCOMPARE(it->type, Type::Rect);
    QCOMPARE(it->points.size(), 2);
}

void AnnotationCanvasTest::drawArrowStoresTwoPoints() {
    Document doc;
    AnnotationCanvas cv(&doc);
    expose(cv);
    cv.setTool(Tool::Arrow);
    sendMouse(&cv, QEvent::MouseButtonPress,   imgToWidget(cv, m_base, {5, 5}),   Qt::LeftButton, Qt::LeftButton);
    sendMouse(&cv, QEvent::MouseButtonRelease, imgToWidget(cv, m_base, {50, 40}), Qt::LeftButton, Qt::NoButton);
    QCOMPARE(doc.count(), 1);
    const Item* it = doc.item(doc.idsByZ().first());
    QVERIFY(it && it->type == Type::Arrow && it->points.size() == 2);
}

void AnnotationCanvasTest::freehandCollectsPath() {
    Document doc;
    AnnotationCanvas cv(&doc);
    expose(cv);
    cv.setTool(Tool::Freehand);
    sendMouse(&cv, QEvent::MouseButtonPress,   imgToWidget(cv, m_base, {10, 10}), Qt::LeftButton, Qt::LeftButton);
    sendMouse(&cv, QEvent::MouseMove,          imgToWidget(cv, m_base, {20, 18}), Qt::NoButton,   Qt::LeftButton);
    sendMouse(&cv, QEvent::MouseMove,          imgToWidget(cv, m_base, {32, 28}), Qt::NoButton,   Qt::LeftButton);
    sendMouse(&cv, QEvent::MouseButtonRelease, imgToWidget(cv, m_base, {40, 36}), Qt::LeftButton, Qt::NoButton);
    QCOMPARE(doc.count(), 1);
    const Item* it = doc.item(doc.idsByZ().first());
    QVERIFY(it && it->type == Type::Freehand);
    QVERIFY(it->points.size() >= 2);
}

// Codex review P2 回归：画笔按下后无中间 move、直接在异处释放，仍应保留终点成笔。
void AnnotationCanvasTest::freehandShortStrokeKeepsEndpoint() {
    Document doc;
    AnnotationCanvas cv(&doc);
    expose(cv);
    cv.setTool(Tool::Freehand);
    sendMouse(&cv, QEvent::MouseButtonPress,   imgToWidget(cv, m_base, {10, 10}), Qt::LeftButton, Qt::LeftButton);
    sendMouse(&cv, QEvent::MouseButtonRelease, imgToWidget(cv, m_base, {30, 28}), Qt::LeftButton, Qt::NoButton);
    QCOMPARE(doc.count(), 1);
    const Item* it = doc.item(doc.idsByZ().first());
    QVERIFY(it && it->type == Type::Freehand);
    QVERIFY(it->points.size() >= 2);                   // 起点 + 释放终点
}

void AnnotationCanvasTest::zeroSizeDragDiscarded() {
    Document doc;
    AnnotationCanvas cv(&doc);
    expose(cv);
    cv.setTool(Tool::Rect);
    const QPoint w = imgToWidget(cv, m_base, {20, 20});
    sendMouse(&cv, QEvent::MouseButtonPress,   w, Qt::LeftButton, Qt::LeftButton);
    sendMouse(&cv, QEvent::MouseButtonRelease, w, Qt::LeftButton, Qt::NoButton);
    QCOMPARE(doc.count(), 0);
}

void AnnotationCanvasTest::selectMovesItem() {
    Document doc;
    Item rect;
    rect.type = Type::Rect;
    rect.fillMode = annotation::FillMode::Solid;                      // 填充：区域内可命中
    rect.points = {QPoint(10, 10), QPoint(50, 40)};
    const int id = doc.add(rect);
    AnnotationCanvas cv(&doc);
    expose(cv);
    cv.setTool(Tool::Select);
    sendMouse(&cv, QEvent::MouseButtonPress, imgToWidget(cv, m_base, {30, 25}), Qt::LeftButton, Qt::LeftButton);
    QCOMPARE(cv.selectedId(), id);
    sendMouse(&cv, QEvent::MouseMove,        imgToWidget(cv, m_base, {40, 33}), Qt::NoButton,   Qt::LeftButton);
    sendMouse(&cv, QEvent::MouseButtonRelease, imgToWidget(cv, m_base, {40, 33}), Qt::LeftButton, Qt::NoButton);
    QVERIFY(doc.item(id)->points.first() != QPoint(10, 10));   // 已平移
}

void AnnotationCanvasTest::deleteSelectedRemovesItem() {
    Document doc;
    Item rect;
    rect.type = Type::Rect;
    rect.fillMode = annotation::FillMode::Solid;
    rect.points = {QPoint(10, 10), QPoint(50, 40)};
    doc.add(rect);
    AnnotationCanvas cv(&doc);
    expose(cv);
    cv.setTool(Tool::Select);
    sendMouse(&cv, QEvent::MouseButtonPress, imgToWidget(cv, m_base, {30, 25}), Qt::LeftButton, Qt::LeftButton);
    QVERIFY(cv.selectedId() != -1);
    QVERIFY(cv.deleteSelected());
    QCOMPARE(doc.count(), 0);
}

void AnnotationCanvasTest::widgetImageMappingClamps() {
    Document doc;
    AnnotationCanvas cv(&doc);
    expose(cv);
    QCOMPARE(cv.widgetToImage(cv.displayRect().topLeft()), QPoint(0, 0));
    const QPoint br = cv.widgetToImage(cv.displayRect().bottomRight());
    QCOMPARE(br, QPoint(63, 47));                       // 钳制到 [0,w-1]×[0,h-1]
    QCOMPARE(cv.widgetToImage(QPoint(0, 0)), QPoint(0, 0));   // 控件左上（边距外）也钳到 0
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(AnnotationCanvas, AnnotationCanvasTest)
#include "AnnotationCanvasTest.moc"
