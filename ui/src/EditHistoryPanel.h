#pragma once

#include "janus/core/EditRecord.h"

#include <QFrame>
#include <functional>

class QLabel;
class QVBoxLayout;

namespace janus::ui {

// B7-T4 编辑记录面板(设计稿「编辑记录」抽屉):每步一张卡片——序号、标题、明细、「调整…」;
// 像素步骤淡显并写「像素级操作，只能整体撤销」。右键:停用 / 启用、删除此步。
class EditHistoryPanel final : public QFrame {
    Q_OBJECT
public:
    explicit EditHistoryPanel(QWidget* parent = nullptr);

    // adjustable(i):这一步能「调整…」(参数步骤且操作已注册);missing(i):所需插件缺席。
    void setSteps(const QVector<core::EditStep>& steps, const QString& fileName,
                  const std::function<bool(int)>& adjustable, const std::function<bool(int)>& missing);
    int stepCount() const { return m_count; }

signals:
    void adjustRequested(int index);
    void toggleRequested(int index);
    void deleteRequested(int index);
    void revertRequested();
    void closeRequested();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    QLabel* m_file = nullptr;
    QWidget* m_list = nullptr;
    QVBoxLayout* m_listLayout = nullptr;
    QLabel* m_empty = nullptr;
    int m_count = 0;
};

}  // namespace janus::ui
