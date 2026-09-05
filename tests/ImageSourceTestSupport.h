#pragma once

#include "janus/core/IImageSource.h"

#include <utility>

namespace janus::test {

// A format-catalog fixture, not a decoder. UI/navigation tests can declare
// capabilities without requiring optional SDKs; all input still fails decoding.
class ExtensionOnlyImageSource final : public core::IImageSource {
public:
    explicit ExtensionOnlyImageSource(QStringList extensions)
        : m_extensions(std::move(extensions)) {}

    bool canHandle(const QByteArray&, const QString&) const override { return false; }
    std::unique_ptr<core::IImageStream> open(const QString&) override { return {}; }
    QStringList supportedExtensions() const override { return m_extensions; }
    QString name() const override { return QStringLiteral("test.format-catalog"); }

private:
    QStringList m_extensions;
};

} // namespace janus::test
