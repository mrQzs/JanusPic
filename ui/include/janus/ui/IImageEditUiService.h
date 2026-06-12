#pragma once

#include "janus/ui/janus_ui_export.h"

#include <QImage>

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
};

}  // namespace janus::ui
