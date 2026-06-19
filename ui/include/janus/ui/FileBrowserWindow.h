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

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

}  // namespace janus::ui
