#pragma once

#include "janus/ui/janus_ui_export.h"

#include <QImage>
#include <QRect>

#include <functional>

namespace janus::ui {

// P11+ 编辑类插件的显示图通道：读取当前显示图、用编辑结果替换显示
// （仅内存，不写盘；替换后 快速另存为/安全另存为 自动保存编辑后像素）。
class JANUS_UI_API IImageEditUiService {
public:
    virtual ~IImageEditUiService() = default;

    // 当前显示的源图（动画时为当前帧）；无打开文档返回空图。
    virtual QImage currentImage() const = 0;

    // 用编辑结果替换当前显示图。空图或无打开文档返回 false。
    virtual bool applyImage(const QImage& image) = 0;

    // P11 切片 3：进入交互式矩形区域圈选（aspectRatio>0 锁定屏幕纵横比）。
    // 裁剪/马赛克等编辑共用：用户松开后以源图坐标矩形回调；Esc 取消回调空 QRect。
    // 无打开文档、已有圈选会话或回调为空时返回 false。
    virtual bool beginRegionSelection(double aspectRatio,
                                      std::function<void(const QRect&)> done) = 0;
};

}  // namespace janus::ui
