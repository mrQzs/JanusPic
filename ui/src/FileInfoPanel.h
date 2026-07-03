#pragma once

#include "BrowseModel.h"

#include <QString>
#include <QWidget>

class QLabel;
class QVBoxLayout;

namespace janus::ui {

class CullStore;

// 右侧信息面板：展示焦点条目的预览 + 文件区 + 评分星 + 相机/EXIF 区 + 操作按钮。
class FileInfoPanel : public QWidget {
    Q_OBJECT
public:
    explicit FileInfoPanel(QWidget* parent = nullptr);

    // B1b:评分存储(与对比选片同 key 的 CullStore,互通)。不拥有;
    // 未注入时评分行隐藏。
    void setCullStore(CullStore* store) { m_cull = store; }

    void showEntry(const BrowseModel::Entry& entry);
    void clear();

signals:
    void openRequested(const QString& path);
    void editRequested(const QString& path);

private:
    void rebuildStarsRow(QWidget* row, const QString& path);   // 按当前评分重绘 5 星

    QVBoxLayout* m_body = nullptr;
    QString      m_currentPath;
    CullStore*   m_cull = nullptr;   // B1b:评分读写(可空)
};

}  // namespace janus::ui
