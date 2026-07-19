#pragma once

#include "janus/base/janus_base_export.h"

#include <QString>

#include <functional>
#include <memory>

class QSettings;

namespace janus::base {

// F14:开机自启管理器——HKCU …\CurrentVersion\Run 写
// `"<exe>" --tray-start`(引号防空格路径,参数=静默驻留启动)。
//
// 三态模型(设计 T6):值不存在 Absent;整命令规范化后与当前 exe 的
// buildCommand 精确等价 EnabledHere;值存在但不等价 StaleOrForeign
// (挪目录残留/其它写入者)——残留≠启用,设置页可显式清除或覆写修复。
//
// 注册表为唯一真源(不落 config 镜像,防双源分叉);写后回读校验,
// 组策略锁定等静默失败如实返回 false。
//
// 可测缝:构造收 QSettings 工厂——缺省产 HKCU Run 键 NativeFormat;
// 单测注入临时 ini;NativeFormat 真回环走 HKCU\Software\JanusPicTest
// 临时子键(永不碰真 Run 键)。
class JANUS_BASE_API AutostartManager {
public:
    using SettingsFactory = std::function<std::unique_ptr<QSettings>()>;
    enum class Status { Absent, EnabledHere, StaleOrForeign };

    // valueName:Run 键下的值名(产品用 "JanusPic");appPath:登记的 exe
    // 路径(产品传 applicationFilePath)。factory 为空时用缺省注册表后端
    // (非 Windows 上缺省后端不可用,一切操作按 Absent/false 处理)。
    AutostartManager(QString valueName, QString appPath,
                     SettingsFactory factory = {});

    Status  status() const;
    bool    isEnabled() const { return status() == Status::EnabledHere; }
    // on=写当前命令(写后回读校验,失败 false);off=删值(回读确认)。
    bool    setEnabled(bool on);
    // 显式删值(设置页 StaleOrForeign 态的「清除」钮;任何状态下均删)。
    bool    clearStaleEntry();
    QString registeredCommand() const;   // 现值原文(诊断/测试);无值为空

    // `"C:\dir\JanusPic.exe" --tray-start`(原生分隔符,恒引号)。
    static QString buildCommand(const QString& exePath);
    // 归一化整命令比较:exe 部分引号解包/分隔符统一/cleanPath/大小写不
    // 敏感;参数部分空白折叠后精确相等(缺 --tray-start 或多余参数都不算
    // 等价——设置态必须等于实际启动行为)。
    static bool commandsEquivalent(const QString& a, const QString& b);

private:
    std::unique_ptr<QSettings> openStore() const;

    QString         m_valueName;
    QString         m_appPath;
    SettingsFactory m_factory;
};

}  // namespace janus::base
