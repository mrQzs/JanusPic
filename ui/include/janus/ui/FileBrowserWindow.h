#pragma once

#include "janus/ui/janus_ui_export.h"

#include <QMainWindow>
#include <QString>

#include <memory>

namespace janus::core { class ICoreContext; }
class QCloseEvent;
class QHideEvent;
class QShowEvent;

namespace janus::ui {

class JANUS_UI_API FileBrowserWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit FileBrowserWindow(janus::core::ICoreContext* ctx, QWidget* parent = nullptr);
    ~FileBrowserWindow() override;

    void setDirectory(const QString& dir);
    // S16「使用 JanusPic 浏览」:文件夹直接进入;文件则进入所在文件夹,扫描完成后选中并滚到它。
    void revealPath(const QString& path);

signals:
    void openImageRequested(const QString& path);   // 双击图片/打开 → 交看图窗
    // F21 浏览器片4:归档内图片激活 → 交看图窗以 archive 上下文打开并定位
    //(id+displayPath 双凭,设计 §3.2/§4.4;组装层接 MainWindow::openPathInArchive)。
    void openArchiveImageRequested(const QString& archivePath, int naturalId,
                                   const QString& displayPath);
    // F27 片5:视频激活 → 交组装层以系统默认播放器打开(设计 §2-T6:
    // 看图窗不解视频;窗口自身不起进程,与 openImageRequested 同构)。
    void openVideoExternallyRequested(const QString& path);
    // F45: open focused image in a new viewer tab.
    void openImageInNewTabRequested(const QString& path);

protected:
    void closeEvent(QCloseEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void showEvent(QShowEvent* event) override;

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

}  // namespace janus::ui
