#include "GestureActions.h"

namespace janus::ui::GestureActions {

const QVector<GestureActionInfo>& all() {
    // 顺序即录制下拉呈现序(高频导航在前);默认 7 映射的动作全在册。
    static const QVector<GestureActionInfo> kCatalog = {
        {QStringLiteral("next"),       QStringLiteral("下一张"),     QStringLiteral("next")},
        {QStringLiteral("prev"),       QStringLiteral("上一张"),     QStringLiteral("prev")},
        {QStringLiteral("zoom-in"),    QStringLiteral("放大"),       QStringLiteral("zoom-in")},
        {QStringLiteral("zoom-out"),   QStringLiteral("缩小"),       QStringLiteral("zoom-out")},
        {QStringLiteral("fit"),        QStringLiteral("适应窗口"),   QStringLiteral("fit")},
        {QStringLiteral("rotate-cw"),  QStringLiteral("顺时针旋转"), QStringLiteral("rotate-cw")},
        {QStringLiteral("rotate-ccw"), QStringLiteral("逆时针旋转"), QStringLiteral("rotate-ccw")},
        {QStringLiteral("fullscreen"), QStringLiteral("全屏"),       QStringLiteral("fullscreen")},
        {QStringLiteral("refresh"),    QStringLiteral("刷新 / 重载"), QStringLiteral("refresh")},
        {QStringLiteral("close"),      QStringLiteral("关闭图片"),   QStringLiteral("close")},
        {QStringLiteral("delete"),     QStringLiteral("删除图片"),   QStringLiteral("trash")},
    };
    return kCatalog;
}

const GestureActionInfo* find(const QString& id) {
    for (const auto& info : all())
        if (info.id == id) return &info;
    return nullptr;
}

}  // namespace janus::ui::GestureActions
