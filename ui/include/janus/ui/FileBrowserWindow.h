#pragma once

#include "janus/ui/janus_ui_export.h"

#include <QMainWindow>
#include <QString>

#include <memory>

namespace janus::core { class ICoreContext; }

namespace janus::ui {

class JANUS_UI_API FileBrowserWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit FileBrowserWindow(janus::core::ICoreContext* ctx, QWidget* parent = nullptr);
    ~FileBrowserWindow() override;

    void setDirectory(const QString& dir);

signals:
    void openImageRequested(const QString& path);   // 双击图片/打开 → 交看图窗
    // F21 浏览器片4:归档内图片激活 → 交看图窗以 archive 上下文打开并定位
    //(id+displayPath 双凭,设计 §3.2/§4.4;组装层接 MainWindow::openPathInArchive)。
    void openArchiveImageRequested(const QString& archivePath, int naturalId,
                                   const QString& displayPath);

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

}  // namespace janus::ui
