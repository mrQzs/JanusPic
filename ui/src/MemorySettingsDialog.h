#pragma once

#include <QDialog>
#include <QString>

class QRadioButton;
class QSpinBox;

namespace janus::ui {

// 内存优化设置：3 预设 + 自定义；返回 preset/budgetMB/maxMP。
class MemorySettingsDialog : public QDialog {
    Q_OBJECT
public:
    explicit MemorySettingsDialog(QWidget* parent = nullptr);

    void    setValues(const QString& preset, int budgetMB, int maxMP);
    QString preset()   const;   // "low" | "balanced" | "performance" | "custom"
    int     budgetMB() const;
    int     maxMP()    const;

private:
    void syncEnabled();

    QRadioButton* m_low         = nullptr;
    QRadioButton* m_balanced    = nullptr;
    QRadioButton* m_performance = nullptr;
    QRadioButton* m_custom      = nullptr;
    QSpinBox*     m_budget      = nullptr;
    QSpinBox*     m_maxmp       = nullptr;
};

}  // namespace janus::ui
