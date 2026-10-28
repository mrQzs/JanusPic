#pragma once

#include "OcrEngine.h"

#include <QDialog>
#include <QStringList>

class QGraphicsScene;
class QGraphicsView;
class QLabel;
class QPlainTextEdit;
class QPushButton;

namespace janus::ocr {

// B4-T1 在画布上直接框选文字:原图上叠识别出的行框(坐标与原图一一对应,缩放、平移
// 跟着走)。拖动框选、单击选一行、Ctrl+A 全选、Ctrl+C 复制;右栏列出选中的文字,
// 可以改了再复制或存成 TXT。
class OcrSelectDialog final : public QDialog {
    Q_OBJECT
public:
    OcrSelectDialog(const QImage& image, const QVector<OcrLine>& lines, QWidget* parent = nullptr);
    ~OcrSelectDialog() override;

    QStringList selectedLines() const;   // 按识别顺序(阅读顺序)
    QGraphicsView* canvas() const { return m_view; }

public slots:
    void selectAllLines();
    void copySelection();

protected:
    void resizeEvent(QResizeEvent* event) override;
    void showEvent(QShowEvent* event) override;

private:
    QWidget* buildPanel();
    void onSelectionChanged();
    void saveSelection();
    void placeHint();

    QGraphicsScene* m_scene = nullptr;
    QGraphicsView*  m_view = nullptr;
    QLabel*         m_hint = nullptr;
    QLabel*         m_count = nullptr;
    QPlainTextEdit* m_text = nullptr;
    QPushButton*    m_copy = nullptr;
    QPushButton*    m_save = nullptr;
    QStringList     m_lineTexts;
};

}  // namespace janus::ocr
