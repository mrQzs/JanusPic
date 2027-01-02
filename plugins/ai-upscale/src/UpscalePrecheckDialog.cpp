#include <QCoreApplication>
#include "UpscalePrecheckDialog.h"

#include "UpscaleEngine.h"

#include <QButtonGroup>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QRadioButton>
#include <QVBoxLayout>

namespace upscale {

namespace {
QString mi(QSize size) {
    return QLocale().toString(double(size.width()) * size.height() / (1024.0 * 1024.0), 'f', 1);
}
QString dims(QSize size) { return QStringLiteral("%1 × %2").arg(size.width()).arg(size.height()); }
}  // namespace

UpscalePrecheckDialog::UpscalePrecheckDialog(const QImage& source, int scale, QWidget* parent)
    : QDialog(parent) {
    setObjectName(QStringLiteral("upscalePrecheckDialog"));
    setWindowTitle(qtTrId("处理前检查"));
    const int fh = fontMetrics().height();
    setMinimumWidth(fh * 34);
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(qRound(fh * 1.2), qRound(fh * 1.0), qRound(fh * 1.2), qRound(fh * 1.1));
    root->setSpacing(qRound(fh * 0.7));

    const Plan whole = plan(source, {scale});
    const QSize output(source.width() * scale, source.height() * scale);
    auto* heading = new QLabel(qtTrId("这张图直接做 %1× 会超出安全范围").arg(scale), this);
    heading->setObjectName(QStringLiteral("upscalePrecheckHeading"));
    QFont hf = heading->font();
    if (hf.pixelSize() > 0) hf.setPixelSize(qMax(1, qRound(hf.pixelSize() * 15.0 / 13.0)));
    else hf.setPointSizeF(hf.pointSizeF() * 15.0 / 13.0);
    hf.setWeight(QFont::DemiBold);
    heading->setFont(hf);
    heading->setWordWrap(true);
    root->addWidget(heading);
    // plan() 只有过了像素上限才填 outputSize:空 = 卡在像素上限,否则卡在内存上限。
    const bool pixelLimited = whole.outputSize.isEmpty();
    auto* reason = new QLabel(pixelLimited
        ? qtTrId("输出 %1（%2 Mi 像素），超过 32 Mi 像素上限。").arg(dims(output), mi(output))
        : qtTrId("输出 %1 需要约 %2 MB 工作内存，超过 768 MB 上限。")
              .arg(dims(output)).arg((whole.estimatedHostBytes + 999999) / 1000000), this);
    reason->setObjectName(QStringLiteral("upscalePrecheckReason"));
    reason->setWordWrap(true);
    root->addWidget(reason);

    auto* list = new QFrame(this);
    list->setObjectName(QStringLiteral("upscalePrecheckList"));
    list->setFrameShape(QFrame::StyledPanel);
    auto* rows = new QVBoxLayout(list);
    rows->setContentsMargins(0, 0, 0, 0);
    rows->setSpacing(0);
    auto* group = new QButtonGroup(this);

    const QSize region = maxRegionSize(source, scale);
    m_region = new QRadioButton(qtTrId("只处理一块区域"), list);
    m_region->setObjectName(QStringLiteral("upscalePrecheckRegion"));
    addOption(rows, m_region, qtTrId("推荐"),
              region.isEmpty() ? QString()
                               : qtTrId("在画布上框选，最大约 %1 → 输出 %2；框大了会自动收小")
                                     .arg(dims(region), dims(region * scale)),
              !region.isEmpty());
    m_downscaled = fitSourceSize(source, scale);
    m_downscale = new QRadioButton(qtTrId("先缩小再放大"), list);
    m_downscale->setObjectName(QStringLiteral("upscalePrecheckDownscale"));
    addOption(rows, m_downscale, QString(),
              m_downscaled.isEmpty() ? QString()
                                     : qtTrId("先缩到 %1，输出 %2（%3 Mi）")
                                           .arg(dims(m_downscaled), dims(m_downscaled * scale), mi(m_downscaled * scale)),
              !m_downscaled.isEmpty());
    auto* wholeRadio = new QRadioButton(qtTrId("整张图处理"), list);
    wholeRadio->setObjectName(QStringLiteral("upscalePrecheckWhole"));
    addOption(rows, wholeRadio, QString(),
              pixelLimited ? qtTrId("超出 32 Mi 输出上限，无法安全处理") : qtTrId("超出内存上限，无法安全处理"), false);
    for (QRadioButton* radio : {m_region, m_downscale, wholeRadio}) group->addButton(radio);
    (m_region->isEnabled() ? m_region : m_downscale)->setChecked(true);
    root->addWidget(list);

    auto* footer = new QHBoxLayout;
    footer->addStretch(1);
    auto* cancel = new QPushButton(qtTrId("取消"), this);
    cancel->setObjectName(QStringLiteral("upscalePrecheckCancel"));
    cancel->setAutoDefault(false);
    auto* start = new QPushButton(qtTrId("按所选方式开始"), this);
    start->setObjectName(QStringLiteral("upscalePrecheckStart"));
    start->setProperty("janusPrimary", true);
    start->setDefault(true);
    start->setEnabled(m_region->isEnabled() || m_downscale->isEnabled());
    footer->addWidget(cancel);
    footer->addWidget(start);
    root->addLayout(footer);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(start, &QPushButton::clicked, this, &QDialog::accept);
}

UpscalePrecheckDialog::Choice UpscalePrecheckDialog::choice() const {
    return m_region->isChecked() ? Choice::Region : Choice::Downscale;
}

QWidget* UpscalePrecheckDialog::addOption(QVBoxLayout* list, QRadioButton* radio, const QString& tag,
                                          const QString& sub, bool feasible) {
    const int fh = fontMetrics().height();
    auto* row = new QWidget(radio->parentWidget());
    row->setObjectName(radio->objectName() + QStringLiteral("Row"));
    auto* lay = new QHBoxLayout(row);
    lay->setContentsMargins(qRound(fh * 0.8), qRound(fh * 0.5), qRound(fh * 0.8), qRound(fh * 0.5));
    lay->setSpacing(qRound(fh * 0.6));
    auto* text = new QVBoxLayout;
    text->setSpacing(1);
    auto* title = new QHBoxLayout;
    title->addWidget(radio);
    if (!tag.isEmpty()) {
        auto* t = new QLabel(tag, row);
        t->setProperty("janusRole", QStringLiteral("rowDesc"));
        title->addWidget(t);
    }
    title->addStretch(1);
    text->addLayout(title);
    auto* desc = new QLabel(sub, row);
    desc->setObjectName(radio->objectName() + QStringLiteral("Sub"));
    desc->setWordWrap(true);
    desc->setProperty("janusRole", feasible ? QStringLiteral("rowDesc") : QStringLiteral("danger"));
    desc->setContentsMargins(qRound(fh * 1.5), 0, 0, 0);
    text->addWidget(desc);
    lay->addLayout(text, 1);
    auto* chip = new QLabel(feasible ? qtTrId("可行") : qtTrId("不可用"), row);
    chip->setObjectName(radio->objectName() + QStringLiteral("Chip"));
    chip->setProperty("janusRole", QStringLiteral("hubPill"));
    chip->setProperty("janusTone", feasible ? QStringLiteral("on") : QStringLiteral("fail"));
    lay->addWidget(chip, 0, Qt::AlignVCenter);
    radio->setEnabled(feasible);
    list->addWidget(row);
    return row;
}

}  // namespace upscale
