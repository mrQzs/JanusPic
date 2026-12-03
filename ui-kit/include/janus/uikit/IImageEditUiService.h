#pragma once

#include "janus/core/EditorSession.h"

#include <QImage>
#include <QRect>
#include <QVariantMap>

#include <functional>

class QWidget;

namespace janus::uikit {

// P11+ 编辑类插件的显示图通道：读取当前显示图、用编辑结果替换显示
// （仅内存，不写盘；替换后 快速另存为/安全另存为 自动保存编辑后像素）。
class IImageEditUiService {
public:
    static constexpr const char* kInterfaceId = "janus.uikit.IImageEditUiService";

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

    // 登记编辑对话框。新品牌每套主题只有一个强调族，打开编辑工具不换色
    // （简报 §2.8 C），本调用不再切换主题强调族；保留供插件 ABI 兼容。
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
    // B6-06:下一次 beginRegionSelection 的画布提示——动作名、一句说明、图标 id
    // 与选框样式(0 裁剪 / 1 标记 / 2 标注)。ABI 追加:保持尾部,名字独立
    // (MSVC 同名重载在虚表里归组);默认不做事。
    virtual void setRegionSelectionHint(const QString& action, const QString& hint,
                                        const QString& iconId, int style) {
        (void)action; (void)hint; (void)iconId; (void)style;
    }
    // B7-T4 编辑记录(ABI 追加,保持尾部):
    // 像素步骤——同 applyImage(expected),带上编辑记录里显示的名字和明细。
    virtual bool applyRaster(const QImage& image, const QString& title, const QString& detail,
                             const janus::core::EditorVersion& expected) {
        (void)title; (void)detail;
        return applyImage(image, expected);
    }
    // 参数步骤——插件已按 params 用同一引擎算好 result;宿主记成可「调整…」的一步。
    // opId 必须已经注册到 IEditOperationRegistry;没注册就按像素步骤记。
    virtual bool applyOperation(const QString& opId, const QVariantMap& params, const QImage& result,
                                const janus::core::EditorVersion& expected) {
        (void)opId; (void)params;
        return applyImage(result, expected);
    }
};

}  // namespace janus::uikit
