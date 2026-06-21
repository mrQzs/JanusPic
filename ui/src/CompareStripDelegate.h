#pragma once

#include <QStyledItemDelegate>

namespace janus::ui {

class CompareController;
class CullStore;
class ThumbnailModel;

// 对比选片胶片条徽标：在缩略图上叠槽位字母 + 裁决色点 + 最佳 + 评分。只读。
class CompareStripDelegate : public QStyledItemDelegate {
    Q_OBJECT
public:
    CompareStripDelegate(CompareController* ctrl, CullStore* cull,
                         ThumbnailModel* model, QObject* parent = nullptr);
    void paint(QPainter* p, const QStyleOptionViewItem& opt, const QModelIndex& idx) const override;

private:
    CompareController* m_ctrl = nullptr;
    CullStore*         m_cull = nullptr;
    ThumbnailModel*    m_model = nullptr;
};

}  // namespace janus::ui
