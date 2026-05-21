#include "ImageSourceRegistry.h"

#include <QFile>
#include <QFileInfo>
#include <QSet>

#include <algorithm>

namespace janus::core {

void ImageSourceRegistry::registerSource(std::shared_ptr<IImageSource> src) {
    if (!src) return;
    std::scoped_lock lock(m_mutex);
    m_sources.push_back(std::move(src));
    std::stable_sort(m_sources.begin(), m_sources.end(),
                     [](const auto& a, const auto& b) {
                         return a->priority() > b->priority();
                     });
}

std::unique_ptr<IImageStream> ImageSourceRegistry::open(const QString& filePath) {
    QByteArray header;
    if (QFile f(filePath); f.open(QIODevice::ReadOnly)) {
        header = f.read(64);
    }

    std::vector<std::shared_ptr<IImageSource>> snapshot;
    {
        std::scoped_lock lock(m_mutex);
        snapshot = m_sources;
    }
    for (const auto& src : snapshot) {
        if (src->canHandle(header, filePath)) {
            if (auto stream = src->open(filePath)) return stream;
        }
    }
    return nullptr;
}

QStringList ImageSourceRegistry::supportedExtensions() const {
    QSet<QString> set;
    {
        std::scoped_lock lock(m_mutex);
        for (const auto& s : m_sources) {
            for (const auto& ext : s->supportedExtensions()) {
                set.insert(ext.toLower());
            }
        }
    }
    return QStringList(set.cbegin(), set.cend());
}

QStringList ImageSourceRegistry::sourceNames() const {
    QStringList out;
    std::scoped_lock lock(m_mutex);
    out.reserve(static_cast<int>(m_sources.size()));
    for (const auto& s : m_sources) out << s->name();
    return out;
}

}  // namespace janus::core
