#pragma once

#include "janus/core/IImageSource.h"

#include <QColor>
#include <QFileInfo>
#include <QThread>

#include <limits>
#include <memory>
#include <utility>

namespace janus::test {

class SlowImageStream final : public janus::core::IImageStream {
public:
    SlowImageStream(int delayMs, QSize size, QColor color = Qt::darkCyan)
        : m_delayMs(delayMs), m_size(size), m_color(color) {}

    QSize size() const noexcept override { return m_size; }
    QImage readFrame(int = 0) override {
        QThread::msleep(static_cast<unsigned long>(m_delayMs));
        QImage image(m_size, QImage::Format_RGB32);
        image.fill(m_color);
        return image;
    }

private:
    int m_delayMs = 0;
    QSize m_size;
    QColor m_color;
};

class SlowImageSource final : public janus::core::IImageSource {
public:
    SlowImageSource(QString fileName, int delayMs, QSize size)
        : m_fileName(std::move(fileName)), m_delayMs(delayMs), m_size(size) {}

    bool canHandle(const QByteArray&, const QString& filePath) const override {
        return QFileInfo(filePath).fileName() == m_fileName;
    }
    std::unique_ptr<janus::core::IImageStream> open(const QString&) override {
        return std::make_unique<SlowImageStream>(m_delayMs, m_size);
    }
    QStringList supportedExtensions() const override {
        return {QStringLiteral("png")};
    }
    int priority() const override { return std::numeric_limits<int>::max(); }
    QString name() const override { return QStringLiteral("test-slow-source"); }

private:
    QString m_fileName;
    int m_delayMs = 0;
    QSize m_size;
};

class SlowImageSourceRegistry final : public janus::core::IImageSourceRegistry {
public:
    SlowImageSourceRegistry(int delayMs, QSize size)
        : m_delayMs(delayMs), m_size(size) {}

    void registerSource(std::shared_ptr<janus::core::IImageSource>) override {}
    std::unique_ptr<janus::core::IImageStream> open(const QString&) override {
        return std::make_unique<SlowImageStream>(m_delayMs, m_size);
    }
    QStringList supportedExtensions() const override {
        return {QStringLiteral("png")};
    }
    QStringList sourceNames() const override {
        return {QStringLiteral("test-slow-registry")};
    }

private:
    int m_delayMs = 0;
    QSize m_size;
};

}  // namespace janus::test
