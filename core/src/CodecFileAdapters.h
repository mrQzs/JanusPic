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
    qint64 target = 0;
    switch (whence) {
    case SEEK_SET:
        target = static_cast<qint64>(off);
        break;
    case SEEK_CUR:
        target = f->pos() + static_cast<qint64>(off);
        break;
    case SEEK_END:
        target = f->size() + static_cast<qint64>(off);
        break;
    default:
        return static_cast<toff_t>(-1);
    }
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
class QFileRawDatastream final : public LibRaw_abstract_datastream {
public:
    explicit QFileRawDatastream(const QString& filePath)
        : m_file(filePath), m_utf8Path(filePath.toUtf8()) {
        if (m_file.open(QIODevice::ReadOnly)) {
            m_size = m_file.size();
        }
    }

    int valid() override { return m_file.isOpen() ? 1 : 0; }

    int read(void* ptr, size_t size, size_t nmemb) override {
        if (!m_file.isOpen() || !ptr || size == 0 || nmemb == 0) return 0;
        if (size > (std::numeric_limits<size_t>::max)() / nmemb) return 0;
        const size_t totalBytes = size * nmemb;
        size_t totalRead = 0;
        auto* dst = static_cast<char*>(ptr);
        while (totalRead < totalBytes) {
            const qint64 chunk = static_cast<qint64>(std::min<size_t>(
                totalBytes - totalRead, static_cast<size_t>((std::numeric_limits<int>::max)())));
            const qint64 n = m_file.read(dst + totalRead, chunk);
            if (n <= 0) break;
            totalRead += static_cast<size_t>(n);
        }
        return static_cast<int>(totalRead / size);
    }

    int seek(INT64 o, int whence) override {
        if (!m_file.isOpen()) return -1;
        qint64 target = 0;
        switch (whence) {
        case SEEK_SET:
            target = static_cast<qint64>(o);
            break;
        case SEEK_CUR:
            target = m_file.pos() + static_cast<qint64>(o);
            break;
        case SEEK_END:
            target = m_size + static_cast<qint64>(o);
            break;
        default:
            return -1;
        }
        if (target < 0) return -1;
        return m_file.seek(target) ? 0 : -1;
    }

    INT64 tell() override { return m_file.isOpen() ? static_cast<INT64>(m_file.pos()) : -1; }
    INT64 size() override { return static_cast<INT64>(m_size); }

    int get_char() override {
        if (!m_file.isOpen()) return EOF;
        char c = 0;
        return m_file.getChar(&c) ? static_cast<unsigned char>(c) : EOF;
    }

    char* gets(char* str, int sz) override {
        if (!m_file.isOpen() || !str || sz <= 0) return nullptr;
        const qint64 n = m_file.readLine(str, static_cast<qint64>(sz));
        return n > 0 ? str : nullptr;
    }

    int scanf_one(const char* fmt, void* val) override {
        if (!m_file.isOpen() || !fmt || !val) return 0;
        char buf[64]{};
        int ch = get_char();
        while (ch != EOF && std::isspace(static_cast<unsigned char>(ch))) {
            ch = get_char();
        }
        if (ch == EOF) return 0;
        int idx = 0;
        while (ch != EOF && !std::isspace(static_cast<unsigned char>(ch)) && idx < 63) {
            buf[idx++] = static_cast<char>(ch);
            ch = get_char();
        }
        if (ch != EOF) {
            m_file.ungetChar(static_cast<char>(ch));
        }
        buf[idx] = '\0';
        return std::sscanf(buf, fmt, val);
    }

    int eof() override { return (!m_file.isOpen() || m_file.atEnd()) ? 1 : 0; }
    const char* fname() override { return m_utf8Path.constData(); }

private:
    QFile m_file;
    qint64 m_size = 0;
    QByteArray m_utf8Path;
};
#endif

}  // namespace janus::core::detail
