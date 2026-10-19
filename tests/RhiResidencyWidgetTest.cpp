#include "RhiResidencyWidget.h"

#include <QTest>

using janus::ui::RhiResidencyWidget;

class RhiResidencyWidgetTest final : public QObject {
    Q_OBJECT
private slots:
    void cpuFallbackAndGenerationAreDeterministic()
    {
        RhiResidencyWidget widget;
        QCOMPARE(widget.backend(), RhiResidencyWidget::Backend::Null);
        QCOMPARE(widget.residencyState(), RhiResidencyWidget::ResidencyState::CpuFallback);
        QCOMPARE(widget.generation(), quint64(0));

        QImage tile(4, 3, QImage::Format_ARGB32);
        tile.fill(qRgba(12, 34, 56, 255));
        widget.setTile(tile);
        QCOMPARE(widget.generation(), quint64(1));
        QCOMPARE(widget.residencyState(), RhiResidencyWidget::ResidencyState::UploadPending);
        QCOMPARE(widget.cpuTile().format(), QImage::Format_RGBA8888);
        QCOMPARE(widget.cpuTile().size(), tile.size());

        const auto fallback = widget.readbackTile();
        QCOMPARE(fallback.source, RhiResidencyWidget::ReadbackSource::CpuFallback);
        QVERIFY(fallback.succeeded());
        QCOMPARE(fallback.image.size(), tile.size());

        widget.setTile({});
        QCOMPARE(widget.generation(), quint64(2));
        QCOMPARE(widget.residencyState(), RhiResidencyWidget::ResidencyState::CpuFallback);
        const auto empty = widget.readbackTile();
        QCOMPARE(empty.source, RhiResidencyWidget::ReadbackSource::None);
        QVERIFY(!empty.succeeded());
    }

    void nullUploadAndReadbackStayIsolated()
    {
        RhiResidencyWidget widget;
        widget.setTile(QImage(2, 2, QImage::Format_ARGB32));
        widget.resize(16, 16);
        widget.show();
        widget.update();
        QTest::qWait(100);

        if (widget.residencyState() != RhiResidencyWidget::ResidencyState::GpuResident)
            QSKIP("The offscreen platform did not initialize QRhi Null in this environment");

        const auto readback = widget.readbackTile();
        QCOMPARE(readback.source, RhiResidencyWidget::ReadbackSource::GpuResident);
        QCOMPARE(readback.image.size(), QSize(2, 2));
    }

    void changingBackendKeepsCpuFallbackBoundary()
    {
        RhiResidencyWidget widget;
        widget.setTile(QImage(3, 3, QImage::Format_ARGB32));
        widget.setBackend(RhiResidencyWidget::Backend::OpenGL);
        QCOMPARE(widget.backend(), RhiResidencyWidget::Backend::OpenGL);
        QVERIFY(widget.residencyState() == RhiResidencyWidget::ResidencyState::UploadPending
                || widget.residencyState() == RhiResidencyWidget::ResidencyState::CpuFallback);
        const auto fallback = widget.readbackTile();
        QCOMPARE(fallback.source, RhiResidencyWidget::ReadbackSource::CpuFallback);
    }
};

QTEST_MAIN(RhiResidencyWidgetTest)
#include "RhiResidencyWidgetTest.moc"
