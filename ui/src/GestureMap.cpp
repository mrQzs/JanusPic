#include "GestureMap.h"

#include "GestureActions.h"
#include "GestureRecognizer.h"

#include "janus/base/ConfigStore.h"

namespace janus::ui {

namespace {
constexpr const char* kMappingsKey    = "ui/gestures/mappings";
constexpr const char* kInitializedKey = "ui/gestures/initialized";
}  // namespace

GestureMap::GestureMap(janus::base::IConfigStore* config) : m_config(config) {
    reload();
}

QVector<QPair<QString, QString>> GestureMap::defaults() {
    return {
        {QStringLiteral("R"),  QStringLiteral("next")},
        {QStringLiteral("L"),  QStringLiteral("prev")},
        {QStringLiteral("U"),  QStringLiteral("zoom-in")},
        {QStringLiteral("D"),  QStringLiteral("zoom-out")},
        {QStringLiteral("DR"), QStringLiteral("close")},
        {QStringLiteral("UD"), QStringLiteral("refresh")},
        {QStringLiteral("RU"), QStringLiteral("rotate-cw")},
    };
}

void GestureMap::reload() {
    m_entries.clear();
    if (!m_config) return;
    if (!m_config->get(QLatin1String(kInitializedKey), false).toBool()) {
        // 首次运行:播默认并落盘(哨兵而非 mappings 键存在性,设计 T5)。
        m_entries = defaults();
        persist();
        return;
    }
    const QStringList raw =
        m_config->get(QLatin1String(kMappingsKey), QStringList{}).toStringList();
    for (const QString& line : raw) {
        const qsizetype eq = line.indexOf(QLatin1Char('='));   // 首个 =
        if (eq <= 0 || eq == line.size() - 1) continue;        // 缺=/空端
        const QString seq    = line.left(eq);
        const QString action = line.mid(eq + 1);
        if (!GestureRecognizer::isValidSequence(seq)) continue;
        if (!GestureActions::find(action)) continue;           // 未知动作
        if (!actionFor(seq).isEmpty()) continue;               // 重复:到先得
        m_entries.append({seq, action});
    }
}

QString GestureMap::actionFor(const QString& seq) const {
    for (const auto& e : m_entries)
        if (e.first == seq) return e.second;
    return {};
}

void GestureMap::set(const QString& seq, const QString& actionId) {
    if (!GestureRecognizer::isValidSequence(seq)) return;
    if (!GestureActions::find(actionId)) return;
    for (auto& e : m_entries) {
        if (e.first == seq) {   // 覆盖占用(录制对话框语义,设计 T7)
            e.second = actionId;
            persist();
            return;
        }
    }
    m_entries.append({seq, actionId});
    persist();
}

void GestureMap::remove(const QString& seq) {
    for (int i = 0; i < m_entries.size(); ++i) {
        if (m_entries.at(i).first == seq) {
            m_entries.removeAt(i);
            persist();
            return;
        }
    }
}

void GestureMap::resetToDefaults() {
    m_entries = defaults();
    persist();
}

void GestureMap::persist() {
    if (!m_config) return;
    QStringList out;
    out.reserve(m_entries.size());
    for (const auto& e : m_entries)
        out << (e.first + QLatin1Char('=') + e.second);
    m_config->set(QLatin1String(kMappingsKey), out);
    m_config->set(QLatin1String(kInitializedKey), true);
    m_config->sync();
}

}  // namespace janus::ui
