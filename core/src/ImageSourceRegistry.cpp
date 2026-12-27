#include "ImageSourceRegistry.h"
#include "QtImageSource.h"

#include <QByteArray>
#include <QFile>
#include <QFileInfo>
#include <QSet>

#include <algorithm>
#include <cstdio>
#include <exception>

namespace janus::core {

namespace {
// 审查 H4 片3:图像源(第三方编解码)canHandle/open 抛异常的诊断——绕可能抛的 Qt
// message handler,直写 stderr,整段 try 吞并。使一个坏源不中断对后续源的探测。
void warnSourceThrew(const QString& filePath, const char* detail) noexcept {
    try {
        QString line = QStringLiteral("image source threw for ") + filePath;
        if (detail) line += QStringLiteral(": ") + QString::fromUtf8(detail);
        const QByteArray u = line.toUtf8();
        std::fputs("janus.core(imagesrc): ", stderr);
        std::fputs(u.constData(), stderr);
        std::fputc('\n', stderr);
    } catch (...) {
    }
}
}  // namespace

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
    if (filePath.isEmpty()) return nullptr;
    QByteArray header;
    std::unique_ptr<QFile> openFile;
    {
        auto f = std::make_unique<QFile>(filePath);
        if (f->open(QIODevice::ReadOnly)) {
            header = f->read(64);
            if (f->seek(0)) openFile = std::move(f);
        }
    }

    std::vector<std::shared_ptr<IImageSource>> snapshot;
    {
        std::scoped_lock lock(m_mutex);
        snapshot = m_sources;
    }
    // 审查 H4 片3:每源的 canHandle/open 是第三方编解码代码,抛异常须隔离——一个
    // 坏源(损坏文件触发的解码异常)不得中断对后续源的探测、也不得穿透 open 逃入
    // 调用方(DocumentSession worker/sync)。捕获后记录并试下一源。
    for (const auto& src : snapshot) {
        try {
            if (src->canHandle(header, filePath)) {
                if (auto* qtSrc = dynamic_cast<QtImageSource*>(src.get())) {
                    if (auto stream = openFile ? qtSrc->openWithFile(filePath, openFile)
                                               : qtSrc->open(filePath))
                        return stream;
                } else {
                    openFile.reset();
                    if (auto stream = src->open(filePath)) return stream;
                }
            }
        } catch (const std::exception& ex) {
            openFile.reset();
            warnSourceThrew(filePath, ex.what());
        } catch (...) {
            openFile.reset();
            warnSourceThrew(filePath, nullptr);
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

IImageStream::~IImageStream() = default;
IDiagnosticImageStream::~IDiagnosticImageStream() = default;
IImageSource::~IImageSource() = default;
IImageSourceRegistry::~IImageSourceRegistry() = default;

}  // namespace janus::core
