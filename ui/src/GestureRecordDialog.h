#pragma once

#include <QDialog>
#include <QPoint>
#include <QString>
#include <QVector>

class QComboBox;
class QLabel;
class QPushButton;

namespace janus::ui {

class GestureMap;
class RecordPad;

// F35 片4:录制手势对话框(设计 T7)。画板左键拖画 → 实时识别(**当前
// 灵敏度**,一审中7:录制 40 运行 64 会产出永远识别不出的映射)→ 动作
// 下拉(内置目录)→ 保存 = map->set(占用序列覆盖,行内文案明示)。
// Save 使能三条件:非空 ∧ 未 overflow ∧ 规范序列。
class GestureRecordDialog final : public QDialog {
    Q_OBJECT
public:
    GestureRecordDialog(GestureMap* map, int minSegPx,
                        QWidget* parent = nullptr);

    QString recordedSequence() const { return m_sequence; }
    // 测试缝:直喂点列(与画板鼠标路径共用 onStroke* 链)。
    Q_INVOKABLE void simulateStrokeForTest(const QVector<QPoint>& pts);

    QString selectedActionId() const;

private:
    friend class RecordPad;   // 画板回喂 onStrokeUpdated
    void onStrokeUpdated(const QString& seq, bool overflow);
    void onClear();
    void onSave();
    void refreshConflictAndSave();

    GestureMap*  m_map      = nullptr;
    int          m_minSeg   = 40;
    QString      m_sequence;
    bool         m_overflow = false;
    RecordPad*   m_pad      = nullptr;
    QLabel*      m_seqLabel = nullptr;
    QLabel*      m_conflict = nullptr;
    QComboBox*   m_action   = nullptr;
    QPushButton* m_save     = nullptr;
};

}  // namespace janus::ui
