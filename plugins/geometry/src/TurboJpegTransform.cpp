#include "TurboJpegTransform.h"

#include <QFile>
#include <QSaveFile>

#ifdef JANUS_HAS_TURBOJPEG
#include <turbojpeg.h>
#endif

namespace janus::geometry {

bool hasTurboJpegSupport() noexcept {
#ifdef JANUS_HAS_TURBOJPEG
    return true;
#else
    return false;
#endif
}

TurboJpegResult rotateJpegLosslessInProcess(const QString& path, int degrees) {
#ifdef JANUS_HAS_TURBOJPEG
    int op = TJXOP_NONE;
    switch (degrees) {
    case 90:  op = TJXOP_ROT90;  break;
    case 180: op = TJXOP_ROT180; break;
    case 270: op = TJXOP_ROT270; break;
    default:
        return {false, QStringLiteral("Unsupported lossless rotation angle: %1").arg(degrees)};
    }

    QFile in(path);
    if (!in.open(QIODevice::ReadOnly))
        return {false, in.errorString()};
    constexpr qint64 kMaxJpegBytes = 256LL * 1024 * 1024;
    if (in.size() <= 0 || in.size() > kMaxJpegBytes)
        return {false, QStringLiteral("Invalid JPEG file size")};
    const QByteArray srcBytes = in.read(kMaxJpegBytes + 1);
    in.close();
    if (srcBytes.isEmpty() || srcBytes.size() > kMaxJpegBytes)
        return {false, QStringLiteral("Failed to read JPEG input bytes")};

    tjhandle handle = tjInitTransform();
    if (!handle)
        return {false, QString::fromUtf8(tjGetErrorStr2(nullptr))};

    unsigned char* dstBuf = nullptr;
    unsigned long dstSize = 0;
    tjtransform xform{};
    xform.op = op;
    // Default options preserve EXIF/ICC APP markers; TJXOPT_TRIM drops partial edge MCUs.
    xform.options = TJXOPT_TRIM;

    const int rc = tjTransform(
        handle,
        reinterpret_cast<const unsigned char*>(srcBytes.constData()),
        static_cast<unsigned long>(srcBytes.size()),
        1,
        &dstBuf,
        &dstSize,
        &xform,
        0);
    if (rc != 0 || !dstBuf || dstSize == 0) {
        const QString err = QString::fromUtf8(tjGetErrorStr2(handle));
        if (dstBuf) tjFree(dstBuf);
        tjDestroy(handle);
        return {false, err.isEmpty() ? QStringLiteral("tjTransform failed") : err};
    }

    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly)
        || out.write(reinterpret_cast<const char*>(dstBuf), qint64(dstSize)) != qint64(dstSize)
        || !out.commit()) {
        const QString err = out.errorString();
        tjFree(dstBuf);
        tjDestroy(handle);
        return {false, err};
    }

    tjFree(dstBuf);
    tjDestroy(handle);
    return {true, {}};
#else
    Q_UNUSED(path);
    Q_UNUSED(degrees);
    return {false, QStringLiteral("TurboJPEG is not enabled in this build")};
#endif
}

}  // namespace janus::geometry
