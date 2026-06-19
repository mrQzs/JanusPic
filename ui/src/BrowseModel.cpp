#include "BrowseModel.h"

#include "janus/core/IImageSource.h"

#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QImageReader>
#include <QtConcurrent>

namespace janus::ui {

namespace {
const BrowseModel::Entry kEmptyEntry{};
}

BrowseModel::BrowseModel(janus::core::IImageSourceRegistry* registry, QObject* parent)
    : QObject(parent), m_registry(registry),
      m_watcher(new QFutureWatcher<ScanResult>(this)) {
    connect(m_watcher, &QFutureWatcherBase::finished, this, &BrowseModel::onScanFinished);
}

BrowseModel::~BrowseModel() = default;

void BrowseModel::setDirectory(const QString&) {}
void BrowseModel::setGroupMode(GroupMode) {}
void BrowseModel::setSort(SortMode, bool) {}
void BrowseModel::setSearch(const QString&) {}

QString BrowseModel::groupTitle(int) const { return {}; }
int     BrowseModel::itemCount(int) const { return 0; }
const BrowseModel::Entry& BrowseModel::entryAt(int, int) const { return kEmptyEntry; }
int     BrowseModel::totalImages() const { return 0; }
int     BrowseModel::totalFolders() const { return 0; }
qint64  BrowseModel::totalBytes() const { return 0; }

void BrowseModel::onScanFinished() {}
void BrowseModel::rebuildGroups() {}
void BrowseModel::setState(State, const QString&) {}
BrowseModel::ScanResult BrowseModel::scan(janus::core::IImageSourceRegistry*, const QString&, quint64) { return {}; }

}  // namespace janus::ui
