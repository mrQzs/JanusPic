#include "janus/base/AutostartManager.h"

#include <QDir>
#include <QSettings>
#include <QStringList>

namespace janus::base {

namespace {

constexpr const char* kTrayStartArgs = "--tray-start";

#ifdef Q_OS_WIN
constexpr const char* kRunKey =
    R"(HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Run)";
#endif

struct ParsedCommand {
    QString exe;    // 引号解包后的 exe 路径原文
    QString args;   // 余下参数(trim 后)
};

// 头部带引号→取引号内为 exe;否则到第一个空格。注册表 Run 值的通行格式。
ParsedCommand parseCommand(const QString& command) {
    const QString t = command.trimmed();
    ParsedCommand out;
    if (t.startsWith(QLatin1Char('"'))) {
        const qsizetype close = t.indexOf(QLatin1Char('"'), 1);
        if (close < 0) { out.exe = t.mid(1); return out; }
        out.exe  = t.mid(1, close - 1);
        out.args = t.mid(close + 1).trimmed();
    } else {
        // 复核修正(片1低2):CreateProcess 按空白切模块名——tab 与空格同效,
        // 只认空格会把可正常启动的命令误判 StaleOrForeign。
        qsizetype sp = -1;
        for (qsizetype i = 0; i < t.size(); ++i) {
            if (t.at(i) == QLatin1Char(' ') || t.at(i) == QLatin1Char('\t')) {
                sp = i;
                break;
            }
        }
        if (sp < 0) { out.exe = t; return out; }
        out.exe  = t.left(sp);
        out.args = t.mid(sp + 1).trimmed();
    }
    return out;
}

// Windows 路径等价口径:分隔符统一 + cleanPath + 大小写折叠。
QString normalizedExe(const QString& exe) {
    return QDir::cleanPath(QDir::fromNativeSeparators(exe.trimmed())).toLower();
}

// 参数等价口径:空白折叠成单空格(引号内空格不考虑——本命令无带空格参数)。
QString normalizedArgs(const QString& args) {
    return args.simplified();
}

}  // namespace

AutostartManager::AutostartManager(QString valueName, QString appPath,
                                   SettingsFactory factory)
    : m_valueName(std::move(valueName)),
      m_appPath(std::move(appPath)),
      m_factory(std::move(factory)) {}

std::unique_ptr<QSettings> AutostartManager::openStore() const {
    if (m_factory) return m_factory();
#ifdef Q_OS_WIN
    return std::make_unique<QSettings>(QString::fromLatin1(kRunKey),
                                       QSettings::NativeFormat);
#else
    return {};   // 非 Windows 无缺省后端:一切操作按 Absent/false
#endif
}

QString AutostartManager::buildCommand(const QString& exePath) {
    return QLatin1Char('"') + QDir::toNativeSeparators(exePath)
        + QStringLiteral("\" ") + QLatin1String(kTrayStartArgs);
}

bool AutostartManager::commandsEquivalent(const QString& a, const QString& b) {
    const ParsedCommand pa = parseCommand(a);
    const ParsedCommand pb = parseCommand(b);
    return normalizedExe(pa.exe) == normalizedExe(pb.exe)
        && normalizedArgs(pa.args) == normalizedArgs(pb.args);
}

AutostartManager::Status AutostartManager::status() const {
    // 复核修正(片1低1):存在性以 contains 判——空串值(存在但空)是残留
    // 而非 Absent,否则设置页不给「清除」入口且删除校验可假成功。
    auto store = openStore();
    if (!store || !store->contains(m_valueName)) return Status::Absent;
    const QString value = store->value(m_valueName).toString();
    return commandsEquivalent(value, buildCommand(m_appPath))
        ? Status::EnabledHere
        : Status::StaleOrForeign;
}

QString AutostartManager::registeredCommand() const {
    auto store = openStore();
    if (!store) return {};
    return store->value(m_valueName).toString();
}

bool AutostartManager::setEnabled(bool on) {
    auto store = openStore();
    if (!store) return false;
    if (on) {
        store->setValue(m_valueName, buildCommand(m_appPath));
    } else {
        store->remove(m_valueName);
    }
    store->sync();
    if (store->status() != QSettings::NoError) return false;
    // 写后回读校验:组策略锁 Run 键时 setValue 可能静默失败(设计 T6)。
    // 删除校验用 contains(片1低1:空串值残留会让 isEmpty 假报成功)。
    auto check = openStore();
    if (!check) return false;
    return on ? commandsEquivalent(check->value(m_valueName).toString(),
                                   buildCommand(m_appPath))
              : !check->contains(m_valueName);
}

bool AutostartManager::clearStaleEntry() {
    auto store = openStore();
    if (!store) return false;
    store->remove(m_valueName);
    store->sync();
    auto check = openStore();
    return check && !check->contains(m_valueName);
}

}  // namespace janus::base
