#pragma once

#include "BrowseModel.h"

#include <QString>
#include <QWidget>

class QLabel;
class QVBoxLayout;

namespace janus::ui {

// 右侧信息面板：展示焦点条目的预览 + 文件区 + 相机/EXIF 区 + 操作按钮。
class FileInfoPanel : public QWidget {
    Q_OBJECT
public:
    explicit FileInfoPanel(QWidget* parent = nullptr);

    void showEntry(const BrowseModel::Entry& entry);
    void clear();

signals:
    void openRequested(const QString& path);
    void editRequested(const QString& path);

private:
    QVBoxLayout* m_body = nullptr;
    QString      m_currentPath;
};

}  // namespace janus::ui
