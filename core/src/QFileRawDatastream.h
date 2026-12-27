#pragma once

#if defined(JANUS_HAS_LIBRAW) && JANUS_HAS_LIBRAW

#include <QByteArray>
#include <QFile>
#include <QString>

#include <libraw/libraw.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <limits>

namespace janus::core::detail {

class QFileRawDatastream final : public LibRaw_abstract_datastream {
public:
    explicit QFileRawDatastream(const QString& filePath)
        : m_file(filePath), m_utf8Path(filePath.toUtf8()) {
        if (!filePath.isEmpty() && m_file.open(QIODevice::ReadOnly)) {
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
        qint64 base = 0;
        const qint64 delta = static_cast<qint64>(o);
        switch (whence) {
        case SEEK_SET:
            base = 0;
            break;
        case SEEK_CUR:
            base = m_file.pos();
            break;
        case SEEK_END:
            base = m_size;
            break;
        default:
            return -1;
        }
        if (base < 0 || (delta > 0 && base > (std::numeric_limits<qint64>::max)() - delta)) {
            return -1;
        }
        const qint64 target = base + delta;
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

}  // namespace janus::core::detail

#endif
