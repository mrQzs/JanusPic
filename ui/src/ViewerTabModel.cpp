#include "ViewerTabModel.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonValue>

#include <algorithm>
#include <cmath>

namespace janus::ui {

ViewerTabModel::ViewerTabModel() {
    ViewerTabState initial;
    initial.id = nextId();
    m_tabs.push_back(std::move(initial));
    m_activeIndex = 0;
}

quint64 ViewerTabModel::activeId() const noexcept {
    return m_tabs.at(static_cast<std::size_t>(m_activeIndex)).id;
}

ViewerTabState& ViewerTabModel::activeTab() {
    return m_tabs.at(static_cast<std::size_t>(m_activeIndex));
}

const ViewerTabState& ViewerTabModel::activeTab() const {
    return m_tabs.at(static_cast<std::size_t>(m_activeIndex));
}

ViewerTabState* ViewerTabModel::tabAt(int index) {
    if (index < 0 || index >= count()) return nullptr;
    return &m_tabs.at(static_cast<std::size_t>(index));
}

const ViewerTabState* ViewerTabModel::tabAt(int index) const {
    if (index < 0 || index >= count()) return nullptr;
    return &m_tabs.at(static_cast<std::size_t>(index));
}

int ViewerTabModel::indexOfId(quint64 id) const noexcept {
    if (id == 0) return -1;
    for (int i = 0; i < count(); ++i)
        if (m_tabs.at(static_cast<std::size_t>(i)).id == id) return i;
    return -1;
}

QString ViewerTabModel::normalizedPathKey(const QString& path) {
    if (path.isEmpty()) return {};
    const QString cleaned = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
#ifdef Q_OS_WIN
    return cleaned.toCaseFolded();
#else
    return cleaned;
#endif
}

int ViewerTabModel::findByPath(const QString& path) const {
    const QString needle = normalizedPathKey(path);
    if (needle.isEmpty()) return -1;
    for (int i = 0; i < count(); ++i) {
        const auto& tab = m_tabs.at(static_cast<std::size_t>(i));
        if (tab.isBlank()) continue;
        const QString candidate = tab.isArchive ? tab.archivePath : tab.path;
        if (!candidate.isEmpty() && normalizedPathKey(candidate) == needle)
            return i;
        if (!tab.activeFilePath.isEmpty() && normalizedPathKey(tab.activeFilePath) == needle)
            return i;
    }
    return -1;
}

int ViewerTabModel::addTab(ViewerTabState initial, bool activate) {
    if (count() >= kMaxTabs) return -1;
    initial.id = nextId();
    m_tabs.push_back(std::move(initial));
    const int inserted = count() - 1;
    if (activate) m_activeIndex = inserted;
    return inserted;
}

bool ViewerTabModel::setActiveIndex(int index) {
    if (index < 0 || index >= count() || index == m_activeIndex) return false;
    m_activeIndex = index;
    return true;
}

bool ViewerTabModel::moveTab(int from, int to) {
    if (from < 0 || from >= count() || to < 0 || to >= count() || from == to)
        return false;
    const quint64 active = activeId();
    auto moved = std::move(m_tabs.at(static_cast<std::size_t>(from)));
    m_tabs.erase(m_tabs.begin() + from);
    m_tabs.insert(m_tabs.begin() + to, std::move(moved));
    const int newActive = indexOfId(active);
    m_activeIndex = (newActive >= 0) ? newActive : 0;
    return true;
}

bool ViewerTabModel::removeTab(int index) {
    if (index < 0 || index >= count()) return false;
    if (count() == 1) {
        ViewerTabState blank;
        blank.id = nextId();
        m_tabs[0] = std::move(blank);
        m_activeIndex = 0;
        return true;
    }
    m_tabs.erase(m_tabs.begin() + index);
    if (index < m_activeIndex) {
        --m_activeIndex;
    } else if (m_activeIndex >= count()) {
        m_activeIndex = count() - 1;
    }
    return true;
}

QList<int> ViewerTabModel::dirtyTabIndices(int excludeIndex) const {
    QList<int> out;
    for (int i = 0; i < count(); ++i) {
        if (i == excludeIndex) continue;
        if (m_tabs.at(static_cast<std::size_t>(i)).dirty) out << i;
    }
    return out;
}

QJsonObject ViewerTabModel::toSessionJson() const {
    QJsonArray array;
    int persistedActive = 0;
    bool activeMapped = false;
    for (int i = 0; i < count(); ++i) {
        const auto& tab = m_tabs.at(static_cast<std::size_t>(i));
        const QString persistedPath = tab.isArchive ? tab.archivePath : tab.path;
        if (persistedPath.isEmpty()) continue;
        if (i == m_activeIndex) {
            persistedActive = array.size();
            activeMapped = true;
        }
        QJsonObject item;
        item.insert(QStringLiteral("path"), persistedPath);
        if (tab.hasViewState && tab.zoom > 0.0 && std::isfinite(tab.zoom)) {
            item.insert(QStringLiteral("zoom"), tab.zoom);
            item.insert(QStringLiteral("rotation"), tab.rotation);
            item.insert(QStringLiteral("flipH"), tab.flipH);
            item.insert(QStringLiteral("flipV"), tab.flipV);
        }
        if (tab.page > 0) item.insert(QStringLiteral("page"), tab.page);
        array.append(item);
    }
    QJsonObject root;
    root.insert(QStringLiteral("tabs"), array);
    root.insert(QStringLiteral("activeIndex"), activeMapped ? persistedActive : 0);
    return root;
}

PersistedTabSession ViewerTabModel::fromSessionJson(const QJsonObject& obj) {
    PersistedTabSession out;
    const QJsonArray array = obj.value(QStringLiteral("tabs")).toArray();
    for (const QJsonValue& val : array) {
        if (out.tabs.size() >= kMaxTabs) break;
        if (!val.isObject()) continue;
        const QJsonObject item = val.toObject();
        const QString path = item.value(QStringLiteral("path")).toString().trimmed();
        if (path.isEmpty()) continue;
        PersistedTabEntry entry;
        entry.path = path;
        const double z = item.value(QStringLiteral("zoom")).toDouble(0.0);
        entry.zoom = (std::isfinite(z) && z > 0.0) ? z : 0.0;
        const int rot = item.value(QStringLiteral("rotation")).toInt(0);
        entry.rotation = ((rot % 360) + 360) % 360;
        if (entry.rotation != 0 && entry.rotation != 90
            && entry.rotation != 180 && entry.rotation != 270) {
            entry.rotation = 0;
        }
        entry.flipH = item.value(QStringLiteral("flipH")).toBool(false);
        entry.flipV = item.value(QStringLiteral("flipV")).toBool(false);
        entry.page = std::max(0, item.value(QStringLiteral("page")).toInt(0));
        out.tabs.append(entry);
    }
    if (!out.tabs.isEmpty()) {
        const int rawIdx = obj.value(QStringLiteral("activeIndex")).toInt(0);
        out.activeIndex = std::clamp(rawIdx, 0, static_cast<int>(out.tabs.size()) - 1);
    }
    return out;
}

QString ViewerTabModel::displayTitleFor(const ViewerTabState& tab) {
    QString base = tab.title;
    if (base.isEmpty()) {
        if (tab.isArchive && !tab.archivePath.isEmpty()) {
            const QString pkg = QFileInfo(tab.archivePath).fileName();
            base = tab.archiveEntryDisplayPath.isEmpty()
                ? pkg
                : QStringLiteral("%1 — %2").arg(pkg, QFileInfo(tab.archiveEntryDisplayPath).fileName());
        } else if (!tab.path.isEmpty()) {
            base = QFileInfo(tab.path).fileName();
            if (base.isEmpty()) base = tab.path;
        } else {
            base = qtTrId("新标签页");
        }
    }
    if (tab.dirty) return QStringLiteral("● ") + base;
    return base;
}

QString ViewerTabModel::tooltipFor(const ViewerTabState& tab) {
    if (tab.isArchive && !tab.archivePath.isEmpty()) {
        const QString pkg = QDir::toNativeSeparators(tab.archivePath);
        return tab.archiveEntryDisplayPath.isEmpty()
            ? pkg
            : QStringLiteral("%1 — %2").arg(pkg, tab.archiveEntryDisplayPath);
    }
    if (!tab.path.isEmpty()) return QDir::toNativeSeparators(tab.path);
    return qtTrId("新标签页");
}

}  // namespace janus::ui
