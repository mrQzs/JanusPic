#pragma once

#include <QByteArray>
#include <QCollator>
#include <QFile>
#include <QLocale>
#include <QString>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <limits>
#include <memory>

#if defined(JANUS_HAS_TIFF) && JANUS_HAS_TIFF
#include <tiffio.h>
#endif

#if defined(JANUS_HAS_LIBRAW) && JANUS_HAS_LIBRAW
#include <libraw/libraw.h>
#endif

namespace janus::core::detail {

inline QCollator makeNaturalCollator() {
    const QLocale sys = QLocale::system();
    QCollator collator(sys.language() == QLocale::C
                           ? QLocale(QLocale::English, QLocale::UnitedStates)
                           : sys);
    collator.setNumericMode(true);
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    return collator;
}

inline int compareIgnoreCase(const QString& a, const QString& b) {
    return QString::compare(a, b, Qt::CaseInsensitive);
}

inline bool containsIgnoreCase(const QString& haystack, const QString& needle) {
    return haystack.contains(needle, Qt::CaseInsensitive);
}

inline bool equalsIgnoreCase(const QString& a, QLatin1StringView b) {
    return a.compare(b, Qt::CaseInsensitive) == 0;
}

#if defined(JANUS_HAS_TIFF) && JANUS_HAS_TIFF
inline tmsize_t qfileTiffRead(thandle_t fd, void* buf, tmsize_t size) {
    auto* f = reinterpret_cast<QFile*>(fd);
    if (!f || !buf || size < 0) return -1;
    const qint64 got = f->read(static_cast<char*>(buf), static_cast<qint64>(size));
    return got >= 0 ? static_cast<tmsize_t>(got) : static_cast<tmsize_t>(-1);
}

inline tmsize_t qfileTiffWrite(thandle_t, void*, tmsize_t) {
    return 0;
}

inline toff_t qfileTiffSeek(thandle_t fd, toff_t off, int whence) {
    auto* f = reinterpret_cast<QFile*>(fd);
    if (!f) return static_cast<toff_t>(-1);
    qint64 base = 0;
    const qint64 delta = static_cast<qint64>(off);
    switch (whence) {
    case SEEK_SET:
        base = 0;
        break;
    case SEEK_CUR:
        base = f->pos();
        break;
    case SEEK_END:
        base = f->size();
        break;
    default:
        return static_cast<toff_t>(-1);
    }
    if (base < 0 || (delta > 0 && base > (std::numeric_limits<qint64>::max)() - delta)) {
        return static_cast<toff_t>(-1);
    }
    const qint64 target = base + delta;
    if (target < 0 || !f->seek(target)) return static_cast<toff_t>(-1);
    return static_cast<toff_t>(f->pos());
}

inline int qfileTiffClose(thandle_t fd) {
    delete reinterpret_cast<QFile*>(fd);
    return 0;
}

inline toff_t qfileTiffSize(thandle_t fd) {
    auto* f = reinterpret_cast<QFile*>(fd);
    return f ? static_cast<toff_t>(f->size()) : 0;
}

inline int qfileTiffMap(thandle_t, void**, toff_t*) {
    return 0;
}

inline void qfileTiffUnmap(thandle_t, void*, toff_t) {}

inline TIFF* openTiffWithQFile(const QString& filePath, const char* mode,
                               TIFFOpenOptions* options = nullptr) {
    auto file = std::make_unique<QFile>(filePath);
    if (!file->open(QIODevice::ReadOnly)) return nullptr;
    const QByteArray nameUtf8 = filePath.toUtf8();
    TIFF* tiff = options
        ? TIFFClientOpenExt(nameUtf8.constData(), mode,
                            reinterpret_cast<thandle_t>(file.get()),
                            &qfileTiffRead, &qfileTiffWrite, &qfileTiffSeek,
                            &qfileTiffClose, &qfileTiffSize, &qfileTiffMap,
                            &qfileTiffUnmap, options)
        : TIFFClientOpen(nameUtf8.constData(), mode,
                         reinterpret_cast<thandle_t>(file.get()),
                         &qfileTiffRead, &qfileTiffWrite, &qfileTiffSeek,
                         &qfileTiffClose, &qfileTiffSize, &qfileTiffMap,
                         &qfileTiffUnmap);
    if (tiff) file.release();
    return tiff;
}
#endif

#if defined(JANUS_HAS_LIBRAW) && JANUS_HAS_LIBRAW
// Platform-backed LibRaw stream opener. The Windows backend opens wide file
// paths or bounded memory buffers directly so janus-core does not subclass
// DllDef LibRaw_abstract_datastream (keeping raw_r.dll free of imported
// vftable data symbols for /DELAYLOAD); POSIX backends bind QFileRawDatastream.
class RawStreamHolder final {
public:
    explicit RawStreamHolder(const QString& filePath);
    ~RawStreamHolder();

    RawStreamHolder(const RawStreamHolder&) = delete;
    RawStreamHolder& operator=(const RawStreamHolder&) = delete;

    int open(LibRaw& processor);

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};
#endif

}  // namespace janus::core::detail
