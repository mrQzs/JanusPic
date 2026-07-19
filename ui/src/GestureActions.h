#pragma once

#include <QString>
#include <QVector>

namespace janus::ui {

// F35 片1:手势内置动作目录(设计 T2)。
//
// 动作 id 是**持久化标识**(GestureMap 存 "SEQ=action"),必须跨版本稳定;
// 内建动作没有稳定的 CommandRegistry id(命令面板是菜单扫描合成),故用
// 本目录。id 不含 ':'——未来 "command:<id>" 前缀可无冲突扩展。
// 派发映射(id→槽/守卫函数)在 MainWindow 侧(片5)。
struct GestureActionInfo {
    QString id;       // 稳定持久 id("next")
    QString title;    // 呈现名(「下一张」,HUD/设置列表/录制下拉)
    QString iconId;   // IconRepository 图标 id
};

namespace GestureActions {
const QVector<GestureActionInfo>& all();
const GestureActionInfo* find(const QString& id);   // 未知返 nullptr
}  // namespace GestureActions

}  // namespace janus::ui
