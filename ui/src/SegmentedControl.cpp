#include "SegmentedControl.h"

#include <QButtonGroup>
#include <QHBoxLayout>
#include <QPushButton>

namespace janus::ui {

SegmentedControl::SegmentedControl(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("segmentedControl"));
    m_layout = new QHBoxLayout(this);
    m_layout->setContentsMargins(0, 0, 0, 0);
    m_layout->setSpacing(0);                 // 段间无缝拼接
    m_group = new QButtonGroup(this);
    m_group->setExclusive(true);
    // 仅在索引真正变化时发信号:点击已选中段不重复通知(与 setCurrentIndex 一致)。
    connect(m_group, &QButtonGroup::idClicked, this, [this](int id) {
        if (id == m_current) return;
        m_current = id;
        emit currentIndexChanged(id);
    });
}

void SegmentedControl::setSegments(const QStringList& labels) {
    const int prev = m_current;
    // 清空旧按钮。
    const auto buttons = m_group->buttons();
    for (QAbstractButton* b : buttons) {
        m_group->removeButton(b);
        m_layout->removeWidget(b);
        delete b;   // 同步销毁:避免 deleteLater 期间旧按钮残留可见、与新段重叠
    }
    m_current = -1;
    const int n = int(labels.size());
    for (int i = 0; i < n; ++i) {
        auto* b = new QPushButton(labels.at(i), this);
        b->setCheckable(true);
        // Codex 复核修正(中1):autoExclusive 让读屏拿到互斥单选组语义
        // (QButtonGroup 已保运行时互斥,此处只为无障碍角色)。
        b->setAutoExclusive(true);
        b->setCursor(Qt::PointingHandCursor);
        b->setProperty("janusSegment", true);       // 供全局主题 QSS 取强调色
        b->setProperty("janusSegmentPos",            // 首/中/尾/独段,供圆角样式
                       n == 1            ? QStringLiteral("only")
                       : i == 0          ? QStringLiteral("first")
                       : i == n - 1      ? QStringLiteral("last")
                                         : QStringLiteral("mid"));
        // 不写死宽度:按钮按文本自适应定宽(随字体/DPI 缩放);内边距/配色由全局主题 QSS。
        m_group->addButton(b, i);
        m_layout->addWidget(b);
    }
    if (n > 0) setCurrentIndex(0);
    else if (prev != -1) emit currentIndexChanged(-1);   // 清空:索引变为 -1,通知消费者
}

int SegmentedControl::count() const { return int(m_group->buttons().size()); }

void SegmentedControl::setSegmentEnabled(int index, bool enabled) {
    if (QAbstractButton* b = m_group->button(index)) b->setEnabled(enabled);
}

bool SegmentedControl::isSegmentEnabled(int index) const {
    QAbstractButton* b = m_group->button(index);
    return b && b->isEnabled();
}

int SegmentedControl::currentIndex() const { return m_current; }

void SegmentedControl::setCurrentIndex(int index) {
    if (index == m_current) return;
    if (index == -1) {
        // F04 确认轮:-1=清除选中(如倍率被程序设为非档位值,分段不得
        // 停留在陈旧高亮)。互斥组不许直接取消勾选:临时解除互斥逐一清。
        m_group->setExclusive(false);
        for (QAbstractButton* b : m_group->buttons()) {
            b->setAutoExclusive(false);
            b->setChecked(false);
            b->setAutoExclusive(true);
        }
        m_group->setExclusive(true);
        m_current = -1;
        emit currentIndexChanged(-1);
        return;
    }
    QAbstractButton* b = m_group->button(index);
    if (!b) return;
    b->setChecked(true);
    m_current = index;
    emit currentIndexChanged(index);
}

}  // namespace janus::ui
