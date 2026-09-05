#pragma once

#include "janus/ui/janus_ui_export.h"
#include "janus/core/EditorSession.h"

#include <QImage>
#include <QRect>

#include <functional>

class QWidget;

namespace janus::ui {

// P11+ 编辑类插件的显示图通道：读取当前显示图、用编辑结果替换显示
// （仅内存，不写盘；替换后 快速另存为/安全另存为 自动保存编辑后像素）。
class JANUS_UI_API IImageEditUiService {
public:
    virtual ~IImageEditUiService() = default;

    // 当前显示的源图（动画时为当前帧）；无打开文档返回空图。
    virtual QImage currentImage() const = 0;

    // Immediate GUI-only compatibility entry. Dialogs/workers MUST use the
    // versioned overload below; an unversioned result has no source identity.
    virtual bool applyImage(const QImage& image) = 0;

    // P11 切片 3：进入交互式矩形区域圈选（aspectRatio>0 锁定屏幕纵横比）。
    // 裁剪/马赛克等编辑共用：用户松开后以源图坐标矩形回调；Esc 取消回调空 QRect。
    // 无打开文档、已有圈选会话或回调为空时返回 false。
    virtual bool beginRegionSelection(double aspectRatio,
                                      std::function<void(const QRect&)> done) = 0;

    // 片2「一体两面」：登记编辑对话框——任一登记窗口可见期间，应用主色
    // 切品红编辑态（ThemeAccent::Editor），全部关闭/销毁后回看图青（Viewer）。
    // 空指针忽略；重复登记幂等。ABI 追加：保持尾部。
    virtual void adoptEditorDialog(QWidget* dialog) = 0;

    // ABI 2.3: capture once before a dialog/worker starts. Only value snapshots
    // cross threads; validation and application both run on the GUI thread.
    // Pauses a playing animation at the captured frame (playback can be resumed
    // via its controls); currentImage() remains a non-pausing read operation.
    virtual janus::core::EditorSnapshot captureSnapshot() const = 0;
    virtual bool isCurrent(const janus::core::EditorVersion& expected) const = 0;
    virtual bool applyImage(const QImage& image,
                            const janus::core::EditorVersion& expected) = 0;
    // Plugin-specific undo/redo entry points share the same editor history.
    virtual bool undo() = 0;
    virtual bool redo() = 0;
};

}  // namespace janus::ui
